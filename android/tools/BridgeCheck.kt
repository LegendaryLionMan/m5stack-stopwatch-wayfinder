// BridgeCheck.kt — pure-JVM verification of the Android Mirror + Share bridge.
//
// Exercises NavNotificationParser, ManeuverIconClassifier, MirrorRouteBuilder,
// ShareDestinationParser, OsrmManeuverMapper, and WebMercatorMath with zero
// Android dependencies.
//
// SPDX-License-Identifier: MIT

import com.wayfinder.companion.data.ManeuverIconClassifier
import com.wayfinder.companion.data.MirrorRouteBuilder
import com.wayfinder.companion.data.NavNotificationParser
import com.wayfinder.companion.data.OfflineRoute
import com.wayfinder.companion.data.OsrmManeuverMapper
import com.wayfinder.companion.data.ParsedDestination
import com.wayfinder.companion.data.RawNavNotification
import com.wayfinder.companion.data.ShareDestinationParser
import com.wayfinder.companion.data.WebMercatorMath
import com.wayfinder.companion.model.LatLon
import com.wayfinder.tpath.Tpath
import com.wayfinder.tpath.TpathCodec
import kotlin.math.abs

private var checks = 0
private var failures = 0

private fun expect(name: String, expected: Any?, actual: Any?) {
    checks++
    if (expected != actual) {
        failures++
        println("  FAIL $name")
        println("       expected $expected")
        println("       actual   $actual")
    }
}

private fun check(name: String, condition: Boolean) {
    checks++
    if (!condition) {
        failures++
        println("  FAIL $name")
    }
}

