// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MapLibre.Location
import MetOceanViewer.Design

// The catalog station layers on the map (docs/gui-design.md §5.2, decision
// S7): one GeoJSON source per provider, from StationLayers; one circle
// layer per visual kind, filtered by the shown types; and, from
// StationStyle.glyphMinZoom, the provider's glyph over each gauge, a
// sprite drawn by GlyphSprite (§5.5). Colors come from Tokens through
// StationStyle.css, so a theme switch is a paint change. Every style id
// comes from StationStyle (style_ids); who owns which part of a marker's
// look is written in station_style.hpp.
//
// The catalog's parameters are made from view's tables, not written here
// (decision 105): a source, and a glyph sprite and image where the
// provider has a glyph, per catalog provider (StationStyle.sourceCount,
// StationLayers.source(n)); a circle layer, and a glyph layer over a
// gauge, per row of the layer table (StationStyle.layersBottomUp). A
// provider's color and glyph are its row of Tokens.sourceStyles
// (StationStyle.sourceToken). So a new provider is table rows, and this
// file does not change.
//
// Set as the MapView's `MapLibre.style`. The plugin applies parameters in
// the order they are added and again, in that order, every time the
// basemap's style loads: sources, then images, then layers bottom to top
// (each sits above the basemap's labels), then the layers' filters. The
// Style adds its declared children when it completes, so every parameter
// is made and added here, in that order, once the Style is complete
// (build()); none is declared. The circle layers are view's catalog layer
// table bottom to top, so the one drawn on top is the one pick tries
// first (test_station_map_style.cpp checks the order). The project layers'
// one circle layer goes above every catalog layer (project_layer_rank,
// decision 108): one source of every layer's stations, each feature marked
// with its layer's property, so a layer added or removed changes the data,
// not the style's parameters. Above every station layer, the hover ring,
// then the selection ring (§5.5): each a circle layer over a one-feature
// source that MapMarks gives.
//
// Every property a parameter declares is passed to MapLibre, so the
// templates below declare only the style's own (data, source, minzoom);
// what a parameter shows is bound when it is made.
//
// The layers' objectNames are their style ids, for the bench
// (bench_map_layers.cpp).
Style {
    id: root

    required property StationLayers stationLayers
    required property MapSettings mapSettings
    // The hovered and selected stations' ring sources.
    required property MapMarks mapMarks
    // The project layers: one source, one circle layer (G13).
    required property ProjectLayerListModel projectLayers
    // The screen's, for the sprites: each is drawn at it, and shown at
    // 1 / the ratio it was drawn at (StationStyle.glyphLayout).
    required property real devicePixelRatio

    // A source before its catalog's layer is installed: a layer must find
    // its source when it is added, and the plugin never adds a layer again
    // once its source comes.
    readonly property string emptyFeatures: '{"type":"FeatureCollection","features":[]}'
    readonly property list<string> shown: root.stationLayers.shownTypes

    function features(geojson: string): string {
        return geojson.length > 0 ? geojson : root.emptyFeatures;
    }
    // The style of the catalog provider at `network`: its row of
    // Tokens.sourceStyles.
    function sourceStyle(network: int): var {
        return Tokens.sourceStyle(expressions.sourceToken(network), 0);
    }

    StationStyle {
        id: expressions
    }

    // ---- templates: build() makes the parameters from them ---------------

    Component {
        id: glyphSprite

        GlyphSprite {
            fontFamily: Icons.fontFamily
            color: Tokens.textOnAccent
            pixelSize: expressions.glyphPixelSize
            dark: Tokens.dark
            devicePixelRatio: root.devicePixelRatio
            directory: root.mapSettings.spriteDirectory
        }
    }
    Component {
        id: geoJsonSource

        SourceParameter {
            type: "geojson"
            property string data
        }
    }
    Component {
        id: image

        ImageParameter {}
    }
    Component {
        id: circleLayer

        LayerParameter {
            type: "circle"
            property string source
        }
    }
    Component {
        id: glyphLayer

        LayerParameter {
            type: "symbol"
            property string source
            property real minzoom: expressions.glyphMinZoom
        }
    }
    Component {
        id: layerFilter

        FilterParameter {}
    }

    // Makes a parameter of `kind` with `properties` and adds it to the
    // style, after every parameter added before it.
    function add(kind: Component, properties: var): void {
        root.addParameter(kind.createObject(root, properties));
    }

    function build(): void {
        const layers = expressions.layersBottomUp;

        // ---- sources ----------------------------------------------------
        for (let n = 0; n < expressions.sourceCount; ++n) {
            const source = root.stationLayers.source(n);
            root.add(geoJsonSource, {
                styleId: expressions.sourceId(n),
                data: Qt.binding(() => root.features(source.geoJson))
            });
        }
        root.add(geoJsonSource, {
            styleId: expressions.projectSourceId(),
            data: Qt.binding(() => root.features(root.projectLayers.geoJson))
        });
        root.add(geoJsonSource, {
            styleId: expressions.ringSourceId(StationStyle.HoverRing),
            data: Qt.binding(() => root.mapMarks.hovered.geojson)
        });
        root.add(geoJsonSource, {
            styleId: expressions.ringSourceId(StationStyle.SelectionRing),
            data: Qt.binding(() => root.mapMarks.selected.geojson)
        });

        // ---- glyph sprites and their images -----------------------------
        // A provider's sprite: its name, the theme's colour on its marker,
        // the screen's ratio. Parented to the style, which keeps it.
        const sprites = [];
        for (let n = 0; n < expressions.sourceCount; ++n) {
            const name = expressions.glyphName(n);
            if (name === "") {
                sprites.push(null);
                continue;
            }
            const network = n;
            const sprite = glyphSprite.createObject(root, {
                name: name,
                glyph: Qt.binding(() => root.sourceStyle(network).glyph)
            }) as GlyphSprite;
            sprites.push(sprite);
            root.add(image, {
                styleId: expressions.glyphImage(n),
                source: Qt.binding(() => sprite.path)
            });
        }

        // ---- layers, bottom to top ---------------------------------------
        for (const layer of layers) {
            const network = expressions.layerSource(layer);
            root.add(circleLayer, {
                objectName: expressions.layerId(layer),
                styleId: expressions.layerId(layer),
                source: expressions.sourceId(network),
                layout: Qt.binding(() => expressions.circleLayout(layer, root.shown)),
                paint: Qt.binding(() => expressions.circlePaint(layer, root.sourceStyle(network).color, Tokens.markerStroke))
            });
            const glyphId = expressions.glyphLayerId(layer);
            if (glyphId === "")
                continue;
            const sprite = sprites[network];
            root.add(glyphLayer, {
                objectName: glyphId,
                styleId: glyphId,
                source: expressions.sourceId(network),
                layout: Qt.binding(() => expressions.glyphLayout(layer, root.shown, sprite.pathDevicePixelRatio)),
                paint: expressions.glyphPaint()
            });
        }

        // The project layers, above every catalog layer (project_layer_rank,
        // decision 108): each layer's ring in its palette color, the hidden
        // ones filtered out.
        root.add(circleLayer, {
            objectName: expressions.projectLayerId(),
            styleId: expressions.projectLayerId(),
            source: expressions.projectSourceId(),
            layout: Qt.binding(() => expressions.projectLayout(root.projectLayers.mapLayers)),
            paint: Qt.binding(() => expressions.projectPaint(root.projectLayers.mapLayers, Tokens.projectPalette, Tokens.sourceFallback))
        });

        for (const ring of [StationStyle.HoverRing, StationStyle.SelectionRing]) {
            root.add(circleLayer, {
                objectName: expressions.ringLayerId(ring),
                styleId: expressions.ringLayerId(ring),
                source: expressions.ringSourceId(ring),
                paint: Qt.binding(() => expressions.ringPaint(ring, ring === StationStyle.SelectionRing ? Tokens.selectionRing : Tokens.hoverRing))
            });
        }

        // ---- filters: the shown types (StationLayers.shownTypes) ---------
        root.add(layerFilter, {
            styleId: expressions.projectLayerId(),
            expression: Qt.binding(() => expressions.projectFilter(root.projectLayers.mapLayers))
        });
        for (const layer of layers) {
            const filter = () => expressions.filter(layer, root.shown);
            root.add(layerFilter, {
                styleId: expressions.layerId(layer),
                expression: Qt.binding(filter)
            });
            const glyphId = expressions.glyphLayerId(layer);
            if (glyphId !== "") {
                root.add(layerFilter, {
                    styleId: glyphId,
                    expression: Qt.binding(filter)
                });
            }
        }
    }

    Component.onCompleted: root.build()
}
