package com.wayfinder.companion.data

import android.util.Log

/** The tracker's log, on logcat. The app passes this; the tracker never imports Android. */
class AndroidHazardLog(private val tag: String) : HazardLog {
    override fun info(message: String) {
        Log.i(tag, message)
    }

    override fun warn(message: String) {
        Log.w(tag, message)
    }
}
