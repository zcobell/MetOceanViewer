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
// StationStyle.css, so a theme switch is a paint change.
//
// Set as the MapView's `MapLibre.style`. The plugin applies parameters in
// the order they are declared and again, in that order, every time the
// basemap's style loads: sources, then images, then layers bottom to top
// (each sits above the basemap's labels), then the layers' filters.
Style {
    id: root

    required property StationLayers stationLayers
    required property MapSettings mapSettings
    // The screen's, for the sprites: each is drawn at it, and shown at
    // 1 / ratio (StationStyle.glyphLayout).
    required property real devicePixelRatio

    // A source before its catalog's layer is installed: a layer must find
    // its source when it is added, and the plugin never adds a layer again
    // once its source comes.
    readonly property string emptyFeatures: '{"type":"FeatureCollection","features":[]}'
    readonly property list<string> shown: root.stationLayers.shownTypes

    function features(geojson: string): string {
        return geojson.length > 0 ? geojson : root.emptyFeatures;
    }

    StationStyle {
        id: expressions
    }

    // ---- sprites --------------------------------------------------------

    GlyphSprite {
        id: coopsGlyph

        name: "coops"
        glyph: Icons.waves
        fontFamily: Icons.fontFamily
        color: Tokens.textOnAccent
        pixelSize: expressions.glyphPixelSize
        devicePixelRatio: root.devicePixelRatio
        dark: Tokens.dark
        directory: root.mapSettings.spriteDirectory
    }
    GlyphSprite {
        id: usgsGlyph

        name: "usgs"
        glyph: Icons.water_drop
        fontFamily: Icons.fontFamily
        color: Tokens.textOnAccent
        pixelSize: expressions.glyphPixelSize
        devicePixelRatio: root.devicePixelRatio
        dark: Tokens.dark
        directory: root.mapSettings.spriteDirectory
    }
    GlyphSprite {
        id: ndbcGlyph

        name: "ndbc"
        glyph: Icons.sailing
        fontFamily: Icons.fontFamily
        color: Tokens.textOnAccent
        pixelSize: expressions.glyphPixelSize
        devicePixelRatio: root.devicePixelRatio
        dark: Tokens.dark
        directory: root.mapSettings.spriteDirectory
    }

    // ---- sources --------------------------------------------------------

    SourceParameter {
        styleId: "coops"
        type: "geojson"
        property string data: root.features(root.stationLayers.coopsGeoJson)
    }
    SourceParameter {
        styleId: "usgs"
        type: "geojson"
        property string data: root.features(root.stationLayers.usgsGeoJson)
    }
    SourceParameter {
        styleId: "ndbc"
        type: "geojson"
        property string data: root.features(root.stationLayers.ndbcGeoJson)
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
        objectName: "coops-predictions"
        styleId: "coops-predictions"
        type: "circle"
        property string source: "coops"
        layout: expressions.circleLayout(StationStyle.CoopsPredictions, root.shown)
        paint: expressions.circlePaint(StationStyle.CoopsPredictions, Tokens.coops, Tokens.markerStroke)
    }
    LayerParameter {
        objectName: "usgs"
        styleId: "usgs"
        type: "circle"
        property string source: "usgs"
        layout: expressions.circleLayout(StationStyle.Usgs, root.shown)
        paint: expressions.circlePaint(StationStyle.Usgs, Tokens.usgs, Tokens.markerStroke)
    }
    LayerParameter {
        objectName: "usgs-glyph"
        styleId: "usgs-glyph"
        type: "symbol"
        property string source: "usgs"
        property real minzoom: expressions.glyphMinZoom
        layout: expressions.glyphLayout(StationStyle.Usgs, root.shown, root.devicePixelRatio)
        paint: expressions.glyphPaint()
    }
    LayerParameter {
        objectName: "ndbc"
        styleId: "ndbc"
        type: "circle"
        property string source: "ndbc"
        layout: expressions.circleLayout(StationStyle.Ndbc, root.shown)
        paint: expressions.circlePaint(StationStyle.Ndbc, Tokens.ndbc, Tokens.markerStroke)
    }
    LayerParameter {
        objectName: "ndbc-glyph"
        styleId: "ndbc-glyph"
        type: "symbol"
        property string source: "ndbc"
        property real minzoom: expressions.glyphMinZoom
        layout: expressions.glyphLayout(StationStyle.Ndbc, root.shown, root.devicePixelRatio)
        paint: expressions.glyphPaint()
    }
    LayerParameter {
        objectName: "coops-gauges"
        styleId: "coops-gauges"
        type: "circle"
        property string source: "coops"
        layout: expressions.circleLayout(StationStyle.CoopsGauges, root.shown)
        paint: expressions.circlePaint(StationStyle.CoopsGauges, Tokens.coops, Tokens.markerStroke)
    }
    LayerParameter {
        objectName: "coops-gauges-glyph"
        styleId: "coops-gauges-glyph"
        type: "symbol"
        property string source: "coops"
        property real minzoom: expressions.glyphMinZoom
        layout: expressions.glyphLayout(StationStyle.CoopsGauges, root.shown, root.devicePixelRatio)
        paint: expressions.glyphPaint()
    }

    // ---- filters: the shown types (StationLayers.shownTypes) ---------------

    FilterParameter {
        styleId: "coops-predictions"
        expression: expressions.filter(StationStyle.CoopsPredictions, root.shown)
    }
    FilterParameter {
        styleId: "usgs"
        expression: expressions.filter(StationStyle.Usgs, root.shown)
    }
    FilterParameter {
        styleId: "usgs-glyph"
        expression: expressions.filter(StationStyle.Usgs, root.shown)
    }
    FilterParameter {
        styleId: "ndbc"
        expression: expressions.filter(StationStyle.Ndbc, root.shown)
    }
    FilterParameter {
        styleId: "ndbc-glyph"
        expression: expressions.filter(StationStyle.Ndbc, root.shown)
    }
    FilterParameter {
        styleId: "coops-gauges"
        expression: expressions.filter(StationStyle.CoopsGauges, root.shown)
    }
    FilterParameter {
        styleId: "coops-gauges-glyph"
        expression: expressions.filter(StationStyle.CoopsGauges, root.shown)
    }
}
