package com.wayfinder.companion

import android.Manifest
import android.app.Notification
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.os.Build
import android.service.notification.NotificationListenerService
import android.service.notification.StatusBarNotification
import android.util.Log
import com.wayfinder.companion.data.ManeuverIconClassifier
import com.wayfinder.companion.data.NavNotificationParser
import com.wayfinder.companion.data.RawNavNotification
import com.wayfinder.tpath.Tpath

/**
 * Mirrors active turn-by-turn notifications from Google Maps, Waze, OsmAnd,
 * Organic Maps, HERE WeGo, and Sygic straight to [NavService] with zero typing.
 */
class NavNotificationListener : NotificationListenerService() {

    companion object {
        private const val TAG = "NavNotifListener"
        private const val PREFS = "trip_path"
        private const val KEY_MIRROR_ENABLED = "mirror_enabled"
        private const val ICON_SAMPLE_SIZE = 24
    }

    private var activeKey: String? = null
    private var activePackage: String? = null

    override fun onListenerConnected() {
        super.onListenerConnected()
        Log.i(TAG, "notification listener connected")
        val current = try {
            activeNotifications
        } catch (_: Exception) {
            null
        } ?: return
        for (sbn in current) {
            handleNotification(sbn)
        }
    }

    override fun onNotificationPosted(sbn: StatusBarNotification?) {
        if (sbn == null) return
        handleNotification(sbn)
    }

    override fun onNotificationRemoved(sbn: StatusBarNotification?) {
        if (sbn == null) return
        if (sbn.key == activeKey || (activeKey == null && sbn.packageName == activePackage)) {
            activeKey = null
            activePackage = null
            if (NavService.isRunning) {
                val intent = Intent(this, NavService::class.java).apply {
                    action = NavService.ACTION_MIRROR_CLEAR
                }
                try {
                    startService(intent)
                } catch (error: Exception) {
                    Log.w(TAG, "could not send mirror clear: ${error.message}")
                }
            }
        }
    }

    private fun handleNotification(sbn: StatusBarNotification) {
        val pkg = sbn.packageName ?: return
        if (pkg !in NavNotificationParser.SUPPORTED_PACKAGES) return

        val prefs = getSharedPreferences(PREFS, MODE_PRIVATE)
        if (!prefs.getBoolean(KEY_MIRROR_ENABLED, true)) return

        if (!hasLocationPermission()) {
            Log.w(TAG, "ignoring $pkg notification: location permission not granted")
            return
        }

        val notification = sbn.notification ?: return
        val isOngoing = (notification.flags and Notification.FLAG_ONGOING_EVENT) != 0
        val extras = notification.extras ?: return

        val linesText = extras.getCharSequenceArray(Notification.EXTRA_TEXT_LINES)
            ?.joinToString(" ") { it?.toString().orEmpty() }
            ?.trim()
            ?.takeIf { it.isNotEmpty() }
        val baseBig = extras.getCharSequence(Notification.EXTRA_BIG_TEXT)?.toString()
        val combinedBig = listOfNotNull(baseBig?.takeIf { it.isNotBlank() }, linesText)
            .joinToString(" ")
            .takeIf { it.isNotEmpty() }

        val raw = RawNavNotification(
            packageName = pkg,
            isOngoing = isOngoing,
            title = extras.getCharSequence(Notification.EXTRA_TITLE)?.toString(),
            text = extras.getCharSequence(Notification.EXTRA_TEXT)?.toString(),
            subText = extras.getCharSequence(Notification.EXTRA_SUB_TEXT)?.toString(),
            bigText = combinedBig,
        )

        val primaryText = listOf(raw.title, raw.text, raw.bigText)
            .filterNotNull()
            .joinToString(" ")
        val iconFallback = if (NavNotificationParser.classifyManeuver(primaryText) == Tpath.MAN_UNKNOWN) {
            extractIconManeuver(sbn)
        } else {
            Tpath.MAN_UNKNOWN
        }
        val parsed = NavNotificationParser.parse(raw, iconFallbackManeuver = iconFallback) ?: return

        activeKey = sbn.key
        activePackage = pkg

        val intent = Intent(this, NavService::class.java).apply {
            action = NavService.ACTION_MIRROR_UPDATE
            putExtra(NavService.EXTRA_MIRROR_PKG, parsed.sourcePackage)
            putExtra(NavService.EXTRA_MIRROR_MANEUVER, parsed.maneuver)
            putExtra(NavService.EXTRA_MIRROR_DIST_M, parsed.distanceM)
            putExtra(NavService.EXTRA_MIRROR_STREET, parsed.street)
            if (parsed.remainingM != null) {
                putExtra(NavService.EXTRA_MIRROR_REM_M, parsed.remainingM)
            }
            if (parsed.etaSeconds != null) {
                putExtra(NavService.EXTRA_MIRROR_ETA_S, parsed.etaSeconds)
            }
            if (parsed.thenManeuver != null) {
                putExtra(NavService.EXTRA_MIRROR_THEN_MANEUVER, parsed.thenManeuver)
            }
        }
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O && !NavService.isRunning) {
                startForegroundService(intent)
            } else {
                startService(intent)
            }
        } catch (error: Exception) {
            Log.w(TAG, "could not dispatch mirror update: ${error.message}")
        }
    }

    private fun extractIconManeuver(sbn: StatusBarNotification): Int {
        return try {
            val icon = sbn.notification?.getLargeIcon() ?: return Tpath.MAN_UNKNOWN
            val drawable = icon.loadDrawable(this) ?: return Tpath.MAN_UNKNOWN
            val bmp = Bitmap.createBitmap(
                ICON_SAMPLE_SIZE,
                ICON_SAMPLE_SIZE,
                Bitmap.Config.ARGB_8888,
            )
            val canvas = Canvas(bmp)
            drawable.setBounds(0, 0, ICON_SAMPLE_SIZE, ICON_SAMPLE_SIZE)
            drawable.draw(canvas)

            val mask = BooleanArray(ICON_SAMPLE_SIZE * ICON_SAMPLE_SIZE)
            for (y in 0 until ICON_SAMPLE_SIZE) {
                for (x in 0 until ICON_SAMPLE_SIZE) {
                    val px = bmp.getPixel(x, y)
                    val a = Color.alpha(px)
                    val lum = (Color.red(px) * 3 + Color.green(px) * 6 + Color.blue(px)) / 10
                    mask[y * ICON_SAMPLE_SIZE + x] = a > 128 && lum > 150
                }
            }
            bmp.recycle()
            ManeuverIconClassifier.classify(mask, ICON_SAMPLE_SIZE)
        } catch (_: Exception) {
            Tpath.MAN_UNKNOWN
        }
    }

    private fun hasLocationPermission(): Boolean {
        val fine = checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED
        val coarse = checkSelfPermission(Manifest.permission.ACCESS_COARSE_LOCATION) == PackageManager.PERMISSION_GRANTED
        return fine || coarse
    }
}
