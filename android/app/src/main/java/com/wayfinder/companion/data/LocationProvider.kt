package com.wayfinder.companion.data

import android.annotation.SuppressLint
import android.content.Context
import android.hardware.Sensor
import android.hardware.SensorEvent
import android.hardware.SensorEventListener
import android.hardware.SensorManager
import android.location.Location
import android.location.LocationListener
import android.location.LocationManager
import android.os.Looper
import android.util.Log
import com.wayfinder.companion.model.Fix
import com.wayfinder.companion.model.LatLon
import kotlin.math.abs

/**
 * The phone's location + compass heading source.
 *
 * The watch has no GNSS receiver or magnetometer, so every position and
 * magnetic compass azimuth comes from here. Uses framework LocationManager
 * plus SensorManager (TYPE_ROTATION_VECTOR, falling back to accel+mag).
 */
class LocationProvider(
    private val context: Context,
    private val onFix: (Fix) -> Unit,
    private val onHeadingChanged: ((Float) -> Unit)? = null,
) : LocationListener, SensorEventListener {

    companion object {
        private const val TAG = "LocationProvider"
        private const val UPDATE_INTERVAL_MS = 1000L
        private const val MIN_DISTANCE_M = 0f
        private const val HEADING_THROTTLE_MS = 250L
        private const val HEADING_MIN_DELTA_DEG = 3.0f
    }

    private val manager =
        context.getSystemService(Context.LOCATION_SERVICE) as LocationManager
    private val sensors =
        context.getSystemService(Context.SENSOR_SERVICE) as? SensorManager

    private val rotMatrix = FloatArray(9)
    private val remappedMatrix = FloatArray(9)
    private val orient = FloatArray(3)
    private val accel = FloatArray(3)
    private val mag = FloatArray(3)
    private var haveAccel = false
    private var haveMag = false

    @Volatile
    var lastFix: Fix? = null
        private set

    @Volatile
    var lastHeadingDeg: Float? = null
        private set

    private var lastReportedHeadingDeg: Float = -999f
    private var lastHeadingReportMs: Long = 0L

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
        startCompassSensors()
    }

    private fun startCompassSensors() {
        val sm = sensors ?: return
        val rot = sm.getDefaultSensor(Sensor.TYPE_ROTATION_VECTOR)
        if (rot != null) {
            sm.registerListener(this, rot, SensorManager.SENSOR_DELAY_UI)
            Log.i(TAG, "listening to TYPE_ROTATION_VECTOR compass")
            return
        }
        val a = sm.getDefaultSensor(Sensor.TYPE_ACCELEROMETER)
        val m = sm.getDefaultSensor(Sensor.TYPE_MAGNETIC_FIELD)
        if (a != null && m != null) {
            sm.registerListener(this, a, SensorManager.SENSOR_DELAY_UI)
            sm.registerListener(this, m, SensorManager.SENSOR_DELAY_UI)
            Log.i(TAG, "listening to accel+mag compass fallback")
        }
    }

    fun stop() {
        try {
            manager.removeUpdates(this)
        } catch (error: Exception) {
            Log.w(TAG, "could not stop the location updates: ${error.message}")
        }
        try {
            sensors?.unregisterListener(this)
        } catch (_: Exception) {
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
        val gpsSpeed = location.speed.takeIf { location.hasSpeed() } ?: 0f
        val compass = lastHeadingDeg
        val bearing = when {
            location.hasBearing() && gpsSpeed >= 2.0f -> location.bearing
            compass != null -> compass
            location.hasBearing() -> location.bearing
            else -> 0f
        }
        val fix = Fix(
            latitude = location.latitude,
            longitude = location.longitude,
            speedCms = (gpsSpeed * 100f).toInt(),
            bearingDeg = bearing,
            accuracyCm = if (location.hasAccuracy()) (location.accuracy * 100f).toInt() else 0,
            unixTime = location.time / 1000L,
            satellites = 0,
        )
        lastFix = fix
        onFix(fix)
    }

    private fun azimuthFromRotationMatrix(mat: FloatArray): Float {
        // When the phone is mounted upright (|cos tilt| < 0.55), remap X/Z so
        // steering left/right never hits gimbal lock near +-90 deg pitch.
        val active = if (abs(mat[8]) < 0.55f &&
            SensorManager.remapCoordinateSystem(
                mat,
                SensorManager.AXIS_X,
                SensorManager.AXIS_Z,
                remappedMatrix,
            )
        ) {
            remappedMatrix
        } else {
            mat
        }
        SensorManager.getOrientation(active, orient)
        return ((Math.toDegrees(orient[0].toDouble()) + 360.0) % 360.0).toFloat()
    }

    override fun onSensorChanged(event: SensorEvent?) {
        event ?: return
        var azDeg: Float? = null
        when (event.sensor.type) {
            Sensor.TYPE_ROTATION_VECTOR -> {
                SensorManager.getRotationMatrixFromVector(rotMatrix, event.values)
                azDeg = azimuthFromRotationMatrix(rotMatrix)
            }
            Sensor.TYPE_ACCELEROMETER -> {
                System.arraycopy(event.values, 0, accel, 0, 3)
                haveAccel = true
                if (haveMag && SensorManager.getRotationMatrix(rotMatrix, null, accel, mag)) {
                    azDeg = azimuthFromRotationMatrix(rotMatrix)
                }
            }
            Sensor.TYPE_MAGNETIC_FIELD -> {
                System.arraycopy(event.values, 0, mag, 0, 3)
                haveMag = true
                if (haveAccel && SensorManager.getRotationMatrix(rotMatrix, null, accel, mag)) {
                    azDeg = azimuthFromRotationMatrix(rotMatrix)
                }
            }
        }
        val next = azDeg ?: return
        val prev = lastHeadingDeg
        val smoothed = if (prev == null) {
            next
        } else {
            var delta = next - prev
            while (delta > 180f) delta -= 360f
            while (delta < -180f) delta += 360f
            ((prev + delta * 0.25f) + 360f) % 360f
        }
        lastHeadingDeg = smoothed

        val cb = onHeadingChanged ?: return
        val now = System.currentTimeMillis()
        var diff = abs(smoothed - lastReportedHeadingDeg)
        if (diff > 180f) diff = 360f - diff
        if (lastReportedHeadingDeg < 0f || (now - lastHeadingReportMs >= HEADING_THROTTLE_MS && diff >= HEADING_MIN_DELTA_DEG)) {
            lastReportedHeadingDeg = smoothed
            lastHeadingReportMs = now
            cb(smoothed)
        }
    }

    override fun onAccuracyChanged(sensor: Sensor?, accuracy: Int) = Unit

    @Deprecated("Required by the LocationListener interface on older platforms")
    override fun onStatusChanged(provider: String?, status: Int, extras: android.os.Bundle?) = Unit

    override fun onProviderEnabled(provider: String) {
        Log.i(TAG, "$provider enabled")
    }

    override fun onProviderDisabled(provider: String) {
        Log.i(TAG, "$provider disabled")
    }
}
