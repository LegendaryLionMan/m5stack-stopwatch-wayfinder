package com.wayfinder.companion

import android.Manifest
import android.app.Activity
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.provider.Settings
import android.text.Editable
import android.text.InputType
import android.text.TextWatcher
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast

/**
 * Wayfinder Bridge dashboard.
 *
 * Replaces manual coordinate entry with:
 *   1. Auto-Mirror from Google Maps / Waze notifications (zero typing)
 *   2. 1-Tap Share-to-Wayfinder for full blue routes (OSRM + OSM or Google)
 *   3. A collapsed Advanced / Test section for optional API key & offline demo
 */
class MainActivity : Activity(), NavService.Listener {

    private companion object {
        const val PREFS = "trip_path"
        const val KEY_API = "google_api_key"
        const val REQUEST_PERMISSIONS = 1
    }

    private val handler = Handler(Looper.getMainLooper())
    private var pendingShareIntent: Intent? = null

    private lateinit var linkBadge: TextView
    private lateinit var summaryText: TextView
    private lateinit var notifStatusText: TextView
    private lateinit var connectBtn: Button
    private lateinit var routeDetailText: TextView
    private lateinit var advancedBody: LinearLayout
    private lateinit var advancedToggleBtn: Button
    private lateinit var apiKeyField: EditText
    private lateinit var logView: TextView

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(buildUi())

