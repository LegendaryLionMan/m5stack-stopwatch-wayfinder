package com.wayfinder.tpath

import java.io.ByteArrayOutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * The TPATH/1 codec: framing plus one builder or parser per message.
 *
 * Mirrors `core/tpath.h`. Pure Kotlin, no Android imports, so it can be
 * compiled and tested on a plain JVM against the shared test vectors.
 */
object TpathCodec {

    /** One protocol frame. */
    data class Frame(
        var type: Int = 0,
        var flags: Int = 0,
        var seq: Int = 0,
        var payload: ByteArray = ByteArray(0),
    ) {
        val requiresAck: Boolean get() = (flags and Tpath.FLAG_ACK_REQUIRED) != 0
    }

    // ------------------------------------------------------------- framing

    /** CRC-16/CCITT-FALSE: polynomial 0x1021, seed 0xFFFF, no reflection. */
    fun crc16(data: ByteArray, offset: Int = 0, length: Int = data.size - offset): Int {
        var crc = 0xFFFF
        for (i in offset until offset + length) {
            crc = crc xor ((data[i].toInt() and 0xFF) shl 8)
            repeat(8) {
                crc = if ((crc and 0x8000) != 0) {
                    ((crc shl 1) xor 0x1021) and 0xFFFF
                } else {
                    (crc shl 1) and 0xFFFF
                }
            }
        }
        return crc and 0xFFFF
    }

    /** Encode one frame. The payload must fit in [Tpath.MAX_PAYLOAD] bytes. */
    fun encode(frame: Frame): ByteArray {
        require(frame.payload.size <= Tpath.MAX_PAYLOAD) {
            "payload of ${frame.payload.size} bytes exceeds ${Tpath.MAX_PAYLOAD}"
        }
        val out = ByteArrayOutputStream(Tpath.FRAME_HEADER_SIZE + frame.payload.size)
        out.write(Tpath.MAGIC and 0xFF)
        out.write(Tpath.PROTO_VERSION and 0xFF)
        out.write(frame.type and 0xFF)
        out.write(frame.flags and 0xFF)
        out.write(frame.seq and 0xFF)
        out.write((frame.seq ushr 8) and 0xFF)
        out.write(frame.payload.size and 0xFF)
        out.write((frame.payload.size ushr 8) and 0xFF)
        out.write(frame.payload)
        return out.toByteArray()
    }

    /** Reassembles frames from a byte stream. */
    class FrameReader {
        private var buffer = ByteArray(0)

        fun feed(data: ByteArray) {
            val merged = ByteArray(buffer.size + data.size)
            System.arraycopy(buffer, 0, merged, 0, buffer.size)
            System.arraycopy(data, 0, merged, buffer.size, data.size)
            buffer = merged
        }

        /** Pop the next complete frame, or null when there is not one yet. */
        fun next(): Frame? {
            while (buffer.size >= Tpath.FRAME_HEADER_SIZE) {
                if ((buffer[0].toInt() and 0xFF) != Tpath.MAGIC) {
                    // Desynchronised: drop one byte and try again.
                    buffer = buffer.copyOfRange(1, buffer.size)
                    continue
                }
                val length = (buffer[6].toInt() and 0xFF) or
                    ((buffer[7].toInt() and 0xFF) shl 8)
                val total = Tpath.FRAME_HEADER_SIZE + length
                if (buffer.size < total) {
                    return null
                }
                val frame = Frame(
                    type = buffer[2].toInt() and 0xFF,
                    flags = buffer[3].toInt() and 0xFF,
                    seq = (buffer[4].toInt() and 0xFF) or
                        ((buffer[5].toInt() and 0xFF) shl 8),
                    payload = buffer.copyOfRange(Tpath.FRAME_HEADER_SIZE, total),
                )
                buffer = buffer.copyOfRange(total, buffer.size)
                return frame
            }
            return null
        }
    }

    // -------------------------------------------------------- little endian

    private fun le16(value: Int): ByteArray = byteArrayOf(
        (value and 0xFF).toByte(),
        ((value ushr 8) and 0xFF).toByte(),
    )

    private fun le32(value: Int): ByteArray = byteArrayOf(
        (value and 0xFF).toByte(),
        ((value ushr 8) and 0xFF).toByte(),
        ((value ushr 16) and 0xFF).toByte(),
        ((value ushr 24) and 0xFF).toByte(),
    )

    // ------------------------------------------------------------ builders

