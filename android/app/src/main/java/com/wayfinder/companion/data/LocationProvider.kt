package com.wayfinder.companion.data

import android.annotation.SuppressLint
import android.content.Context
import android.location.Location
import android.location.LocationListener
import android.location.LocationManager
import android.os.Build
import android.os.Looper
import android.util.Log
import com.wayfinder.companion.model.Fix
import com.wayfinder.companion.model.LatLon

/**
 * The phone's location source.
 *
 * The watch has no GNSS receiver, so every position it shows comes from
 * here. The framework LocationManager is used on purpose: it needs no extra
 * dependency and GPS plus the network provider is enough for a companion
 * app that only has to feed a turn-by-turn route.
 */
class LocationProvider(
    private val context: Context,
    private val onFix: (Fix) -> Unit,
) : LocationListener {

    companion object {
        private const val TAG = "LocationProvider"
        private const val UPDATE_INTERVAL_MS = 1000L
        private const val MIN_DISTANCE_M = 0f
    }

    private val manager =
        context.getSystemService(Context.LOCATION_SERVICE) as LocationManager

    @Volatile
    var lastFix: Fix? = null
        private set

    @SuppressLint("MissingPermission")
    fun start() {
        val providers = listOf(LocationManager.GPS_PROVIDER, LocationManager.NETWORK_PROVIDER)
        var started = false
        for (provider in providers) {
            try {
                if (!manager.isProviderEnabled(provider)) {
                    continue
                }
                manager.requestLocationUpdates(
                    provider,
                    UPDATE_INTERVAL_MS,
                    MIN_DISTANCE_M,
                    this,
                    Looper.getMainLooper(),
                )
                started = true
                Log.i(TAG, "listening to $provider")
            } catch (error: Exception) {
                Log.w(TAG, "could not use $provider: ${error.message}")
            }
        }
        if (!started) {
            Log.w(TAG, "no location provider is available")
        }
    }

    fun stop() {
        try {
            manager.removeUpdates(this)
        } catch (error: Exception) {
            Log.w(TAG, "could not stop the location updates: ${error.message}")
        }
    }

    /** The last known position, or null. */
    fun lastKnown(): LatLon? {
        val fix = lastFix ?: return null
        return LatLon(fix.latitude, fix.longitude)
    }

    /**
     * Return the live fix if available, otherwise the freshest cached
     * platform GPS/network location.
     */
    @SuppressLint("MissingPermission")
    fun bestKnownLocation(): LatLon? {
        lastFix?.let { return LatLon(it.latitude, it.longitude) }
        var best: Location? = null
        for (provider in listOf(LocationManager.GPS_PROVIDER, LocationManager.NETWORK_PROVIDER)) {
            val candidate = try {
                manager.getLastKnownLocation(provider)
            } catch (_: SecurityException) {
                null
            } catch (_: Exception) {
                null
            } ?: continue
            if (best == null || candidate.time > best.time) {
                best = candidate
            }
        }
        return best?.let { LatLon(it.latitude, it.longitude) }
    }

    override fun onLocationChanged(location: Location) {
        val fix = Fix(
            latitude = location.latitude,
            longitude = location.longitude,
            speedCms = location.speed.takeIf { location.hasSpeed() }?.times(100f)?.toInt() ?: 0,
            bearingDeg = if (location.hasBearing()) location.bearing else 0f,
            accuracyCm = if (location.hasAccuracy()) (location.accuracy * 100f).toInt() else 0,
            unixTime = location.time / 1000L,
            satellites = 0,
        )
        lastFix = fix
        onFix(fix)
    }

    @Deprecated("Required by the LocationListener interface on older platforms")
    override fun onStatusChanged(provider: String?, status: Int, extras: android.os.Bundle?) = Unit

    override fun onProviderEnabled(provider: String) {
        Log.i(TAG, "$provider enabled")
    }

    override fun onProviderDisabled(provider: String) {
        Log.i(TAG, "$provider disabled")
    }
}
