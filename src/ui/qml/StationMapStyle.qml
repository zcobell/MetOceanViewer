// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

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
// Set as the MapView's `MapLibre.style`. The plugin applies parameters in
// the order they are declared and again, in that order, every time the
// basemap's style loads: sources, then images, then layers bottom to top
// (each sits above the basemap's labels), then the layers' filters. The
// circle layers are view's catalog layer table bottom to top, so the one
// drawn on top is the one pick tries first (test_station_map_style.cpp
// checks the order). The project layers' one circle layer goes above
// every catalog layer (project_layer_rank, decision 108): one source of
// every layer's stations, each feature marked with its layer's property,
// so a layer added or removed changes the data, not the style's
// parameters. Above every station layer, the hover ring, then the
// selection ring (§5.5): each a circle layer over a one-feature source
// that MapMarks gives. A layer's color and glyph are its provider's row of
// Tokens.sourceStyles (StationStyle.sourceToken).
//
// The layers' objectNames are for the bench (bench_map_layers.cpp).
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
    // The style of the provider `layer` (StationStyle.Layer) draws.
    function sourceStyle(layer: int): var {
        return Tokens.sourceStyle(expressions.sourceToken(layer), 0);
    }

    StationStyle {
        id: expressions
    }

    // ---- sprites --------------------------------------------------------

    // A provider's glyph sprite: the layer's name, the theme's colour on
    // its marker, the screen's ratio.
    component ProviderGlyph: GlyphSprite {
        required property int layer // StationStyle.Layer
        readonly property StationStyle ids: StationStyle {}

        name: ids.glyphName(layer)
        fontFamily: Icons.fontFamily
        color: Tokens.textOnAccent
        pixelSize: ids.glyphPixelSize
        dark: Tokens.dark
    }

    ProviderGlyph {
        id: coopsGlyph

        layer: StationStyle.CoopsGauges
        glyph: root.sourceStyle(StationStyle.CoopsGauges).glyph
        devicePixelRatio: root.devicePixelRatio
        directory: root.mapSettings.spriteDirectory
    }
    ProviderGlyph {
        id: usgsGlyph

        layer: StationStyle.Usgs
        glyph: root.sourceStyle(StationStyle.Usgs).glyph
        devicePixelRatio: root.devicePixelRatio
        directory: root.mapSettings.spriteDirectory
    }
    ProviderGlyph {
        id: ndbcGlyph

        layer: StationStyle.Ndbc
        glyph: root.sourceStyle(StationStyle.Ndbc).glyph
        devicePixelRatio: root.devicePixelRatio
        directory: root.mapSettings.spriteDirectory
    }

    // ---- sources --------------------------------------------------------

    SourceParameter {
        styleId: expressions.sourceId(StationStyle.CoopsGauges)
        type: "geojson"
        property string data: root.features(root.stationLayers.coopsGeoJson)
    }
    SourceParameter {
        styleId: expressions.sourceId(StationStyle.Usgs)
        type: "geojson"
        property string data: root.features(root.stationLayers.usgsGeoJson)
    }
    SourceParameter {
        styleId: expressions.sourceId(StationStyle.Ndbc)
        type: "geojson"
        property string data: root.features(root.stationLayers.ndbcGeoJson)
    }

    SourceParameter {
        styleId: expressions.projectSourceId()
        type: "geojson"
        property string data: root.features(root.projectLayers.geoJson)
    }

    SourceParameter {
        styleId: expressions.ringSourceId(StationStyle.HoverRing)
        type: "geojson"
        property string data: root.mapMarks.hovered.geojson
    }
    SourceParameter {
        styleId: expressions.ringSourceId(StationStyle.SelectionRing)
        type: "geojson"
        property string data: root.mapMarks.selected.geojson
    }

    // ---- images ---------------------------------------------------------

    ImageParameter {
        styleId: expressions.glyphImage(StationStyle.CoopsGauges)
        source: coopsGlyph.path
    }
    ImageParameter {
        styleId: expressions.glyphImage(StationStyle.Usgs)
        source: usgsGlyph.path
    }
    ImageParameter {
        styleId: expressions.glyphImage(StationStyle.Ndbc)
        source: ndbcGlyph.path
    }

    // ---- layers, bottom to top -------------------------------------------

    LayerParameter {
        objectName: expressions.layerId(StationStyle.CoopsPredictions)
        styleId: expressions.layerId(StationStyle.CoopsPredictions)
        type: "circle"
        property string source: expressions.sourceId(StationStyle.CoopsPredictions)
        layout: expressions.circleLayout(StationStyle.CoopsPredictions, root.shown)
        paint: expressions.circlePaint(StationStyle.CoopsPredictions, root.sourceStyle(StationStyle.CoopsPredictions).color, Tokens.markerStroke)
    }
    LayerParameter {
        objectName: expressions.layerId(StationStyle.Usgs)
        styleId: expressions.layerId(StationStyle.Usgs)
        type: "circle"
        property string source: expressions.sourceId(StationStyle.Usgs)
        layout: expressions.circleLayout(StationStyle.Usgs, root.shown)
        paint: expressions.circlePaint(StationStyle.Usgs, root.sourceStyle(StationStyle.Usgs).color, Tokens.markerStroke)
    }
    LayerParameter {
        objectName: expressions.glyphLayerId(StationStyle.Usgs)
        styleId: expressions.glyphLayerId(StationStyle.Usgs)
        type: "symbol"
        property string source: expressions.sourceId(StationStyle.Usgs)
        property real minzoom: expressions.glyphMinZoom
        layout: expressions.glyphLayout(StationStyle.Usgs, root.shown, usgsGlyph.pathDevicePixelRatio)
        paint: expressions.glyphPaint()
    }
    LayerParameter {
        objectName: expressions.layerId(StationStyle.Ndbc)
        styleId: expressions.layerId(StationStyle.Ndbc)
        type: "circle"
        property string source: expressions.sourceId(StationStyle.Ndbc)
        layout: expressions.circleLayout(StationStyle.Ndbc, root.shown)
        paint: expressions.circlePaint(StationStyle.Ndbc, root.sourceStyle(StationStyle.Ndbc).color, Tokens.markerStroke)
    }
    LayerParameter {
        objectName: expressions.glyphLayerId(StationStyle.Ndbc)
        styleId: expressions.glyphLayerId(StationStyle.Ndbc)
        type: "symbol"
        property string source: expressions.sourceId(StationStyle.Ndbc)
        property real minzoom: expressions.glyphMinZoom
        layout: expressions.glyphLayout(StationStyle.Ndbc, root.shown, ndbcGlyph.pathDevicePixelRatio)
        paint: expressions.glyphPaint()
    }
    LayerParameter {
        objectName: expressions.layerId(StationStyle.CoopsGauges)
        styleId: expressions.layerId(StationStyle.CoopsGauges)
        type: "circle"
        property string source: expressions.sourceId(StationStyle.CoopsGauges)
        layout: expressions.circleLayout(StationStyle.CoopsGauges, root.shown)
        paint: expressions.circlePaint(StationStyle.CoopsGauges, root.sourceStyle(StationStyle.CoopsGauges).color, Tokens.markerStroke)
    }
    LayerParameter {
        objectName: expressions.glyphLayerId(StationStyle.CoopsGauges)
        styleId: expressions.glyphLayerId(StationStyle.CoopsGauges)
        type: "symbol"
        property string source: expressions.sourceId(StationStyle.CoopsGauges)
        property real minzoom: expressions.glyphMinZoom
        layout: expressions.glyphLayout(StationStyle.CoopsGauges, root.shown, coopsGlyph.pathDevicePixelRatio)
        paint: expressions.glyphPaint()
    }

    // The project layers, above every catalog layer (project_layer_rank,
    // decision 108): each layer's ring in its palette color, the hidden
    // ones filtered out.
    LayerParameter {
        objectName: expressions.projectLayerId()
        styleId: expressions.projectLayerId()
        type: "circle"
        property string source: expressions.projectSourceId()
        layout: expressions.projectLayout(root.projectLayers.mapLayers)
        paint: expressions.projectPaint(root.projectLayers.mapLayers, Tokens.projectPalette, Tokens.sourceFallback)
    }

    LayerParameter {
        objectName: expressions.ringLayerId(StationStyle.HoverRing)
        styleId: expressions.ringLayerId(StationStyle.HoverRing)
        type: "circle"
        property string source: expressions.ringSourceId(StationStyle.HoverRing)
        paint: expressions.ringPaint(StationStyle.HoverRing, Tokens.hoverRing)
    }
    LayerParameter {
        objectName: expressions.ringLayerId(StationStyle.SelectionRing)
        styleId: expressions.ringLayerId(StationStyle.SelectionRing)
        type: "circle"
        property string source: expressions.ringSourceId(StationStyle.SelectionRing)
        paint: expressions.ringPaint(StationStyle.SelectionRing, Tokens.selectionRing)
    }

    // ---- filters: the shown types (StationLayers.shownTypes) ---------------

    FilterParameter {
        styleId: expressions.projectLayerId()
        expression: expressions.projectFilter(root.projectLayers.mapLayers)
    }

    FilterParameter {
        styleId: expressions.layerId(StationStyle.CoopsPredictions)
        expression: expressions.filter(StationStyle.CoopsPredictions, root.shown)
    }
    FilterParameter {
        styleId: expressions.layerId(StationStyle.Usgs)
        expression: expressions.filter(StationStyle.Usgs, root.shown)
    }
    FilterParameter {
        styleId: expressions.glyphLayerId(StationStyle.Usgs)
        expression: expressions.filter(StationStyle.Usgs, root.shown)
    }
    FilterParameter {
        styleId: expressions.layerId(StationStyle.Ndbc)
        expression: expressions.filter(StationStyle.Ndbc, root.shown)
    }
    FilterParameter {
        styleId: expressions.glyphLayerId(StationStyle.Ndbc)
        expression: expressions.filter(StationStyle.Ndbc, root.shown)
    }
    FilterParameter {
        styleId: expressions.layerId(StationStyle.CoopsGauges)
        expression: expressions.filter(StationStyle.CoopsGauges, root.shown)
    }
    FilterParameter {
        styleId: expressions.glyphLayerId(StationStyle.CoopsGauges)
        expression: expressions.filter(StationStyle.CoopsGauges, root.shown)
    }
}
