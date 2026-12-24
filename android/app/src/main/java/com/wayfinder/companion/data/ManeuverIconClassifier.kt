package com.wayfinder.companion.data

import com.wayfinder.tpath.Tpath

/**
 * Classifies a square monochrome turn-arrow mask (extracted from a navigation
 * notification's `largeIcon`) into a coarse TPATH maneuver code.
 *
 * Pure Kotlin: no Android imports so it runs on a plain JVM in
 * `android/tools/BridgeCheck.kt`.
 */
object ManeuverIconClassifier {

    private const val MIN_FOREGROUND_PIXELS = 8
    private const val HORIZONTAL_SHIFT_FRACTION = 0.14

    fun classify(mask: BooleanArray, size: Int): Int {
        if (size <= 0 || mask.size < size * size) {
            return Tpath.MAN_UNKNOWN
        }
        val halfY = size / 2
        var topCount = 0
        var topSumX = 0.0
        var bottomCount = 0
        var bottomSumX = 0.0

        for (y in 0 until size) {
            val rowOffset = y * size
            for (x in 0 until size) {
                if (!mask[rowOffset + x]) continue
                if (y < halfY) {
                    topCount++
                    topSumX += x.toDouble()
                } else {
                    bottomCount++
                    bottomSumX += x.toDouble()
                }
            }
        }

        if (topCount + bottomCount < MIN_FOREGROUND_PIXELS || topCount == 0 || bottomCount == 0) {
            return Tpath.MAN_UNKNOWN
        }

        val topCentroidX = topSumX / topCount
        val bottomCentroidX = bottomSumX / bottomCount
        val delta = topCentroidX - bottomCentroidX
        val threshold = HORIZONTAL_SHIFT_FRACTION * size

        return when {
            delta < -threshold -> Tpath.MAN_TURN_LEFT
            delta > threshold -> Tpath.MAN_TURN_RIGHT
            else -> Tpath.MAN_STRAIGHT
        }
    }
}