    fun hello(appVersion: Int, phoneCaps: Int, watchCaps: Int, name: String): Frame {
        val nameBytes = name.toByteArray(Charsets.UTF_8)
        val trimmed = if (nameBytes.size > 63) nameBytes.copyOf(63) else nameBytes
        val payload = ByteArrayOutputStream()
        payload.write(Tpath.PROTO_VERSION)
        payload.write(phoneCaps and 0xFF)
        payload.write(le16(appVersion))
        payload.write(le32(watchCaps))
        payload.write(le16(Tpath.MAX_FRAME))
        payload.write(trimmed.size)
        payload.write(trimmed)
        return Frame(Tpath.MSG_HELLO, Tpath.FLAG_ACK_REQUIRED, 0, payload.toByteArray())
    }

    fun setView(mode: Int, zoom: Int, paddingPct: Int): Frame =
        Frame(
            Tpath.MSG_SET_VIEW, 0, 0,
            byteArrayOf(mode.toByte(), zoom.toByte(), paddingPct.toByte(), 0),
        )

    fun setOptions(flags: Int, offrouteM: Int, refreshS: Int): Frame {
        val payload = ByteArrayOutputStream()
        payload.write(le16(flags))
        payload.write(le16(offrouteM))
        payload.write(le16(refreshS))
        payload.write(le16(0))
        return Frame(Tpath.MSG_SET_OPTIONS, 0, 0, payload.toByteArray())
    }

    fun ping(token: Int): Frame = Frame(Tpath.MSG_PING, 0, 0, le32(token))

    fun routeClear(): Frame = Frame(Tpath.MSG_ROUTE_CLEAR, 0, 0, ByteArray(0))

    fun routeMeta(
        routeId: Int,
        polylineLen: Int,
        pointCount: Int,
        distanceM: Int,
        durationS: Int,
        stepCount: Int,
        southE7: Int,
        westE7: Int,
        northE7: Int,
        eastE7: Int,
        zoomHint: Int,
        flags: Int,
    ): Frame {
        val payload = ByteArrayOutputStream()
        payload.write(le32(routeId))
        payload.write(le16(polylineLen))
        payload.write(le16(pointCount))
        payload.write(le32(distanceM))
        payload.write(le32(durationS))
        payload.write(le16(stepCount))
        payload.write(le32(southE7))
        payload.write(le32(westE7))
        payload.write(le32(northE7))
        payload.write(le32(eastE7))
        payload.write(zoomHint and 0xFF)
        payload.write(flags and 0xFF)
        return Frame(
            Tpath.MSG_ROUTE_META,
            Tpath.FLAG_ACK_REQUIRED or Tpath.FLAG_FRAGMENT,
            0,
            payload.toByteArray(),
        )
    }

    fun polylineChunk(index: Int, count: Int, data: ByteArray): Frame {
        val payload = ByteArrayOutputStream()
        payload.write(le16(index))
        payload.write(le16(count))
        payload.write(data)
        return Frame(Tpath.MSG_POLYLINE_CHUNK, Tpath.FLAG_FRAGMENT, 0, payload.toByteArray())
    }

    fun step(index: Int, maneuver: Int, latE7: Int, lonE7: Int, text: String): Frame {
        val textBytes = text.toByteArray(Charsets.UTF_8)
        val trimmed = if (textBytes.size > Tpath.MAX_TEXT) {
            textBytes.copyOf(Tpath.MAX_TEXT)
        } else {
            textBytes
        }
        val payload = ByteArrayOutputStream()
        payload.write(le16(index))
        payload.write(maneuver and 0xFF)
        payload.write(if (trimmed.isEmpty()) 0 else Tpath.STEP_HAS_TEXT)
        payload.write(le32(latE7))
        payload.write(le32(lonE7))
        payload.write(trimmed.size)
        payload.write(trimmed)
        return Frame(Tpath.MSG_STEP, 0, 0, payload.toByteArray())
    }

    fun hazard(
        kind: Int,
        speedLimitKmh: Int,
        distanceM: Int,
        latE7: Int,
        lonE7: Int,
    ): Frame {
        val payload = ByteArrayOutputStream()
        payload.write(kind and 0xFF)
        payload.write(speedLimitKmh and 0xFF)
        payload.write(le16(distanceM))
        payload.write(le32(latE7))
        payload.write(le32(lonE7))
        return Frame(Tpath.MSG_HAZARD, 0, 0, payload.toByteArray())
    }

    fun fix(
        latE7: Int,
        lonE7: Int,
        speedCms: Int,
        bearingDegX10: Int,
        accuracyCm: Int,
        unixTime: Int,
        satellites: Int,
        flags: Int,
    ): Frame {
        val payload = ByteArrayOutputStream()
        payload.write(le32(latE7))
        payload.write(le32(lonE7))
        payload.write(le16(speedCms))
        payload.write(le16(bearingDegX10))
        payload.write(le16(accuracyCm))
        payload.write(le32(unixTime))
        payload.write(satellites and 0xFF)
        payload.write(flags and 0xFF)
        return Frame(Tpath.MSG_FIX, 0, 0, payload.toByteArray())
    }

