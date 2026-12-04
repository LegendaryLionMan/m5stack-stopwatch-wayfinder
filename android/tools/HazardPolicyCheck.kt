// HazardPolicyCheck.kt — the phone-side hazard decision, on a plain JVM.
//
// The tracker, the country policy and the Overpass query box are pure Kotlin,
// so the whole decision ("is there a camera ahead, and does this country alert
// at all?") runs without a phone. The Android pieces — Overpass, the geocoder,
// logcat — arrive through interfaces, and the fakes below stand in for them.
//
//   kotlinc <the pure sources> HazardPolicyCheck.kt -include-runtime -d hazardcheck.jar
//   java -jar hazardcheck.jar
//
// SPDX-License-Identifier: MIT

import com.wayfinder.companion.data.CameraCell
import com.wayfinder.companion.data.CameraSource
import com.wayfinder.companion.data.CountryPolicy
import com.wayfinder.companion.data.CountryResolver
import com.wayfinder.companion.data.HazardLog
import com.wayfinder.companion.data.HazardTracker
import com.wayfinder.companion.data.RouteProjection
import com.wayfinder.companion.data.SpeedCamera
import com.wayfinder.tpath.Tpath
import com.wayfinder.tpath.TpathCodec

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

// ------------------------------------------------------------------ fakes

private class FakeSource(private val cameras: List<SpeedCamera>) : CameraSource {
    var fetches = 0

    override fun fetch(latitude: Double, longitude: Double): List<SpeedCamera> {
        fetches++
        return cameras
    }
}

private class FakeResolver(private val code: String?) : CountryResolver {
    var calls = 0

    override fun countryAt(latitude: Double, longitude: Double): String? {
        calls++
        return code
    }
}

private class RecordingLog : HazardLog {
    val lines = ArrayList<String>()

    override fun info(message: String) {
        lines.add(message)
    }

    override fun warn(message: String) {
        lines.add(message)
    }
}

// ------------------------------------------------------------------ route

/**
 * Google's encoded polyline, precision 5: the inverse of
 * `TpathCodec.decodePolyline`. The app never encodes a polyline, so this
 * exists only to give the check a route to drive.
 */
private fun encodePolyline(points: List<Pair<Double, Double>>): String {
    val out = StringBuilder()
    var lastLat = 0L
    var lastLon = 0L
    for ((lat, lon) in points) {
        val iLat = Math.round(lat * 1e5)
        val iLon = Math.round(lon * 1e5)
        out.append(encodeValue(iLat - lastLat))
        out.append(encodeValue(iLon - lastLon))
        lastLat = iLat
        lastLon = iLon
    }
    return out.toString()
}

private fun encodeValue(value: Long): String {
    var v = value shl 1
    if (value < 0) {
        v = v.inv()
    }
    val out = StringBuilder()
    while (v >= 0x20) {
        out.append(((0x20 or (v.toInt() and 0x1F)) + 63).toChar())
        v = v shr 5
    }
    out.append((v.toInt() + 63).toChar())
    return out.toString()
}

/** A straight road heading east, nine points about 74 m apart. */
private const val ROUTE_LAT = 48.2
private const val ROUTE_LON = 11.5

private fun routePolyline(): String =
    encodePolyline((0..8).map { ROUTE_LAT to (ROUTE_LON + it * 0.001) })

/** The camera sits between the fifth and sixth points, facing the way we drive. */
private fun cameraAhead() = SpeedCamera(ROUTE_LAT, ROUTE_LON + 0.0045, 50, 90)

private fun now() = System.currentTimeMillis()

// ----------------------------------------------------------------- frames

private fun kind(frame: TpathCodec.Frame): Int = frame.payload[0].toInt() and 0xFF

private fun limit(frame: TpathCodec.Frame): Int = frame.payload[1].toInt() and 0xFF

private fun distance(frame: TpathCodec.Frame): Int =
    (frame.payload[2].toInt() and 0xFF) or ((frame.payload[3].toInt() and 0xFF) shl 8)

// ------------------------------------------------------------------ tests

private fun policyTable() {
    val shipped = CountryPolicy()
    expect("the bundled table alerts by default", true, shipped.alertsFor("DE"))
    expect("an unknown country follows the default", true, shipped.alertsFor(null))
    expect("no country is opted out today", true, CountryPolicy.SHIPPED.isEmpty())

    val optOut = CountryPolicy(overrides = mapOf("DE" to false))
    expect("an opted-out country is silenced", false, optOut.alertsFor("DE"))
    expect("the code is matched case-insensitively", false, optOut.alertsFor("de"))
    expect("a country that is not listed still alerts", true, optOut.alertsFor("FR"))
    expect("an unknown country still alerts", true, optOut.alertsFor(null))
    expect("a blank code is unknown, not a country", true, optOut.alertsFor("  "))

    val offByDefault = CountryPolicy(default = false, overrides = mapOf("FR" to true))
    expect("the default can be flipped", false, offByDefault.alertsFor("DE"))
    expect("an explicit opt-in beats the default", true, offByDefault.alertsFor("FR"))
    expect("an unknown country follows the flipped default", false, offByDefault.alertsFor(null))
}

