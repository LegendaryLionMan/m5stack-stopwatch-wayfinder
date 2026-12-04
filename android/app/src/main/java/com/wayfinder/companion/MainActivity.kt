package com.wayfinder.companion

import android.Manifest
import android.app.Activity
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Color
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.text.InputType
import android.view.Gravity
import android.view.ViewGroup
import android.widget.Button
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast

/**
 * The companion app's single screen.
 *
 * It collects the route's endpoints and the Google API key, starts the
 * navigation service and shows what the watch reports.
 *
 * The API key is stored in the app's private preferences. It is never sent
 * anywhere except Google's own endpoints, and never to the watch.
 */
class MainActivity : Activity(), NavService.Listener {

    private companion object {
        const val PREFS = "trip_path"
        const val KEY_API = "google_api_key"
        const val REQUEST_PERMISSIONS = 1
    }

    private lateinit var logView: TextView
    private lateinit var apiKeyField: EditText
    private lateinit var originField: EditText
    private lateinit var destinationField: EditText
    private val handler = Handler(Looper.getMainLooper())

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(buildUi())

        val prefs = getSharedPreferences(PREFS, MODE_PRIVATE)
        apiKeyField.setText(prefs.getString(KEY_API, "") ?: "")

        requestPermissions(
            arrayOf(
                Manifest.permission.ACCESS_FINE_LOCATION,
                Manifest.permission.ACCESS_COARSE_LOCATION,
                Manifest.permission.BLUETOOTH_SCAN,
                Manifest.permission.BLUETOOTH_CONNECT,
            ),
            REQUEST_PERMISSIONS,
        )
    }

    override fun onStart() {
        super.onStart()
        val service = getSystemService(NavService::class.java)
        service?.setListener(this)
    }

    override fun onStop() {
        getSystemService(NavService::class.java)?.setListener(null)
        super.onStop()
    }

    // ----------------------------------------------------------------- ui

    private fun buildUi(): android.view.View {
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(32, 32, 32, 32)
            setBackgroundColor(Color.WHITE)
        }

        root.addView(TextView(this).apply {
            text = "Wayfinder"
            textSize = 22f
            setTextColor(Color.BLACK)
        })

        apiKeyField = EditText(this).apply {
            hint = "Google Maps API key"
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD
            setTextColor(Color.BLACK)
        }
        root.addView(apiKeyField)

        originField = EditText(this).apply {
            hint = "Origin latitude, longitude (e.g. 38.5000, -122.2000)"
            setTextColor(Color.BLACK)
        }
        root.addView(originField)

        destinationField = EditText(this).apply {
            hint = "Destination latitude, longitude"
            setTextColor(Color.BLACK)
        }
        root.addView(destinationField)

        root.addView(Button(this).apply {
            text = "Start navigation"
            setOnClickListener { startNavigation() }
        })
        root.addView(Button(this).apply {
            text = "Stop"
            setOnClickListener {
                startService(Intent(this@MainActivity, NavService::class.java).apply {
                    action = NavService.ACTION_STOP
                })
            }
        })

        logView = TextView(this).apply {
            text = "Ready."
            textSize = 12f
            setTextColor(Color.DKGRAY)
            setPadding(0, 24, 0, 0)
        }
        val scroll = ScrollView(this).apply {
            addView(logView)
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                0,
            ).apply { weight = 1f }
        }
        root.addView(scroll)
        return root
    }

    // ------------------------------------------------------------- actions

    private fun startNavigation() {
        val origin = parsePair(originField.text.toString())
        val destination = parsePair(destinationField.text.toString())
        if (origin == null || destination == null) {
            Toast.makeText(this, "Both points need a latitude and a longitude", Toast.LENGTH_LONG).show()
            return
        }
        val apiKey = apiKeyField.text.toString().trim()
        getSharedPreferences(PREFS, MODE_PRIVATE).edit().putString(KEY_API, apiKey).apply()

        val intent = Intent(this, NavService::class.java).apply {
            action = NavService.ACTION_START
            putExtra(NavService.EXTRA_API_KEY, apiKey)
            putExtra(NavService.EXTRA_ORIGIN_LAT, origin.first)
            putExtra(NavService.EXTRA_ORIGIN_LON, origin.second)
            putExtra(NavService.EXTRA_DEST_LAT, destination.first)
            putExtra(NavService.EXTRA_DEST_LON, destination.second)
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            startForegroundService(intent)
        } else {
            startService(intent)
        }
        append("Navigation started.")
    }

    private fun parsePair(text: String): Pair<Double, Double>? {
        val parts = text.split(',').map { it.trim() }
        if (parts.size != 2) {
            return null
        }
        val lat = parts[0].toDoubleOrNull() ?: return null
        val lon = parts[1].toDoubleOrNull() ?: return null
        if (lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0) {
            return null
        }
        return Pair(lat, lon)
    }

    private fun append(message: String) {
        handler.post {
            logView.text = "${logView.text}\n$message"
        }
    }

    override fun onServiceEvent(message: String) {
        append(message)
    }

    override fun onRequestPermissionsResult(
        requestCode: Int,
        permissions: Array<out String>,
        grantResults: IntArray,
    ) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == REQUEST_PERMISSIONS) {
            val granted = grantResults.any { it == PackageManager.PERMISSION_GRANTED }
            append(
                if (granted) {
                    "The location and Bluetooth permissions are in place."
                } else {
                    "The location and Bluetooth permissions are needed to navigate."
                },
            )
        }
    }
}
