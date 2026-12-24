package com.wayfinder.companion.data

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import com.wayfinder.companion.model.Basemap
import com.wayfinder.companion.model.LatLon
import com.wayfinder.companion.model.Route

/**
 * The phone-side twin of the desktop harness's synthetic provider
 * (`tools/fake_phone.py`): a route that looks like a city drive and a map
 * drawn around it.
 *
 * The phone can therefore run a whole navigation session without the Google
 * APIs, without a network and without an API key. The geometry lives in
 * [OfflineRoute], which is checked against the desktop reference on a plain
 * JVM; this file only draws the pixels.
 *
 * Nothing here is a secret and nothing here leaves the phone: the API key
 * rule is untouched, because no key is used at all.
 */
class OfflineProvider(origin: LatLon, destination: LatLon) {

    companion object {
        /**
         * The basemap is rendered at twice the panel resolution so the watch
         * can pan inside it in the follow view without running out of image.
         */
        const val PANEL_SIZE = 468
        const val SCALE = 2
        const val JPEG_QUALITY = 82
    }

    /** The route, built once. */
    private val built = OfflineRoute.build(origin, destination)

    val route: Route = built.route

    /** The points the route was built from. */
    val points: List<LatLon> = built.points

    /** The total length of the route, in metres. */
    val lengthM: Double = OfflineRoute.lengthM(points)

