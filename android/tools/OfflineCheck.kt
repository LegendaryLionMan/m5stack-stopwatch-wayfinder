// OfflineCheck.kt — dump the offline route's geometry as JSON.
//
// The phone can run a whole navigation session without the Google APIs. The
// geometry it uses must agree exactly with the desktop reference
// (tools/fake_phone.py), which is the implementation that has already driven
// a real watch over real BLE: the same polyline encoding, the same distances,
// the same bearings and the same padded map bounds.
//
// This program prints that geometry; tools/check_offline_route.py compares
// it with the reference.
//
//   kotlinc OfflineCheck.kt -include-runtime -d offlinecheck.jar
//   java -jar offlinecheck.jar
//
// SPDX-License-Identifier: MIT

import com.wayfinder.companion.data.OfflineRoute
import com.wayfinder.companion.model.LatLon
import java.util.Locale

private fun number(value: Double): String = String.format(Locale.ROOT, "%.10f", value)

private fun quoted(text: String): String = "\"" + text.replace("\\", "\\\\").replace("\"", "\\\"") + "\""

fun main() {
    // The same pair the desktop harness uses by default.
    val origin = LatLon(38.5000, -122.2000)
    val destination = LatLon(38.5200, -122.1800)

    val built = OfflineRoute.build(origin, destination)
    val route = built.route
    val points = built.points
    val padded = OfflineRoute.paddedBounds(route)

    val samples = listOf(0.0, 100.0, 250.0, 500.0, 1000.0, route.distanceM.toDouble())
        .map { along ->
            val position = OfflineRoute.pointAt(points, along)
            Sample(along, position)
        }

    val out = StringBuilder()
    out.append("{\n")
    out.append("  \"points\": [")
    points.forEachIndexed { index, point ->
        if (index > 0) out.append(", ")
        out.append("[").append(number(point.latitude)).append(", ").append(number(point.longitude)).append("]")
    }
    out.append("],\n")
    out.append("  \"polyline\": ").append(quoted(route.polyline)).append(",\n")
    out.append("  \"pointCount\": ").append(route.pointCount).append(",\n")
    out.append("  \"distanceM\": ").append(route.distanceM).append(",\n")
    out.append("  \"durationS\": ").append(route.durationS).append(",\n")
    out.append("  \"stepCount\": ").append(route.steps.size).append(",\n")
    out.append("  \"geometryOnly\": ").append(route.geometryOnly).append(",\n")
    out.append("  \"south\": ").append(number(route.south)).append(",\n")
    out.append("  \"west\": ").append(number(route.west)).append(",\n")
    out.append("  \"north\": ").append(number(route.north)).append(",\n")
    out.append("  \"east\": ").append(number(route.east)).append(",\n")
    out.append("  \"padded\": [")
    padded.forEachIndexed { index, value ->
        if (index > 0) out.append(", ")
        out.append(number(value))
    }
    out.append("],\n")
    out.append("  \"lengthM\": ").append(number(OfflineRoute.lengthM(points))).append(",\n")
    out.append("  \"samples\": [")
    samples.forEachIndexed { index, sample ->
        if (index > 0) out.append(", ")
        out.append("{\"alongM\": ").append(number(sample.alongM))
            .append(", \"lat\": ").append(number(sample.position.latitude))
            .append(", \"lon\": ").append(number(sample.position.longitude))
            .append(", \"bearing\": ").append(number(sample.position.bearingDeg.toDouble()))
            .append("}")
    }
    out.append("]\n")
    out.append("}\n")
    print(out)
}

/** One sample along the route. */
private class Sample(val alongM: Double, val position: OfflineRoute.Position)