    fun basemapBegin(
        mapId: Int,
        jpegLen: Int,
        width: Int,
        height: Int,
        crc: Int,
        zoom: Int,
        format: Int,
        southE7: Int,
        westE7: Int,
        northE7: Int,
        eastE7: Int,
    ): Frame {
        val payload = ByteArrayOutputStream()
        payload.write(le32(mapId))
        payload.write(le32(jpegLen))
        payload.write(le16(width))
        payload.write(le16(height))
        payload.write(le16(crc))
        payload.write(zoom and 0xFF)
        payload.write(format and 0xFF)
        payload.write(le32(southE7))
        payload.write(le32(westE7))
        payload.write(le32(northE7))
        payload.write(le32(eastE7))
        return Frame(
            Tpath.MSG_BASEMAP_BEGIN,
            Tpath.FLAG_ACK_REQUIRED or Tpath.FLAG_FRAGMENT,
            0,
            payload.toByteArray(),
        )
    }

    fun basemapChunk(index: Int, count: Int, data: ByteArray): Frame {
        val payload = ByteArrayOutputStream()
        payload.write(le16(index))
        payload.write(le16(count))
        payload.write(data)
        return Frame(Tpath.MSG_BASEMAP_CHUNK, Tpath.FLAG_FRAGMENT, 0, payload.toByteArray())
    }

    fun basemapEnd(mapId: Int, crc: Int): Frame {
        val payload = ByteArrayOutputStream()
        payload.write(le32(mapId))
        payload.write(le16(crc))
        return Frame(Tpath.MSG_BASEMAP_END, 0, 0, payload.toByteArray())
    }

    // ------------------------------------------------------------ parsers

    data class HelloAck(
        val protoVersion: Int = 0,
        val accepted: Int = 0,
        val reason: Int = 0,
        val watchCaps: Int = 0,
        val attMtu: Int = 0,
        val creditWindow: Int = 0,
        val watchAppVersion: Int = 0,
        val freePsramKb: Int = 0,
    )

    fun parseHelloAck(frame: Frame): HelloAck? {
        if (frame.type != Tpath.MSG_HELLO_ACK || frame.payload.size < 15) return null
        val b = ByteBuffer.wrap(frame.payload).order(ByteOrder.LITTLE_ENDIAN)
        return HelloAck(
            protoVersion = b.get().toInt() and 0xFF,
            accepted = b.get().toInt() and 0xFF,
            reason = b.get().toInt() and 0xFF,
            watchCaps = b.int,
            attMtu = b.short.toInt() and 0xFFFF,
            creditWindow = b.short.toInt() and 0xFFFF,
            watchAppVersion = b.short.toInt() and 0xFFFF,
            freePsramKb = b.short.toInt() and 0xFFFF,
        )
    }

    data class RouteReady(
        val routeId: Int = 0,
        val decodedPoints: Int = 0,
        val decodeMs: Int = 0,
    )

    fun parseRouteReady(frame: Frame): RouteReady? {
        if (frame.type != Tpath.MSG_ROUTE_READY || frame.payload.size < 8) return null
        val b = ByteBuffer.wrap(frame.payload).order(ByteOrder.LITTLE_ENDIAN)
        return RouteReady(b.int, b.short.toInt() and 0xFFFF, b.short.toInt() and 0xFFFF)
    }

    data class BasemapReady(
        val mapId: Int = 0,
        val decodeMs: Int = 0,
        val crcOk: Int = 0,
    )

    fun parseBasemapReady(frame: Frame): BasemapReady? {
        if (frame.type != Tpath.MSG_BASEMAP_READY || frame.payload.size < 8) return null
        val b = ByteBuffer.wrap(frame.payload).order(ByteOrder.LITTLE_ENDIAN)
        return BasemapReady(b.int, b.short.toInt() and 0xFFFF, b.get().toInt() and 0xFF)
    }

    data class Ack(
        val ackSeq: Int = 0,
        val bitmap: Int = 0,
    )

    fun parseAck(frame: Frame): Ack? {
        if (frame.type != Tpath.MSG_ACK || frame.payload.size < 7) return null
        val b = ByteBuffer.wrap(frame.payload).order(ByteOrder.LITTLE_ENDIAN)
        return Ack(b.short.toInt() and 0xFFFF, b.int)
    }

