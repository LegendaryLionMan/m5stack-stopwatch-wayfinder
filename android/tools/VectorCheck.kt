// VectorCheck.kt — cross-checks the Kotlin codec against the shared TPATH
// test vectors.
//
// The vectors in testvectors/vectors.json are generated from the normative C
// header (include/trip_path_protocol.h). This program rebuilds the same
// frames with the Kotlin codec and compares the bytes. If the Android app
// and the watch ever disagree about the wire format, this fails.
//
//   kotlinc VectorCheck.kt -cp tpath.jar -include-runtime -d vectorcheck.jar
//   java -jar vectorcheck.jar ../testvectors/vectors.json
//
// SPDX-License-Identifier: MIT

import com.wayfinder.tpath.Tpath
import com.wayfinder.tpath.TpathCodec
import com.wayfinder.tpath.TpathCodec.Frame
import java.io.File

private var checks = 0
private var failures = 0

private fun expect(name: String, expected: String, actual: String) {
    checks++
    if (expected != actual) {
        failures++
        println("  FAIL $name")
        println("       expected $expected")
        println("       actual   $actual")
    }
}

/** Pull "name" -> "hex" pairs out of the generated vectors file. */
private fun loadVectors(path: String): Map<String, String> {
    val text = File(path).readText()
    val out = HashMap<String, String>()
    val pattern = Regex("\"name\"\\s*:\\s*\"([^\"]+)\"[\\s\\S]*?\"hex\"\\s*:\\s*\"([0-9a-f]+)\"")
    for (match in pattern.findAll(text)) {
        out[match.groupValues[1]] = match.groupValues[2]
    }
    return out
}

private fun hex(bytes: ByteArray): String =
    bytes.joinToString("") { "%02x".format(it) }

private fun frameBytes(frame: Frame, seq: Int): String {
    frame.seq = seq
    return hex(TpathCodec.encode(frame))
}

