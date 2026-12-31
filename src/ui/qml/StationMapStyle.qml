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
// sprite drawn by GlyphSprite (§5.5). Colors come from Tokens.mapPalette
// through StationStyle.css, so a theme switch is a paint change. Every style id
// comes from StationStyle (style_ids); who owns which part of a marker's
// look is written in station_style.hpp.
//
// The catalog's parameters are made from view's tables, not written here
// (decision 105): a source, and a glyph sprite and image where the
// provider has a glyph, per catalog provider (StationStyle.sources, each
// a mapSource whose token names its StationLayers.source); a circle
// layer, and a glyph layer over a gauge, per row of the layer table
// (StationStyle.layersBottomUp, each a mapLayer with its expressions). A
// provider's color is its row of MapPalette.sources and its glyph its row of
// Tokens.sourceStyles, by its token. So a new provider is table rows, and this file does not change.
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
// not the style's parameters. The high-water marks lie under it, two circle
// layers over a source of their own, and under them, over imagery only, what
// fills the project layers' rings: a mark in a ring is seen. Above every station layer come the marks, over
// sources that MapMarks gives: the compared stations' rings, each on its halo
// (docs/chart-design.md §7.3), the hover ring, the selection ring (§5.5), and
// the compared stations' letters. ui::CompareLayer says how they lie round one
// station.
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
    // The ring sources: the hovered, the selected and the compared stations'.
    required property MapMarks mapMarks
    // The project layers: a source of stations and one of high-water marks.
    required property ProjectLayerListModel projectLayers
    // The window's (DevicePixels.ratioOf), as the plugin draws the map, for
    // the sprites: each is drawn at it, and shown at 1 / the ratio it was
    // drawn at (StationStyle.glyphLayout).
    required property real devicePixelRatio

    // A source before its catalog's layer is installed: a layer must find
    // its source when it is added, and the plugin never adds a layer again
    // once its source comes.
    readonly property string emptyFeatures: '{"type":"FeatureCollection","features":[]}'
    readonly property list<string> shown: root.stationLayers.shownTypes

    // Over satellite imagery (docs/gui-design.md §5.2) the marks are the light
    // theme's in both themes, the hollow ones have their outline's color
    // inside, and the hover's and the selection's ring lie on a halo of it: the
    // ground may have any color.
    readonly property bool imagery: root.mapSettings.imagery
    readonly property bool darkMarks: Tokens.dark && !root.imagery
    readonly property MapPalette marks: Tokens.mapPalette(root.darkMarks)
    readonly property color insideRings: root.imagery ? root.marks.markerStroke : "transparent"

    // The layer that draws the selected station as catalog layer `id` does.
    function selectedId(id: string): string {
        return `selected-${id}`;
    }
    function features(geojson: string): string {
        return geojson.length > 0 ? geojson : root.emptyFeatures;
    }
    // The color of the catalog provider whose token is `token`.
    function sourceColor(token: string): color {
        return root.marks.sources[token] ?? root.marks.sourceFallback;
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
        id: letterSprite

        // Of one theme, whichever is shown.
        GlyphSprite {
            id: letter

            required property int slot
            readonly property ChartPalette palette: Tokens.palette(letter.dark, Tokens.highContrast)

            fontFamily: Qt.application.font.family
            weight: Tokens.weightSemiBold
            color: letter.palette.compareSlotText
            discColor: letter.palette.compareSlots[letter.slot]
            glyphSize: expressions.compareLetterSize
            // MapPalette.markerStroke, the halo's color, in the letter's own theme.
            outlineColor: letter.palette.surface
            outlineWidth: expressions.compareDiscOutline
            pixelSize: expressions.compareSpriteSize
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

        // One name, one picture: GlyphSprite's comment (glyph_sprite.hpp).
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
        id: letterLayer

        LayerParameter {
            type: "symbol"
            property string source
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
        const sources = expressions.sources;
        const layers = expressions.layersBottomUp;

        // ---- sources ----------------------------------------------------
        for (const source of sources) {
            const layerSource = root.stationLayers.source(source.token);
            root.add(geoJsonSource, {
                styleId: source.sourceId,
                data: Qt.binding(() => root.features(layerSource.geoJson))
            });
        }
        root.add(geoJsonSource, {
            styleId: expressions.projectSourceId(),
            data: Qt.binding(() => root.features(root.projectLayers.geoJson))
        });
        root.add(geoJsonSource, {
            styleId: expressions.hwmSourceId(),
            data: Qt.binding(() => root.features(root.projectLayers.hwmGeoJson))
        });
        root.add(geoJsonSource, {
            styleId: expressions.compareSourceId(),
            data: Qt.binding(() => root.mapMarks.compared)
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
        // A provider's sprite, by its token: its name, the theme's color on
        // its marker, the window's ratio. Parented to the style, which keeps
        // it.
        const sprites = {};
        for (const source of sources) {
            if (!source.hasGlyph)
                continue;
            const token = source.token;
            const sprite = glyphSprite.createObject(root, {
                name: source.glyphName,
                glyph: Qt.binding(() => Tokens.sourceStyles[token].glyph)
            }) as GlyphSprite;
            sprites[token] = sprite;
            root.add(image, {
                styleId: source.glyphImage,
                source: Qt.binding(() => sprite.path)
            });
        }

        // The compared stations' letters, each on its slot's color, in the
        // light theme and in the dark one: a theme switch shows the other
        // images and changes no pixels.
        const letterSprites = [false, true].map(dark => expressions.compareLetters.map((letter, slot) => {
                const sprite = letterSprite.createObject(root, {
                    name: expressions.compareImage(letter, dark),
                    glyph: letter,
                    slot: slot,
                    dark: dark
                }) as GlyphSprite;
                root.add(image, {
                    styleId: expressions.compareImage(letter, dark),
                    source: Qt.binding(() => sprite.path)
                });
                return sprite;
            }));

        // ---- layers, bottom to top ---------------------------------------
        for (const layer of layers) {
            const token = layer.source.token;
            root.add(circleLayer, {
                objectName: layer.layerId,
                styleId: layer.layerId,
                source: layer.source.sourceId,
                layout: Qt.binding(() => layer.circleLayout(root.shown)),
                paint: Qt.binding(() => layer.circlePaint(root.sourceColor(token), root.marks.markerStroke, root.insideRings))
            });
            if (!layer.hasGlyph)
                continue;
            const sprite = sprites[token] as GlyphSprite;
            root.add(glyphLayer, {
                objectName: layer.glyphLayerId,
                styleId: layer.glyphLayerId,
                source: layer.source.sourceId,
                layout: Qt.binding(() => layer.glyphLayout(root.shown, sprite.pathDevicePixelRatio)),
                paint: expressions.glyphPaint()
            });
        }

        // What fills the project stations' rings over imagery, under the marks.
        root.add(circleLayer, {
            objectName: expressions.projectFillLayerId(),
            styleId: expressions.projectFillLayerId(),
            source: expressions.projectSourceId(),
            layout: Qt.binding(() => expressions.projectFillLayout(root.projectLayers.mapLayers, root.imagery)),
            paint: Qt.binding(() => expressions.projectFillPaint(root.marks.markerStroke))
        });

        // The high-water marks, above every catalog layer and under the project
        // stations' rings (hwm_layer_rank): the discs' edges, then the discs and
        // the dry marks' rings. Then the selected mark's again, from the
        // selection's source: of marks at one place it is the one to see.
        for (const [source, idOf] of [[expressions.hwmSourceId(), id => id], [expressions.ringSourceId(StationStyle.SelectionRing), root.selectedId]]) {
            root.add(circleLayer, {
                objectName: idOf(expressions.hwmEdgeLayerId()),
                styleId: idOf(expressions.hwmEdgeLayerId()),
                source: source,
                layout: Qt.binding(() => expressions.hwmLayout(root.projectLayers.shownMarks)),
                paint: Qt.binding(() => expressions.hwmEdgePaint(root.marks.hwmEdge))
            });
            root.add(circleLayer, {
                objectName: idOf(expressions.hwmLayerId()),
                styleId: idOf(expressions.hwmLayerId()),
                source: source,
                layout: Qt.binding(() => expressions.hwmLayout(root.projectLayers.shownMarks)),
                paint: Qt.binding(() => expressions.hwmPaint(root.marks.hwmClasses, root.marks.hwmDry, root.marks.markerStroke, root.insideRings))
            });
        }

        // The project layers, above every catalog layer (project_layer_rank):
        // each layer's rings in its color, the hidden ones filtered out.
        root.add(circleLayer, {
            objectName: expressions.projectLayerId(),
            styleId: expressions.projectLayerId(),
            source: expressions.projectSourceId(),
            layout: Qt.binding(() => expressions.projectLayout(root.projectLayers.mapLayers)),
            paint: Qt.binding(() => expressions.projectPaint(root.projectLayers.mapLayers, root.projectLayers.mapLayers.map(layer => root.marks.layerColor(layer.color)), root.marks.sourceFallback))
        });

        // The selected station's own marker over those that lie on it (decision
        // 154): each catalog layer again, over the selection's source, whose
        // feature has its types while there are others and else none.
        for (const layer of layers) {
            root.add(circleLayer, {
                objectName: root.selectedId(layer.layerId),
                styleId: root.selectedId(layer.layerId),
                source: expressions.ringSourceId(StationStyle.SelectionRing),
                layout: Qt.binding(() => layer.circleLayout(root.shown)),
                paint: Qt.binding(() => layer.circlePaint(root.sourceColor(layer.source.token), root.marks.markerStroke, root.insideRings))
            });
            if (!layer.hasGlyph)
                continue;
            const sprite = sprites[layer.source.token] as GlyphSprite;
            root.add(glyphLayer, {
                objectName: root.selectedId(layer.glyphLayerId),
                styleId: root.selectedId(layer.glyphLayerId),
                source: expressions.ringSourceId(StationStyle.SelectionRing),
                layout: Qt.binding(() => layer.glyphLayout(root.shown, sprite.pathDevicePixelRatio)),
                paint: expressions.glyphPaint()
            });
        }

        // The compared stations' rings, the highlighted one's above the others',
        // then the hover's and the selection's, each over its halo.
        for (const highlighted of [false, true]) {
            root.add(circleLayer, {
                objectName: expressions.compareLayerId(StationStyle.CompareHalo, highlighted),
                styleId: expressions.compareLayerId(StationStyle.CompareHalo, highlighted),
                source: expressions.compareSourceId(),
                paint: Qt.binding(() => expressions.compareHaloPaint(root.marks.markerStroke))
            });
            root.add(circleLayer, {
                objectName: expressions.compareLayerId(StationStyle.CompareRing, highlighted),
                styleId: expressions.compareLayerId(StationStyle.CompareRing, highlighted),
                source: expressions.compareSourceId(),
                paint: Qt.binding(() => expressions.compareRingPaint(root.marks.chart.compareSlots, highlighted))
            });
        }
        for (const ring of [StationStyle.HoverRing, StationStyle.SelectionRing]) {
            root.add(circleLayer, {
                objectName: expressions.ringHaloLayerId(ring),
                styleId: expressions.ringHaloLayerId(ring),
                source: expressions.ringSourceId(ring),
                layout: Qt.binding(() => expressions.ringHaloLayout(root.imagery)),
                paint: Qt.binding(() => expressions.ringHaloPaint(ring, root.marks.markerStroke))
            });
            root.add(circleLayer, {
                objectName: expressions.ringLayerId(ring),
                styleId: expressions.ringLayerId(ring),
                source: expressions.ringSourceId(ring),
                paint: Qt.binding(() => expressions.ringPaint(ring, ring === StationStyle.SelectionRing ? root.marks.selectionRing : root.marks.hoverRing))
            });
        }
        // Then the letters, in the same order.
        for (const highlighted of [false, true]) {
            root.add(letterLayer, {
                objectName: expressions.compareLayerId(StationStyle.CompareLetter, highlighted),
                styleId: expressions.compareLayerId(StationStyle.CompareLetter, highlighted),
                source: expressions.compareSourceId(),
                layout: Qt.binding(() => expressions.compareLetterLayout(letterSprites[root.darkMarks ? 1 : 0].map(sprite => sprite.pathDevicePixelRatio), root.darkMarks)),
                paint: expressions.compareLetterPaint()
            });
        }

        // ---- filters: the shown types (StationLayers.shownTypes), and which
        // member is highlighted ------------------------------------------
        for (const id of [expressions.projectFillLayerId(), expressions.projectLayerId()]) {
            root.add(layerFilter, {
                styleId: id,
                expression: Qt.binding(() => expressions.projectFilter(root.projectLayers.mapLayers))
            });
        }
        const markLayers = [expressions.hwmEdgeLayerId(), expressions.hwmLayerId()];
        for (const id of [...markLayers, ...markLayers.map(root.selectedId)]) {
            root.add(layerFilter, {
                styleId: id,
                expression: Qt.binding(() => expressions.hwmFilter(root.projectLayers.shownMarks))
            });
        }
        for (const layer of layers) {
            const filter = () => layer.filter(root.shown);
            const ids = layer.hasGlyph ? [layer.layerId, layer.glyphLayerId] : [layer.layerId];
            for (const id of [...ids, ...ids.map(root.selectedId)]) {
                root.add(layerFilter, {
                    styleId: id,
                    expression: Qt.binding(filter)
                });
            }
        }
        for (const mark of [StationStyle.CompareHalo, StationStyle.CompareRing, StationStyle.CompareLetter]) {
            for (const highlighted of [false, true]) {
                root.add(layerFilter, {
                    styleId: expressions.compareLayerId(mark, highlighted),
                    expression: expressions.compareFilter(highlighted)
                });
            }
        }
    }

    Component.onCompleted: root.build()
}