    data class StateMessage(
        val state: Int = 0,
        val reason: Int = 0,
        val batteryPct: Int = 0,
        val rssiDbm: Int = 0,
        val freePsramKb: Int = 0,
        val freeDramKb: Int = 0,
        val uptimeS: Int = 0,
    )

    fun parseState(frame: Frame): StateMessage? {
        if (frame.type != Tpath.MSG_STATE || frame.payload.size < 12) return null
        val b = ByteBuffer.wrap(frame.payload).order(ByteOrder.LITTLE_ENDIAN)
        return StateMessage(
            state = b.get().toInt() and 0xFF,
            reason = b.get().toInt() and 0xFF,
            batteryPct = b.get().toInt() and 0xFF,
            rssiDbm = b.get().toInt(),
            freePsramKb = b.short.toInt() and 0xFFFF,
            freeDramKb = b.short.toInt() and 0xFFFF,
            uptimeS = b.int,
        )
    }

    data class Request(
        val code: Int = 0,
        val value: Int = 0,
    )

    fun parseRequest(frame: Frame): Request? {
        if (frame.type != Tpath.MSG_REQUEST || frame.payload.size < 3) return null
        return Request(
            frame.payload[0].toInt() and 0xFF,
            (frame.payload[1].toInt() and 0xFF) or ((frame.payload[2].toInt() and 0xFF) shl 8),
        )
    }

    data class UiEvent(
        val event: Int = 0,
        val x: Int = 0,
        val y: Int = 0,
    )

    fun parseUiEvent(frame: Frame): UiEvent? {
        if (frame.type != Tpath.MSG_UI_EVENT || frame.payload.size < 5) return null
        val b = ByteBuffer.wrap(frame.payload).order(ByteOrder.LITTLE_ENDIAN)
        return UiEvent(b.get().toInt() and 0xFF, b.short.toInt(), b.short.toInt())
    }

    data class ErrorMessage(
        val code: Int = 0,
        val detail: Int = 0,
        val text: String = "",
    )

    fun parseError(frame: Frame): ErrorMessage? {
        if (frame.type != Tpath.MSG_ERROR || frame.payload.size < 4) return null
        val b = ByteBuffer.wrap(frame.payload).order(ByteOrder.LITTLE_ENDIAN)
        val code = b.short.toInt() and 0xFFFF
        val detail = b.get().toInt() and 0xFF
        val length = b.get().toInt() and 0xFF
        val text = if (length > 0 && frame.payload.size >= 4 + length) {
            String(frame.payload, 4, length, Charsets.UTF_8)
        } else {
            ""
        }
        return ErrorMessage(code, detail, text)
    }

    data class Status(
        val state: Int = 0,
        val hasRoute: Int = 0,
        val hasBasemap: Int = 0,
        val routeId: Int = 0,
        val mapId: Int = 0,
        val routeAgeS: Int = 0,
        val freePsramKb: Int = 0,
    )

    /** The STATUS characteristic payload; it is not a framed message. */
    fun decodeStatus(data: ByteArray): Status? {
        if (data.size < 16) return null
        val b = ByteBuffer.wrap(data).order(ByteOrder.LITTLE_ENDIAN)
        return Status(
            state = b.get().toInt() and 0xFF,
            hasRoute = b.get().toInt() and 0xFF,
            hasBasemap = b.get().toInt() and 0xFF,
            routeId = b.int,
            mapId = b.int,
            routeAgeS = b.short.toInt() and 0xFFFF,
            freePsramKb = b.short.toInt() and 0xFFFF,
        )
    }

    // ------------------------------------------------------- polyline

    /**
     * Decode Google's encoded polyline into E7 coordinates.
     *
     * Precision 5, signed deltas, ASCII 63..126. Returns null when the
     * string is malformed or truncated.
     */
    fun decodePolyline(text: String): DoubleArray? {
        val out = ArrayList<Double>()
        var i = 0
        var lat = 0L
        var lon = 0L
        while (i < text.length) {
            val values = LongArray(2)
            for (axis in 0 until 2) {
                var value = 0L
                var shift = 0
                var count = 0
                var complete = false
                while (i < text.length) {
                    val c = text[i].code - 63
                    i++
                    if (c < 0 || c > 63) return null
                    value = value or ((c and 0x1F).toLong() shl shift)
                    shift += 5
                    count++
                    if ((c and 0x20) == 0) {
                        complete = true
                        break
                    }
                    if (count >= 5) return null
                }
                if (!complete) return null
                values[axis] = if ((value and 1L) != 0L) {
                    (value shr 1).inv()
                } else {
                    value shr 1
                }
            }
            lat += values[0]
            lon += values[1]
            out.add(lat / 1e5)
            out.add(lon / 1e5)
        }
        return out.toDoubleArray()
    }
}