        val prefs = getSharedPreferences(PREFS, MODE_PRIVATE)
        apiKeyField.setText(prefs.getString(KEY_API, "") ?: "")
        apiKeyField.addTextChangedListener(object : TextWatcher {
            override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) = Unit
            override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) = Unit
            override fun afterTextChanged(s: Editable?) {
                getSharedPreferences(PREFS, MODE_PRIVATE)
                    .edit()
                    .putString(KEY_API, s?.toString()?.trim().orEmpty())
                    .apply()
            }
        })

        requestRuntimePermissions()
        handleIncomingIntent(intent)
    }

    override fun onNewIntent(intent: Intent?) {
        super.onNewIntent(intent)
        setIntent(intent)
        if (intent != null) {
            handleIncomingIntent(intent)
        }
    }

    override fun onStart() {
        super.onStart()
        NavService.addListener(this)
    }

    override fun onResume() {
        super.onResume()
        refreshNotificationAccessLabel()
        renderSnapshot(NavService.currentStatus())
    }

    override fun onStop() {
        NavService.removeListener(this)
        super.onStop()
    }

    // ------------------------------------------------------------- intents

    private fun handleIncomingIntent(incoming: Intent?) {
        if (incoming == null) return
        val action = incoming.action
        val isSend = action == Intent.ACTION_SEND && incoming.type == "text/plain"
        val isGeo = action == Intent.ACTION_VIEW && incoming.data?.scheme == "geo"
        if (!isSend && !isGeo) return

        if (!hasRequiredPermissions()) {
            pendingShareIntent = Intent(incoming)
            requestRuntimePermissions()
            Toast.makeText(this, "Grant permissions to send destination to watch", Toast.LENGTH_LONG).show()
            return
        }
        dispatchSharedIntent(incoming)
    }

    private fun dispatchSharedIntent(incoming: Intent) {
        val sharedText = incoming.getStringExtra(Intent.EXTRA_TEXT)
        val sharedSubject = incoming.getStringExtra(Intent.EXTRA_SUBJECT)
        val geoUri = incoming.dataString
        val apiKey = getSharedPreferences(PREFS, MODE_PRIVATE).getString(KEY_API, "").orEmpty().trim()

        val svc = Intent(this, NavService::class.java).apply {
            action = NavService.ACTION_START_SHARED
            putExtra(NavService.EXTRA_SHARED_TEXT, sharedText)
            putExtra(NavService.EXTRA_SHARED_SUBJECT, sharedSubject)
            putExtra(NavService.EXTRA_SHARED_URI, geoUri)
            putExtra(NavService.EXTRA_API_KEY, apiKey)
        }
        startBridgeService(svc)
        Toast.makeText(this, "Sending route to Wayfinder watch...", Toast.LENGTH_SHORT).show()
    }

    // --------------------------------------------------------- permissions

    private fun requiredPermissions(): Array<String> {
        val perms = mutableListOf(
            Manifest.permission.ACCESS_FINE_LOCATION,
            Manifest.permission.ACCESS_COARSE_LOCATION,
        )
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            perms.add(Manifest.permission.BLUETOOTH_SCAN)
            perms.add(Manifest.permission.BLUETOOTH_CONNECT)
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            perms.add(Manifest.permission.POST_NOTIFICATIONS)
        }
        return perms.toTypedArray()
    }

    private fun hasRequiredPermissions(): Boolean {
        val fine = checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED
        val coarse = checkSelfPermission(Manifest.permission.ACCESS_COARSE_LOCATION) == PackageManager.PERMISSION_GRANTED
        val bleOk = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            checkSelfPermission(Manifest.permission.BLUETOOTH_SCAN) == PackageManager.PERMISSION_GRANTED &&
                checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED
        } else {
            true
        }
        return (fine || coarse) && bleOk
    }

    private fun requestRuntimePermissions() {
        val missing = requiredPermissions().filter {
            checkSelfPermission(it) != PackageManager.PERMISSION_GRANTED
        }
        if (missing.isNotEmpty()) {
            requestPermissions(missing.toTypedArray(), REQUEST_PERMISSIONS)
        }
    }

    override fun onRequestPermissionsResult(
        requestCode: Int,
        permissions: Array<out String>,
        grantResults: IntArray,
    ) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == REQUEST_PERMISSIONS) {
            val pending = pendingShareIntent
            if (pending != null && hasRequiredPermissions()) {
                pendingShareIntent = null
                dispatchSharedIntent(pending)
            }
        }
    }

    private fun isNotificationAccessEnabled(): Boolean {
        val enabled = Settings.Secure.getString(contentResolver, "enabled_notification_listeners") ?: return false
        return enabled.contains(packageName)
    }

    private fun refreshNotificationAccessLabel() {
        val enabled = isNotificationAccessEnabled()
        notifStatusText.text = if (enabled) {
            "Notification Access: Enabled"
        } else {
            "Notification Access: Disabled"
        }
        notifStatusText.setTextColor(if (enabled) Color.rgb(22, 163, 74) else Color.rgb(220, 38, 38))
    }

    // ------------------------------------------------------------- actions

    private fun toggleBridge() {
        if (NavService.isRunning) {
            startService(Intent(this, NavService::class.java).apply { action = NavService.ACTION_STOP })
        } else {
            if (!hasRequiredPermissions()) {
                requestRuntimePermissions()
                Toast.makeText(this, "Grant Location & Bluetooth permissions first", Toast.LENGTH_LONG).show()
                return
            }
            startBridgeService(Intent(this, NavService::class.java).apply {
                action = NavService.ACTION_START_BRIDGE
            })
        }
    }

    private fun startOfflineDemo() {
        if (!hasRequiredPermissions()) {
            requestRuntimePermissions()
            Toast.makeText(this, "Grant Location & Bluetooth permissions first", Toast.LENGTH_LONG).show()
            return
        }
        val intent = Intent(this, NavService::class.java).apply {
            action = NavService.ACTION_START
            putExtra(NavService.EXTRA_API_KEY, "")
            putExtra(NavService.EXTRA_ORIGIN_LAT, 47.3769)
            putExtra(NavService.EXTRA_ORIGIN_LON, 8.5417)
            putExtra(NavService.EXTRA_DEST_LAT, 47.3869)
            putExtra(NavService.EXTRA_DEST_LON, 8.5552)
        }
        startBridgeService(intent)
    }

    private fun startBridgeService(intent: Intent) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            startForegroundService(intent)
        } else {
            startService(intent)
        }
    }

    // ------------------------------------------------------------- UI

    private fun card(): LinearLayout = LinearLayout(this).apply {
        orientation = LinearLayout.VERTICAL
        setPadding(36, 28, 36, 28)
        background = GradientDrawable().apply {
            setColor(Color.WHITE)
            cornerRadius = 28f
            setStroke(2, Color.rgb(218, 224, 234))
        }
        layoutParams = LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT,
            ViewGroup.LayoutParams.WRAP_CONTENT,
        ).apply { bottomMargin = 24 }
    }

    private fun buildUi(): View {
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(32, 32, 32, 24)
            setBackgroundColor(Color.rgb(241, 245, 249))
        }

        // Status Header
        val header = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(36, 30, 36, 30)
            background = GradientDrawable().apply {
                setColor(Color.rgb(15, 23, 42))
                cornerRadius = 30f
            }
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT,
            ).apply { bottomMargin = 24 }
        }
        header.addView(TextView(this).apply {
            text = "WAYFINDER BRIDGE"
            textSize = 12f
            typeface = Typeface.DEFAULT_BOLD
            setTextColor(Color.rgb(96, 165, 250))
        })
        linkBadge = TextView(this).apply {
            text = "IDLE · Not connected"
            textSize = 20f
            typeface = Typeface.DEFAULT_BOLD
            setTextColor(Color.WHITE)
            setPadding(0, 6, 0, 4)
        }
        header.addView(linkBadge)
        summaryText = TextView(this).apply {
            text = "Open Google Maps or Waze — no typing needed"
            textSize = 13f
            setTextColor(Color.rgb(148, 163, 184))
        }
        header.addView(summaryText)
        root.addView(header)

        // Card 1: Auto-Mirror
        val mirrorCard = card()
        mirrorCard.addView(TextView(this).apply {
            text = "Auto-Mirror (Google Maps & Waze)"
            textSize = 16f
            typeface = Typeface.DEFAULT_BOLD
            setTextColor(Color.rgb(15, 23, 42))
        })
        notifStatusText = TextView(this).apply {
            text = "Notification Access: Checking..."
            textSize = 13f
            typeface = Typeface.DEFAULT_BOLD
            setPadding(0, 8, 0, 14)
        }
        mirrorCard.addView(notifStatusText)
        mirrorCard.addView(Button(this).apply {
            text = "Enable Notification Access"
            setOnClickListener {
                startActivity(Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS))
            }
        })
        connectBtn = Button(this).apply {
            text = "Connect Watch"
            setOnClickListener { toggleBridge() }
        }
        mirrorCard.addView(connectBtn)
        root.addView(mirrorCard)

        // Card 2: 1-Tap Full Route (Share-to-Wayfinder)
        val shareCard = card()
        shareCard.addView(TextView(this).apply {
            text = "1-Tap Full Blue Route"
            textSize = 16f
            typeface = Typeface.DEFAULT_BOLD
            setTextColor(Color.rgb(15, 23, 42))
        })
        shareCard.addView(TextView(this).apply {
            text = "In Google Maps, tap Share → Wayfinder"
            textSize = 13f
            setTextColor(Color.rgb(71, 85, 105))
            setPadding(0, 8, 0, 6)
        })
        routeDetailText = TextView(this).apply {
            text = "No shared route active"
            textSize = 13f
            setTextColor(Color.rgb(30, 64, 175))
            setPadding(0, 0, 0, 12)
        }
        shareCard.addView(routeDetailText)
        shareCard.addView(Button(this).apply {
            text = "Clear Route"
            setOnClickListener {
                if (NavService.isRunning) {
                    startService(Intent(this@MainActivity, NavService::class.java).apply {
                        action = NavService.ACTION_CLEAR_ROUTE
                    })
                }
            }
        })
        root.addView(shareCard)

        // Collapsible Advanced / Test section
        val advCard = card()
        advancedBody = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            visibility = View.GONE
            setPadding(0, 12, 0, 0)
        }
        advancedToggleBtn = Button(this).apply {
            text = "Show Advanced / Test"
            setOnClickListener {
                val show = advancedBody.visibility != View.VISIBLE
                advancedBody.visibility = if (show) View.VISIBLE else View.GONE
                text = if (show) "Hide Advanced / Test" else "Show Advanced / Test"
            }
        }
        advCard.addView(advancedToggleBtn)
        advancedBody.addView(TextView(this).apply {
            text = "Optional Google Maps API key (blank = free OSRM + OSM)"
            textSize = 12f
            setTextColor(Color.rgb(100, 116, 139))
            setPadding(0, 8, 0, 4)
        })
        apiKeyField = EditText(this).apply {
            hint = "Optional Google Maps API key"
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD
            setTextColor(Color.BLACK)
        }
        advancedBody.addView(apiKeyField)
        advancedBody.addView(Button(this).apply {
            text = "Run Offline Demo"
            setOnClickListener { startOfflineDemo() }
        })
        advCard.addView(advancedBody)
        root.addView(advCard)

        // Scrollable live event log
        logView = TextView(this).apply {
            text = "Ready."
            textSize = 11f
            setTextColor(Color.rgb(51, 65, 85))
            setPadding(16, 12, 16, 12)
        }
        val logScroll = ScrollView(this).apply {
            background = GradientDrawable().apply {
                setColor(Color.WHITE)
                cornerRadius = 20f
                setStroke(1, Color.rgb(218, 224, 234))
            }
            addView(logView)
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                0,
            ).apply { weight = 1f }
        }
        root.addView(logScroll)
        return root
    }

    override fun onStatusChanged(snapshot: NavService.StatusSnapshot) {
        handler.post { renderSnapshot(snapshot) }
    }

    private fun renderSnapshot(s: NavService.StatusSnapshot) {
        linkBadge.text = "${s.mode.name} · ${s.linkState.name}"
        summaryText.text = if (s.running) {
            "Watch: ${s.watchState} — ${s.activeSummary}"
        } else {
            "Open Google Maps or Waze — no typing needed"
        }
        connectBtn.text = if (s.running) "Disconnect" else "Connect Watch"
        routeDetailText.text = when (s.mode) {
            NavService.Mode.SHARED_ROUTE -> "Active: ${s.activeSummary}"
            NavService.Mode.MIRROR -> "Mirroring: ${s.activeSummary}"
            NavService.Mode.DEMO -> "Demo: ${s.activeSummary}"
            else -> "No shared route active"
        }
        if (s.recentLogs.isNotEmpty()) {
            logView.text = s.recentLogs.joinToString("\n")
        }
    }
}