private fun notificationChecks() {
    // Unsupported package ignored
    expect(
        "unsupported package rejected",
        null,
        NavNotificationParser.parse(
            RawNavNotification("com.example.chat", true, "200 m", "Turn left", null, null),
        ),
    )

    // Non-ongoing notification ignored
    expect(
        "non-ongoing rejected",
        null,
        NavNotificationParser.parse(
            RawNavNotification("com.google.android.apps.maps", false, "200 m", "Turn left", null, null),
        ),
    )

    // Non-nav ongoing notifications rejected
    expect(
        "offline map download rejected",
        null,
        NavNotificationParser.parse(
            RawNavNotification("com.google.android.apps.maps", true, "Downloading offline map", "50%", null, null),
        ),
    )
    expect(
        "location sharing rejected",
        null,
        NavNotificationParser.parse(
            RawNavNotification("com.google.android.apps.maps", true, "Location sharing active", "With Alex", null, null),
        ),
    )

    // Google Maps English
    val gmEn = NavNotificationParser.parse(
        RawNavNotification(
            "com.google.android.apps.maps",
            true,
            "150 m",
            "Turn left onto Kim Hoàng",
            "12 min · 4.2 km · 14:40",
            null,
        ),
    )
    check("Google Maps EN parsed", gmEn != null)
    expect("GM EN maneuver", Tpath.MAN_TURN_LEFT, gmEn?.maneuver)
    expect("GM EN dist", 150, gmEn?.distanceM)
    expect("GM EN remaining", 4200, gmEn?.remainingM)
    expect("GM EN eta", 720, gmEn?.etaSeconds)
    check("GM EN street kept", gmEn?.street?.contains("Kim Hoàng") == true)

    // Google Maps German comma decimal + ETA hours
    val gmDe = NavNotificationParser.parse(
        RawNavNotification(
            "com.google.android.apps.maps",
            true,
            "1,5 km",
            "Rechts abbiegen auf Bahnhofstrasse",
            "1 Std 15 min · 42,3 km",
            null,
        ),
    )
    check("Google Maps DE parsed", gmDe != null)
    expect("GM DE maneuver", Tpath.MAN_TURN_RIGHT, gmDe?.maneuver)
    expect("GM DE dist", 1500, gmDe?.distanceM)
    expect("GM DE remaining", 42300, gmDe?.remainingM)
    expect("GM DE eta", 4500, gmDe?.etaSeconds)

    // Google Maps French roundabout
    val gmFr = NavNotificationParser.parse(
        RawNavNotification(
            "com.google.android.apps.maps",
            true,
            "300 m",
            "Au rond-point, prenez la 2e sortie",
            "8 min · 3 km",
            null,
        ),
    )
    expect("GM FR roundabout", Tpath.MAN_ROUNDABOUT_ENTER, gmFr?.maneuver)

    // Waze imperial miles
    val waze = NavNotificationParser.parse(
        RawNavNotification(
            "com.waze",
            true,
            "0.5 mi",
            "Keep right onto I-280 N",
            "6 min · 2.0 mi",
            null,
        ),
    )
    check("Waze imperial parsed", waze != null)
    expect("Waze maneuver", Tpath.MAN_KEEP_RIGHT, waze?.maneuver)
    expect("Waze dist mi->m", 805, waze?.distanceM)
    expect("Waze rem mi->m", 3219, waze?.remainingM)

    // OsmAnd ft
    val osmand = NavNotificationParser.parse(
        RawNavNotification(
            "net.osmand.plus",
            true,
            "500 ft",
            "Slight left toward Main St",
            null,
            null,
        ),
    )
    expect("OsmAnd slight left", Tpath.MAN_SLIGHT_LEFT, osmand?.maneuver)
    expect("OsmAnd ft->m", 152, osmand?.distanceM)

    // Google Maps icon fallback when text has no maneuver keyword
    val iconOnly = NavNotificationParser.parse(
        RawNavNotification(
            "com.google.android.apps.maps",
            true,
            "250 m",
            "Market Street",
            "5 min · 1.2 km",
            null,
        ),
        iconFallbackManeuver = Tpath.MAN_TURN_LEFT,
    )
    expect("icon fallback used", Tpath.MAN_TURN_LEFT, iconOnly?.maneuver)
    expect("icon fallback street", "Market Street", iconOnly?.street)

    // Without icon fallback defaults to STRAIGHT
    val noIcon = NavNotificationParser.parse(
        RawNavNotification(
            "com.google.android.apps.maps",
            true,
            "250 m",
            "Market Street",
            null,
            null,
        ),
    )
    expect("default fallback straight", Tpath.MAN_STRAIGHT, noIcon?.maneuver)

    // "Then ..." lookahead maneuver parsed for Green Glance mode
    val withThen = NavNotificationParser.parse(
        RawNavNotification(
            "com.google.android.apps.maps",
            true,
            "150 m",
            "Straight towards R. Mira Vila, then turn left",
            "3 min · 850 m",
            null,
        ),
    )
    expect("thenManeuver parsed EN", Tpath.MAN_TURN_LEFT, withThen?.thenManeuver)

    val withThenPt = NavNotificationParser.parse(
        RawNavNotification(
            "com.google.android.apps.maps",
            true,
            "200 m",
            "Siga em frente para R. Mira Vila em seguida vire à esquerda",
            "4 min · 1.2 km",
            null,
        ),
    )
    expect("thenManeuver parsed PT em seguida", Tpath.MAN_TURN_LEFT, withThenPt?.thenManeuver)

    val withThenPt2 = NavNotificationParser.parse(
        RawNavNotification(
            "com.google.android.apps.maps",
            true,
            "120 m",
            "Continue a seguir vire à direita",
            "2 min · 500 m",
            null,
        ),
    )
    expect("thenManeuver parsed PT a seguir", Tpath.MAN_TURN_RIGHT, withThenPt2?.thenManeuver)

    val withThenRoute = withThen?.let {
        MirrorRouteBuilder.build(it, LatLon(47.3769, 8.5417), 90.0, 99)
    }
    expect("thenManeuver emits 2 steps", 2, withThenRoute?.steps?.size)
    expect("step 1 is thenManeuver", Tpath.MAN_TURN_LEFT, withThenRoute?.steps?.get(1)?.maneuver)
}