private fun queryBoxPrivacy() {
    val a = CameraCell.box(48.20004, 11.50004)
    val b = CameraCell.box(48.20009, 11.50009)
    expect("two fixes in one cell share the query box", a.toList(), b.toList())
    expect("the box is centred on the cell latitude", 48.2 - CameraCell.BOX_DEG, a[0])
    expect("the box is centred on the cell longitude", 11.5 - CameraCell.BOX_DEG, a[2])

    val other = CameraCell.box(48.20004, 11.51004)
    expect("a different cell gets a different box", false, a.toList() == other.toList())

    check("the first fix is inside its box", inside(a, 48.20004, 11.50004))
    check("the second fix is inside the same box", inside(a, 48.20009, 11.50009))
}

private fun inside(box: DoubleArray, latitude: Double, longitude: Double): Boolean =
    latitude >= box[0] && latitude <= box[1] && longitude >= box[2] && longitude <= box[3]

/** The behaviour that has to survive the country gate. */
private fun alertLifecycle() {
    val polyline = routePolyline()
    val points = TpathCodec.decodePolyline(polyline)
    check("the check's own route decodes", points != null && points.size == 18)
    if (points == null) {
        return
    }

    val camera = cameraAhead()
    val tracker = HazardTracker(FakeSource(listOf(camera)))
    tracker.refresh(ROUTE_LAT, ROUTE_LON + 0.002)

    val first = tracker.update(0L, ROUTE_LAT, ROUTE_LON + 0.002, 90.0, polyline)
    check("a camera ahead on the route raises an alert", first != null)
    if (first == null) {
        return
    }
    expect("the frame is a HAZARD", Tpath.MSG_HAZARD, first.type)
    expect("the kind is a speed camera", Tpath.HAZARD_SPEED_CAMERA, kind(first))
    expect("the limit travels with it", 50, limit(first))

    val here = RouteProjection.project(points, ROUTE_LAT, ROUTE_LON + 0.002).first
    val there = RouteProjection.project(points, camera.latitude, camera.longitude).first
    expect("the distance is the gap along the route", (there - here).toInt(), distance(first))

    // A move of a few metres is not worth a frame: the watch counts down itself.
    expect(
        "a move of a few metres says nothing",
        null,
        tracker.update(0L, ROUTE_LAT, ROUTE_LON + 0.00205, 90.0, polyline),
    )
    val moved = tracker.update(0L, ROUTE_LAT, ROUTE_LON + 0.0025, 90.0, polyline)
    check("a move of 37 m re-sends", moved != null)
    expect("still the same camera", Tpath.HAZARD_SPEED_CAMERA, moved?.let(::kind))

    val cleared = tracker.update(0L, ROUTE_LAT, ROUTE_LON + 0.006, 90.0, polyline)
    expect("passing the camera clears the alert", Tpath.HAZARD_NONE, cleared?.let(::kind))
    expect(
        "and then nothing more is sent",
        null,
        tracker.update(0L, ROUTE_LAT, ROUTE_LON + 0.006, 90.0, polyline),
    )

    expect(
        "no route, no alert",
        null,
        tracker.update(0L, ROUTE_LAT, ROUTE_LON + 0.002, 90.0, null),
    )
    expect(
        "off the route, no alert",
        null,
        tracker.update(0L, ROUTE_LAT + 0.01, ROUTE_LON + 0.002, 90.0, polyline),
    )

    // A camera that enforces the opposite direction is not ours.
    val facing = SpeedCamera(camera.latitude, camera.longitude, 50, 270)
    val other = HazardTracker(FakeSource(listOf(facing)))
    other.refresh(ROUTE_LAT, ROUTE_LON + 0.002)
    expect(
        "a camera facing against the traffic is skipped",
        null,
        other.update(0L, ROUTE_LAT, ROUTE_LON + 0.002, 90.0, polyline),
    )
}