    /**
     * Draw the basemap for this route.
     *
     * The image covers the padded bounds; the route is deliberately not baked
     * in, because the route is flagged `GEOMETRY_ONLY`.
     */
    fun basemap(): Basemap? {
        val size = PANEL_SIZE * SCALE
        val padded = OfflineRoute.paddedBounds(route)
        val south = padded[0]
        val west = padded[1]
        val north = padded[2]
        val east = padded[3]

        val bitmap = Bitmap.createBitmap(size, size, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        // Light-mode motorcycle mini-navigator basemap palette.
        canvas.drawColor(Color.rgb(237, 240, 246))

        // Subtle pale-green park blocks and a soft blue water band.
        val parkPaint = Paint().apply {
            color = Color.rgb(218, 236, 214)
            style = Paint.Style.FILL
            isAntiAlias = true
        }
        val park1 = android.graphics.Path().apply {
            moveTo(36f * SCALE, 44f * SCALE)
            lineTo(156f * SCALE, 28f * SCALE)
            lineTo(172f * SCALE, 118f * SCALE)
            lineTo(48f * SCALE, 134f * SCALE)
            close()
        }
        val park2 = android.graphics.Path().apply {
            moveTo(296f * SCALE, 252f * SCALE)
            lineTo(424f * SCALE, 238f * SCALE)
            lineTo(442f * SCALE, 344f * SCALE)
            lineTo(308f * SCALE, 356f * SCALE)
            close()
        }
        canvas.drawPath(park1, parkPaint)
        canvas.drawPath(park2, parkPaint)

        val waterPaint = Paint().apply {
            color = Color.rgb(204, 226, 248)
            style = Paint.Style.FILL
            isAntiAlias = true
        }
        val water = android.graphics.Path().apply {
            moveTo(0f, 392f * SCALE)
            lineTo(140f * SCALE, 376f * SCALE)
            lineTo(288f * SCALE, 412f * SCALE)
            lineTo(size.toFloat(), 384f * SCALE)
            lineTo(size.toFloat(), size.toFloat())
            lineTo(0f, size.toFloat())
            close()
        }
        canvas.drawPath(water, waterPaint)

        // Secondary street grid (soft blue-gray casing + near-white fill).
        val minorCasing = Paint().apply {
            color = Color.rgb(212, 221, 235)
            style = Paint.Style.STROKE
            strokeWidth = 6f * SCALE
            isAntiAlias = true
        }
        val minorFill = Paint().apply {
            color = Color.rgb(248, 250, 252)
            style = Paint.Style.STROKE
            strokeWidth = 4f * SCALE
            isAntiAlias = true
        }
        for (i in -1 until 16) {
            val x = i * 32f * SCALE
            canvas.drawLine(x, 0f, x - 44f * SCALE, size.toFloat(), minorCasing)
        }
        for (j in -1 until 16) {
            val y = j * 32f * SCALE
            canvas.drawLine(0f, y, size.toFloat(), y + 32f * SCALE, minorCasing)
        }
        for (i in -1 until 16) {
            val x = i * 32f * SCALE
            canvas.drawLine(x, 0f, x - 44f * SCALE, size.toFloat(), minorFill)
        }
        for (j in -1 until 16) {
            val y = j * 32f * SCALE
            canvas.drawLine(0f, y, size.toFloat(), y + 32f * SCALE, minorFill)
        }

        // Primary street grid (soft gray-blue casing + pure white fill).
        val streetCasing = Paint().apply {
            color = Color.rgb(198, 209, 226)
            style = Paint.Style.STROKE
            strokeWidth = 11f * SCALE
            isAntiAlias = true
        }
        val streetFill = Paint().apply {
            color = Color.WHITE
            style = Paint.Style.STROKE
            strokeWidth = 7f * SCALE
            isAntiAlias = true
        }
        for (i in -2 until 12) {
            val x = i * 64f * SCALE
            canvas.drawLine(x, 0f, x - 60f * SCALE, size.toFloat(), streetCasing)
        }
        for (j in -2 until 12) {
            val y = j * 64f * SCALE
            canvas.drawLine(0f, y, size.toFloat(), y + 40f * SCALE, streetCasing)
        }
        for (i in -2 until 12) {
            val x = i * 64f * SCALE
            canvas.drawLine(x, 0f, x - 60f * SCALE, size.toFloat(), streetFill)
        }
        for (j in -2 until 12) {
            val y = j * 64f * SCALE
            canvas.drawLine(0f, y, size.toFloat(), y + 40f * SCALE, streetFill)
        }

        fun toPx(lat: Double, lon: Double): Pair<Float, Float> {
            val x = ((lon - west) / (east - west) * (size - 1)).toFloat()
            val y = ((north - lat) / (north - south) * (size - 1)).toFloat()
            return x to y
        }

        // The origin and the destination, for orientation.
        val fillMarker = Paint().apply {
            style = Paint.Style.FILL
            isAntiAlias = true
        }
        val ringMarker = Paint().apply {
            style = Paint.Style.STROKE
            strokeWidth = 3f * SCALE
            isAntiAlias = true
        }
        val (sx, sy) = toPx(points.first().latitude, points.first().longitude)
        fillMarker.color = Color.WHITE
        ringMarker.color = Color.rgb(22, 163, 74)
        canvas.drawCircle(sx, sy, 8f * SCALE, fillMarker)
        canvas.drawCircle(sx, sy, 8f * SCALE, ringMarker)
        val (ex, ey) = toPx(points.last().latitude, points.last().longitude)
        fillMarker.color = Color.rgb(220, 38, 38)
        ringMarker.color = Color.WHITE
        canvas.drawCircle(ex, ey, 8f * SCALE, fillMarker)
        canvas.drawCircle(ex, ey, 8f * SCALE, ringMarker)

        val out = java.io.ByteArrayOutputStream()
        if (!bitmap.compress(Bitmap.CompressFormat.JPEG, JPEG_QUALITY, out)) {
            bitmap.recycle()
            return null
        }
        bitmap.recycle()

        return Basemap(
            mapId = route.routeId,
            jpeg = out.toByteArray(),
            width = size,
            height = size,
            south = south,
            west = west,
            north = north,
            east = east,
        )
    }

    /**
     * The position and the bearing at a distance along the route.
     */
    fun pointAt(alongM: Double): OfflineRoute.Position = OfflineRoute.pointAt(points, alongM)
}