fun main(args: Array<String>) {
    if (args.isEmpty()) {
        println("usage: VectorCheck <vectors.json>")
        return
    }
    val vectors = loadVectors(args[0])
    if (vectors.isEmpty()) {
        println("FAIL: no vectors found in ${args[0]}")
        failures++
    }

    // --- phone -> watch ------------------------------------------------
    expect(
        "HELLO",
        vectors["HELLO"].orEmpty(),
        frameBytes(TpathCodec.hello(0x0102, 0x0F, 0x1F, "TrailPhone"), 0),
    )
    expect(
        "SET_VIEW",
        vectors["SET_VIEW"].orEmpty(),
        frameBytes(TpathCodec.setView(2, 15, 12), 1),
    )
    expect(
        "SET_OPTIONS",
        vectors["SET_OPTIONS"].orEmpty(),
        frameBytes(TpathCodec.setOptions(0x001F, 60, 30), 2),
    )
    expect(
        "PING",
        vectors["PING"].orEmpty(),
        frameBytes(TpathCodec.ping(0xDEADBEEF.toInt()), 3),
    )
    expect(
        "ROUTE_CLEAR",
        vectors["ROUTE_CLEAR"].orEmpty(),
        frameBytes(Frame(Tpath.MSG_ROUTE_CLEAR, 0, 0, ByteArray(0)), 4),
    )
    val polyline = "ipkcFfichVnP@j@BLoFVwM{E?"
    expect(
        "ROUTE_META",
        vectors["ROUTE_META"].orEmpty(),
        frameBytes(
            TpathCodec.routeMeta(
                routeId = 0x2A2A2A2A,
                polylineLen = polyline.length,
                pointCount = 12,
                distanceM = 772,
                durationS = 165,
                stepCount = 4,
                southE7 = 385000000,
                westE7 = -122200000,
                northE7 = 385200000,
                eastE7 = -122000000,
                zoomHint = 15,
                flags = 0x03,
            ),
            10,
        ),
    )
    expect(
        "POLYLINE_CHUNK",
        vectors["POLYLINE_CHUNK"].orEmpty(),
        frameBytes(
            TpathCodec.polylineChunk(0, 1, polyline.toByteArray()),
            11,
        ),
    )
    expect(
        "STEP",
        vectors["STEP"].orEmpty(),
        frameBytes(TpathCodec.step(3, Tpath.MAN_TURN_LEFT, 385000000, -122200000, "Turn left"), 12),
    )
    expect(
        "HAZARD",
        vectors["HAZARD"].orEmpty(),
        frameBytes(
            TpathCodec.hazard(Tpath.HAZARD_SPEED_CAMERA, 50, 250, 385000000, -122200000),
            14,
        ),
    )
    expect(
        "FIX",
        vectors["FIX"].orEmpty(),
        frameBytes(
            TpathCodec.fix(
                latE7 = 385000420,
                lonE7 = -122200150,
                speedCms = 1125,
                bearingDegX10 = 2730,
                accuracyCm = 850,
                unixTime = 1796112000,
                satellites = 11,
                flags = 0x07,
            ),
            13,
        ),
    )

    val synthJpeg = ByteArray(4 + 32 + 2)
    synthJpeg[0] = 0xFF.toByte()
    synthJpeg[1] = 0xD8.toByte()
    synthJpeg[2] = 0xFF.toByte()
    synthJpeg[3] = 0xE0.toByte()
    for (i in 0 until 8) {
        synthJpeg[4 + i * 4 + 0] = 0x4D
        synthJpeg[4 + i * 4 + 1] = 0x35
        synthJpeg[4 + i * 4 + 2] = 0x53
        synthJpeg[4 + i * 4 + 3] = 0x54
    }
    synthJpeg[synthJpeg.size - 2] = 0xFF.toByte()
    synthJpeg[synthJpeg.size - 1] = 0xD9.toByte()
    val jpegCrc = TpathCodec.crc16(synthJpeg)

    expect(
        "BASEMAP_BEGIN",
        vectors["BASEMAP_BEGIN"].orEmpty(),
        frameBytes(
            TpathCodec.basemapBegin(
                mapId = 0x0000BEEF,
                jpegLen = synthJpeg.size,
                width = 468,
                height = 468,
                crc = jpegCrc,
                zoom = 15,
                format = 1,
                southE7 = 385000000,
                westE7 = -122200000,
                northE7 = 385200000,
                eastE7 = -122000000,
            ),
            20,
        ),
    )
    expect(
        "BASEMAP_CHUNK",
        vectors["BASEMAP_CHUNK"].orEmpty(),
        frameBytes(TpathCodec.basemapChunk(0, 1, synthJpeg), 21),
    )
    expect(
        "BASEMAP_END",
        vectors["BASEMAP_END"].orEmpty(),
        frameBytes(TpathCodec.basemapEnd(0x0000BEEF, jpegCrc), 22),
    )

    // --- the polyline decoder agrees with the C implementation ---------
    val decoded = TpathCodec.decodePolyline("_p~iF~ps|U_ulLnnqC_mqNvxq`@")
    checks++
    if (decoded == null || decoded.size != 6) {
        failures++
        println("  FAIL polyline: got ${decoded?.size ?: -1} values")
    } else {
        val expected = doubleArrayOf(38.5, -120.2, 40.7, -120.95, 43.252, -126.453)
        for (i in expected.indices) {
            if (kotlin.math.abs(decoded[i] - expected[i]) > 1e-5) {
                failures++
                println("  FAIL polyline value $i: ${decoded[i]} != ${expected[i]}")
                break
            }
        }
    }

    // --- the CRC agrees with the C implementation ------------------------
    checks++
    val crc = TpathCodec.crc16("123456789".toByteArray())
    if (crc != 0x29B1) {
        failures++
        println("  FAIL crc: ${"%04x".format(crc)} != 29b1")
    }

    // --- the frame reader reassembles a split stream --------------------
    checks++
    val hello = TpathCodec.hello(1, 0x0F, 0x1F, "Phone")
    hello.seq = 7
    val wire = TpathCodec.encode(hello)
    val reader = TpathCodec.FrameReader()
    for (i in 0 until wire.size - 1) {
        reader.feed(byteArrayOf(wire[i]))
        if (reader.next() != null) {
            failures++
            println("  FAIL frame reader emitted a frame too early")
            break
        }
    }
    reader.feed(byteArrayOf(wire[wire.size - 1]))
    val recovered = reader.next()
    if (recovered == null || recovered.type != Tpath.MSG_HELLO || recovered.seq != 7) {
        failures++
        println("  FAIL frame reader did not reassemble the frame")
    }

    println("$checks checks, $failures failure(s)")
    if (failures > 0) {
        kotlin.system.exitProcess(1)
    }
}
