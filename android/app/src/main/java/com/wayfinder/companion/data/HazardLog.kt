package com.wayfinder.companion.data

/**
 * The tracker's logging seam.
 *
 * The tracker itself stays free of Android imports, so it cannot call
 * `android.util.Log` directly; the app passes an implementation that does.
 */
interface HazardLog {
    fun info(message: String)
    fun warn(message: String)
}

/** For callers that do not want the logcat lines, and for the checks. */
object NoopHazardLog : HazardLog {
    override fun info(message: String) = Unit
    override fun warn(message: String) = Unit
}