private fun countryGating() {
    val polyline = routePolyline()
    val camera = cameraAhead()
    val source = FakeSource(listOf(camera))
    val policy = CountryPolicy(overrides = mapOf("DE" to false))
    val tracker = HazardTracker(source, policy)
    val log = RecordingLog()

    // A session must not start silent: the country is not known yet.
    check("alerts are on before the country is known", tracker.alertsEnabled())
    expect("the first lookup is due", true, tracker.needsCountry(now(), ROUTE_LAT, ROUTE_LON + 0.002))

    // The camera is fetched and alerted while the country is unknown.
    expect("the first fetch is due", true, tracker.needsRefresh(now(), ROUTE_LAT, ROUTE_LON + 0.002))
    tracker.refresh(ROUTE_LAT, ROUTE_LON + 0.002)
    val alerted = tracker.update(0L, ROUTE_LAT, ROUTE_LON + 0.002, 90.0, polyline)
    expect("the alert goes out while the country is unknown", Tpath.HAZARD_SPEED_CAMERA, alerted?.let(::kind))

    val resolver = FakeResolver("DE")
    expect("the resolved code comes back", "DE", tracker.resolveCountry(resolver, ROUTE_LAT, ROUTE_LON + 0.002))
    expect("the lookup ran once", 1, resolver.calls)
    expect("alerts are off in the opted-out country", false, tracker.alertsEnabled())
    expect("no lookup inside the retry floor", false, tracker.needsCountry(now(), ROUTE_LAT, ROUTE_LON + 0.002))
    expect("no fetch is due while alerts are off", false, tracker.needsRefresh(now(), ROUTE_LAT, ROUTE_LON + 0.002))

    val cleared = tracker.update(0L, ROUTE_LAT, ROUTE_LON + 0.002, 90.0, polyline)
    expect("switching the country off takes the pill down once", Tpath.HAZARD_NONE, cleared?.let(::kind))
    expect(
        "and then nothing more is sent",
        null,
        tracker.update(0L, ROUTE_LAT, ROUTE_LON + 0.002, 90.0, polyline),
    )

    // A fetch that was already queued must not spend a query once alerts are off.
    val fetches = source.fetches
    tracker.refresh(ROUTE_LAT, ROUTE_LON + 0.002)
    expect("a queued fetch does not spend a query", fetches, source.fetches)

    // Crossing into a country that alerts brings the alert back.
    tracker.resolveCountry(FakeResolver("FR"), ROUTE_LAT, ROUTE_LON + 0.002)
    expect("alerts are on again in a country that allows them", true, tracker.alertsEnabled())
    val back = tracker.update(0L, ROUTE_LAT, ROUTE_LON + 0.002, 90.0, polyline)
    expect("the camera alerts again", Tpath.HAZARD_SPEED_CAMERA, back?.let(::kind))

    // The seam logs, so a silent policy is visible in logcat.
    val logging = HazardTracker(FakeSource(emptyList()), policy, log)
    logging.resolveCountry(FakeResolver("DE"), ROUTE_LAT, ROUTE_LON)
    check("the resolution is logged", log.lines.any { it.contains("alerts off") })
}

private fun countryLookups() {
    val polyline = routePolyline()
    val camera = cameraAhead()

    // A lookup that fails must never silence an alert.
    val failed = HazardTracker(FakeSource(listOf(camera)), CountryPolicy())
    failed.refresh(ROUTE_LAT, ROUTE_LON + 0.002)
    expect("the first lookup is due", true, failed.needsCountry(now(), ROUTE_LAT, ROUTE_LON + 0.002))
    expect("a failed lookup resolves to nothing", null, failed.resolveCountry(FakeResolver(null), ROUTE_LAT, ROUTE_LON + 0.002))
    expect("an unknown country keeps the default", true, failed.alertsEnabled())
    val still = failed.update(0L, ROUTE_LAT, ROUTE_LON + 0.002, 90.0, polyline)
    expect("a failed lookup still alerts", Tpath.HAZARD_SPEED_CAMERA, still?.let(::kind))

    expect("no lookup inside the retry floor", false, failed.needsCountry(now(), ROUTE_LAT, ROUTE_LON + 0.002))
    expect("an unknown country is retried after the floor", true, failed.needsCountry(now() + 61_000, ROUTE_LAT, ROUTE_LON + 0.002))

    val known = HazardTracker(FakeSource(emptyList()), CountryPolicy())
    known.resolveCountry(FakeResolver("FR"), ROUTE_LAT, ROUTE_LON)
    expect(
        "a known country is not looked up again nearby",
        false,
        known.needsCountry(now() + 61_000, ROUTE_LAT + 0.2, ROUTE_LON + 0.2),
    )
    expect(
        "crossing a border asks again",
        true,
        known.needsCountry(now() + 61_000, ROUTE_LAT + 0.6, ROUTE_LON),
    )
    expect(
        "but not inside the retry floor",
        false,
        known.needsCountry(now(), ROUTE_LAT + 0.6, ROUTE_LON),
    )

    // The camera cache still behaves while alerts are on.
    val caching = HazardTracker(FakeSource(listOf(camera)))
    caching.refresh(ROUTE_LAT, ROUTE_LON + 0.002)
    expect("no fetch inside the cached box", false, caching.needsRefresh(now(), ROUTE_LAT, ROUTE_LON + 0.003))
    expect(
        "a fetch is due outside the box after the floor",
        true,
        caching.needsRefresh(now() + 61_000, ROUTE_LAT + 0.05, ROUTE_LON + 0.002),
    )
    expect(
        "but not inside the retry floor",
        false,
        caching.needsRefresh(now(), ROUTE_LAT + 0.05, ROUTE_LON + 0.002),
    )
}

fun main() {
    policyTable()
    queryBoxPrivacy()
    alertLifecycle()
    countryGating()
    countryLookups()

    println("$checks checks, $failures failure(s)")
    if (failures > 0) {
        kotlin.system.exitProcess(1)
    }
}
