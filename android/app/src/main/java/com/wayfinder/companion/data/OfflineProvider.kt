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
        canvas.drawColor(Color.rgb(16, 18, 24))

        // A grid of "streets".
        val street = Paint().apply {
            color = Color.rgb(46, 50, 60)
            style = Paint.Style.STROKE
            strokeWidth = 7f * SCALE
            isAntiAlias = true
        }
        for (i in -2 until 12) {
            val x = i * 46f * SCALE
            canvas.drawLine(x, 0f, x - 60f * SCALE, size.toFloat(), street)
        }
        for (j in -2 until 12) {
            val y = j * 46f * SCALE
            canvas.drawLine(0f, y, size.toFloat(), y + 40f * SCALE, street)
        }

        fun toPx(lat: Double, lon: Double): Pair<Float, Float> {
            val x = ((lon - west) / (east - west) * (size - 60 * SCALE) + 30 * SCALE).toFloat()
            val y = ((north - lat) / (north - south) * (size - 60 * SCALE) + 30 * SCALE).toFloat()
            return x to y
        }

        // The origin and the destination, for orientation.
        val marker = Paint().apply {
            style = Paint.Style.STROKE
            strokeWidth = 4f * SCALE
            isAntiAlias = true
        }
        val (sx, sy) = toPx(points.first().latitude, points.first().longitude)
        marker.color = Color.rgb(120, 200, 140)
        canvas.drawCircle(sx, sy, 8f * SCALE, marker)
        val (ex, ey) = toPx(points.last().latitude, points.last().longitude)
        marker.color = Color.rgb(240, 200, 120)
        canvas.drawRect(ex - 7f * SCALE, ey - 7f * SCALE, ex + 7f * SCALE, ey + 7f * SCALE, marker)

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