private fun iconClassifierChecks() {
    val size = 24

    // Empty mask -> UNKNOWN
    expect("empty icon unknown", Tpath.MAN_UNKNOWN, ManeuverIconClassifier.classify(BooleanArray(size * size), size))

    // Left-turn L-arrow
    val left = BooleanArray(size * size)
    for (y in 12..20) { left[y * size + 14] = true; left[y * size + 15] = true }
    for (x in 4..15) { left[6 * size + x] = true; left[7 * size + x] = true }
    expect("left icon classified", Tpath.MAN_TURN_LEFT, ManeuverIconClassifier.classify(left, size))

    // Right-turn arrow
    val right = BooleanArray(size * size)
    for (y in 12..20) { right[y * size + 8] = true; right[y * size + 9] = true }
    for (x in 8..19) { right[6 * size + x] = true; right[7 * size + x] = true }
    expect("right icon classified", Tpath.MAN_TURN_RIGHT, ManeuverIconClassifier.classify(right, size))

    // Straight arrow
    val straight = BooleanArray(size * size)
    for (y in 4..20) { straight[y * size + 11] = true; straight[y * size + 12] = true }
    expect("straight icon classified", Tpath.MAN_STRAIGHT, ManeuverIconClassifier.classify(straight, size))
}

private fun mirrorRouteChecks() {
    val anchor = LatLon(47.3769, 8.5417)
    val north = MirrorRouteBuilder.offsetPoint(anchor.latitude, anchor.longitude, 0.0, 1000.0)
    val distNorth = OfflineRoute.haversineM(anchor.latitude, anchor.longitude, north.latitude, north.longitude)
    check("offsetPoint north ~1000m (got $distNorth)", abs(distNorth - 1000.0) < 5.0)
    check("offsetPoint north increases lat", north.latitude > anchor.latitude)

    val turn = com.wayfinder.companion.data.MirroredTurn(
        sourcePackage = "com.google.android.apps.maps",
        maneuver = Tpath.MAN_TURN_LEFT,
        distanceM = 150,
        street = "Bahnhofstrasse",
        remainingM = 2400,
        etaSeconds = 360,
    )
    val route = MirrorRouteBuilder.build(turn, anchor, 90.0, 7)
    expect("mirror geometryOnly false", false, route.geometryOnly)
    expect("mirror noBasemap false", false, route.noBasemap)
    expect("mirror routeId", 7, route.routeId)
    expect("mirror pointCount", 3, route.pointCount)
    expect("mirror step count", 1, route.steps.size)
    expect("mirror step maneuver", Tpath.MAN_TURN_LEFT, route.steps[0].maneuver)
    expect("mirror step street", "Bahnhofstrasse", route.steps[0].text)
    expect("mirror duration", 360, route.durationS)
    val decoded = TpathCodec.decodePolyline(route.polyline)
    check("mirror polyline decodes", decoded != null && decoded.size == 6)

    // Min step distance 20 m
    val zeroTurn = turn.copy(distanceM = 0, remainingM = null)
    val zeroRoute = MirrorRouteBuilder.build(zeroTurn, anchor, 0.0, 8)
    expect("mirror min distance 20m", 20, zeroRoute.distanceM)

    // Dedup throttle
    expect("first turn republishes", true, MirrorRouteBuilder.shouldRepublish(null, turn, 0L, 100L))
    expect("identical turn skipped", false, MirrorRouteBuilder.shouldRepublish(turn, turn, 1000L, 3000L))
    expect("maneuver change republishes immediately", true, MirrorRouteBuilder.shouldRepublish(turn, turn.copy(maneuver = Tpath.MAN_TURN_RIGHT), 1000L, 1100L))
    expect("small dist change ignored", false, MirrorRouteBuilder.shouldRepublish(turn, turn.copy(distanceM = 142), 1000L, 3000L))
    expect("dist change >=10m under 150m allowed after 1.2s", true, MirrorRouteBuilder.shouldRepublish(turn, turn.copy(distanceM = 140), 1000L, 2300L))
    expect("dist change blocked before 1.2s", false, MirrorRouteBuilder.shouldRepublish(turn, turn.copy(distanceM = 120), 1000L, 1500L))
    expect("eta change waits 5s", false, MirrorRouteBuilder.shouldRepublish(turn, turn.copy(etaSeconds = 300), 1000L, 4000L))
    expect("eta change fires after 5s", true, MirrorRouteBuilder.shouldRepublish(turn, turn.copy(etaSeconds = 300), 1000L, 6100L))
}

private fun shareParserChecks() {
    // 1. !3d!4d exact Google Maps pin
    val bang = ShareDestinationParser.parse(
        "https://www.google.com/maps/place/Zurich/@47.3000,8.5000,14z/data=!3m1!4b1!3d47.37690!4d8.54170",
    ) as? ParsedDestination.Coordinates
    check("!3d!4d beats @lat,lon", bang != null && abs(bang.latitude - 47.3769) < 1e-5 && abs(bang.longitude - 8.5417) < 1e-5)

    // 2. geo: URI with coords
    val geo = ShareDestinationParser.parse(null, null, "geo:48.8566,2.3522?q=48.8566,2.3522(Eiffel+Tower)") as? ParsedDestination.Coordinates
    check("geo: coords parsed", geo != null && abs(geo.latitude - 48.8566) < 1e-4 && abs(geo.longitude - 2.3522) < 1e-4)

    // 3. geo:0,0?q= query
    val geoQ = ShareDestinationParser.parse(null, null, "geo:0,0?q=Central+Station+Zurich") as? ParsedDestination.Query
    expect("geo:0,0 query", "Central Station Zurich", geoQ?.text)

    // 4. Query param destination=lat,lon
    val dst = ShareDestinationParser.parse("https://www.google.com/maps/dir/?api=1&destination=52.5200,13.4050") as? ParsedDestination.Coordinates
    check("destination= coords", dst != null && abs(dst.latitude - 52.52) < 1e-4 && abs(dst.longitude - 13.405) < 1e-4)

    // 5. @lat,lon URL
    val at = ShareDestinationParser.parse("https://www.google.com/maps/@35.6762,139.6503,15z") as? ParsedDestination.Coordinates
    check("@lat,lon coords", at != null && abs(at.latitude - 35.6762) < 1e-4 && abs(at.longitude - 139.6503) < 1e-4)

    // 6. Short URL with fallback label
    val short = ShareDestinationParser.parse("Coffee Roasters\nhttps://maps.app.goo.gl/AbCdEf12345") as? ParsedDestination.ShortUrl
    expect("short url parsed", "https://maps.app.goo.gl/AbCdEf12345", short?.url)
    expect("short url label", "Coffee Roasters", short?.fallbackLabel)

    // 7. g.co short URL
    val gco = ShareDestinationParser.parse("https://g.co/kgs/99999", "Museum") as? ParsedDestination.ShortUrl
    expect("g.co url parsed", "https://g.co/kgs/99999", gco?.url)
    expect("g.co subject label", "Museum", gco?.fallbackLabel)

    // 8. Query param text
    val qText = ShareDestinationParser.parse("https://maps.google.com/?q=Airport+Terminal+1") as? ParsedDestination.Query
    expect("q= text parsed", "Airport Terminal 1", qText?.text)

    // 9. /maps/place/ path
    val place = ShareDestinationParser.parse("https://www.google.com/maps/place/Kunsthaus+Zurich/") as? ParsedDestination.Query
    expect("place path parsed", "Kunsthaus Zurich", place?.text)

    // 10. Bare lat, lon
    val bare = ShareDestinationParser.parse("Meet here: 47.3769, 8.5417") as? ParsedDestination.Coordinates
    check("bare coords parsed", bare != null && abs(bare.latitude - 47.3769) < 1e-4 && abs(bare.longitude - 8.5417) < 1e-4)

    // 11. Out-of-range coords rejected
    val bad = ShareDestinationParser.parse("95.1234, 200.5678")
    check("invalid coords do not return Coordinates", bad !is ParsedDestination.Coordinates)

    // 12. Plain address text
    val plain = ShareDestinationParser.parse("Bahnhofstrasse 1, 8001 Zurich") as? ParsedDestination.Query
    expect("plain text query", "Bahnhofstrasse 1, 8001 Zurich", plain?.text)

    // 13. Empty input -> null
    expect("empty returns null", null, ShareDestinationParser.parse("   ", null, null))
}

private fun osrmChecks() {
    expect("depart", Tpath.MAN_DEPART, OsrmManeuverMapper.mapManeuver("depart", ""))
    expect("arrive", Tpath.MAN_ARRIVE, OsrmManeuverMapper.mapManeuver("arrive", "left"))
    expect("turn left", Tpath.MAN_TURN_LEFT, OsrmManeuverMapper.mapManeuver("turn", "left"))
    expect("turn sharp right", Tpath.MAN_SHARP_RIGHT, OsrmManeuverMapper.mapManeuver("turn", "sharp right"))
    expect("end of road slight left", Tpath.MAN_SLIGHT_LEFT, OsrmManeuverMapper.mapManeuver("end of road", "slight left"))
    expect("turn uturn", Tpath.MAN_UTURN, OsrmManeuverMapper.mapManeuver("turn", "uturn"))
    expect("roundabout", Tpath.MAN_ROUNDABOUT_ENTER, OsrmManeuverMapper.mapManeuver("roundabout", "right"))
    expect("exit rotary", Tpath.MAN_ROUNDABOUT_EXIT, OsrmManeuverMapper.mapManeuver("exit rotary", "right"))
    expect("merge", Tpath.MAN_MERGE, OsrmManeuverMapper.mapManeuver("merge", "slight left"))
    expect("fork right", Tpath.MAN_FORK_RIGHT, OsrmManeuverMapper.mapManeuver("fork", "right"))
    expect("on ramp", Tpath.MAN_ON_RAMP, OsrmManeuverMapper.mapManeuver("on ramp", "right"))
    expect("off ramp", Tpath.MAN_OFF_RAMP, OsrmManeuverMapper.mapManeuver("off ramp", "right"))
    expect("continue left -> keep left", Tpath.MAN_KEEP_LEFT, OsrmManeuverMapper.mapManeuver("continue", "left"))

    expect("instruction prefers roadName", "Main St", OsrmManeuverMapper.formatInstruction("turn", "left", "Main St", "A1"))
    expect("instruction falls back to ref", "A1", OsrmManeuverMapper.formatInstruction("merge", "right", "", "A1"))
    expect("instruction falls back to label", "Turn left", OsrmManeuverMapper.formatInstruction("turn", "left", "", ""))
}

private fun mercatorChecks() {
    val lon = 8.5417
    val lat = 47.3769
    val mx = WebMercatorMath.mercatorX(lon)
    val my = WebMercatorMath.mercatorY(lat)
    check("lon round trip", abs(WebMercatorMath.lonFromMercatorX(mx) - lon) < 1e-9)
    check("lat round trip", abs(WebMercatorMath.latFromMercatorY(my) - lat) < 1e-9)

    val vp = WebMercatorMath.viewportAround(lat, lon, 16, 468)
    expect("vp zoom", 16, vp.zoom)
    expect("vp size", 468, vp.sizePx)
    check("center inside vp lat", lat > vp.south && lat < vp.north)
    check("center inside vp lon", lon > vp.west && lon < vp.east)
    check("tx1 >= tx0", vp.tx1 >= vp.tx0)
    check("ty1 >= ty0", vp.ty1 >= vp.ty0)

    val zSmall = WebMercatorMath.chooseZoomForBounds(47.37, 8.53, 47.38, 8.545, 468, 11, 16)
    val zBig = WebMercatorMath.chooseZoomForBounds(47.20, 8.30, 47.60, 8.80, 468, 11, 16)
    check("small route picks higher zoom ($zSmall > $zBig)", zSmall > zBig)

    expect("center not near edge", false, WebMercatorMath.isNearEdge(lat, lon, vp.south, vp.west, vp.north, vp.east))
    expect("border point is near edge", true, WebMercatorMath.isNearEdge(vp.north - 0.0001, lon, vp.south, vp.west, vp.north, vp.east))
}

fun main() {
    notificationChecks()
    iconClassifierChecks()
    mirrorRouteChecks()
    shareParserChecks()
    osrmChecks()
    mercatorChecks()

    println("$checks checks, $failures failure(s)")
    if (failures > 0) {
        kotlin.system.exitProcess(1)
    }
}
