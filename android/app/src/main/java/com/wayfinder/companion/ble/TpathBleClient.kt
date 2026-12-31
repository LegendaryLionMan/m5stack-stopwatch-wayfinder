package com.wayfinder.companion.ble

import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothGattService
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.util.Log
import com.wayfinder.tpath.Tpath
import com.wayfinder.tpath.TpathCodec
import java.util.ArrayDeque
import java.util.UUID

/**
 * The BLE half of the link: the phone is the GATT central, the watch is the
 * peripheral.
 *
 * The flow is the one the protocol defines:
 *
 *   1. scan for the TPATH service
 *   2. connect and request an ATT MTU of 517 (data length extension)
 *   3. subscribe to the EVENT characteristic
 *   4. send HELLO, then the route, then the basemap
 *   5. stream a fix every second
 */
class TpathBleClient(
    private val context: Context,
    private val listener: Listener,
) {

    interface Listener {
        /** A frame arrived from the watch. */
        fun onFrame(frame: TpathCodec.Frame)

        /** The link state changed. */
        fun onLinkState(state: LinkState, detail: String = "")

        /** The watch asked for something (a reroute, a recentre...). */
        fun onRequest(code: Int, value: Int)

        /**
         * The STATUS characteristic was read. It is a bare payload, not a
         * framed message, so it never travels through [onFrame].
         */
        fun onStatus(status: TpathCodec.Status) {}
    }

    enum class LinkState { IDLE, SCANNING, CONNECTING, CONNECTED, DISCONNECTED, ERROR }

    companion object {
        private const val TAG = "TpathBleClient"
        private const val MTU_REQUEST = 517
        private const val SCAN_PERIOD_MS = 10_000L

        /** The ATT header: every write carries three bytes of it. */
        private const val ATT_OVERHEAD = 3

        /** index (u16) + count (u16) in front of a chunk's object data. */
        private const val CHUNK_HEADER_SIZE = 4

        /** How many times a refused write is retried before giving up. */
        private const val MAX_REFUSED_WRITES = 8
        private const val RETRY_DELAY_MS = 60L

        val SERVICE_UUID: UUID = UUID.fromString(Tpath.SERVICE_UUID)
        val CTRL_UUID: UUID = UUID.fromString(Tpath.CHAR_CTRL_UUID)
        val DATA_UUID: UUID = UUID.fromString(Tpath.CHAR_DATA_UUID)
        val EVENT_UUID: UUID = UUID.fromString(Tpath.CHAR_EVENT_UUID)
        val STATUS_UUID: UUID = UUID.fromString(Tpath.CHAR_STATUS_UUID)

        /** The Client Characteristic Configuration descriptor. */
        private val CCCD_UUID: UUID =
            UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")
    }

    private val handler = Handler(Looper.getMainLooper())
    private val adapter: BluetoothAdapter? =
        (context.getSystemService(Context.BLUETOOTH_SERVICE) as? BluetoothManager)?.adapter

    private var gatt: BluetoothGatt? = null
    private var device: BluetoothDevice? = null
    private var ctrl: BluetoothGattCharacteristic? = null
    private var data: BluetoothGattCharacteristic? = null
    private var event: BluetoothGattCharacteristic? = null
    private var statusChar: BluetoothGattCharacteristic? = null

    private var reader = TpathCodec.FrameReader()
    private val outbox = ArrayDeque<ByteArray>()
    private var outSeq = 1

    /**
     * The frame the GATT stack is writing right now, if any.
     *
     * The stack accepts one write at a time: a second call before the first
     * has completed is refused. Keeping the frame here — rather than
     * assuming the head of the queue is the one in flight — is what keeps a
     * failed or refused write from desynchronising the queue.
     */
    private var inFlight: ByteArray? = null

    /** Consecutive refused or failed writes; reset by a successful one. */
    private var refusedWrites = 0

    /** True once service discovery has been asked for, so it is asked once. */
    private var discoveryStarted = false

    /**
     * The ATT MTU the link negotiated. A chunk frame is 8 + 4 + 500 = 512
     * bytes, so anything below 515 cannot carry a route or a basemap at all.
     */
    @Volatile
    var attMtu: Int = 23
        private set

    /** The largest object chunk that fits the negotiated MTU. */
    val maxChunkPayload: Int
        get() = minOf(Tpath.MAX_CHUNK_PAYLOAD, attMtu - ATT_OVERHEAD - Tpath.FRAME_HEADER_SIZE - CHUNK_HEADER_SIZE)
            .coerceAtLeast(16)

    /** True when the negotiated MTU can carry a full-size chunk frame. */
    val mtuFitsChunks: Boolean
        get() = attMtu >= ATT_OVERHEAD + Tpath.FRAME_HEADER_SIZE + CHUNK_HEADER_SIZE + Tpath.MAX_CHUNK_PAYLOAD

    /** Current number of frames queued for transmission. */
    val outboxSize: Int
        get() = synchronized(outbox) { outbox.size }

    /**
     * Drop queued basemap frames so a new route or zoom level appears on the
     * watch immediately without waiting behind stale JPEG chunks.
     */
    fun dropPendingBasemap() {
        synchronized(outbox) {
            val it = outbox.iterator()
            while (it.hasNext()) {
                val wire = it.next()
                if (wire.size >= 3) {
                    val type = wire[2].toInt() and 0xFF
                    if (type == Tpath.MSG_BASEMAP_BEGIN ||
                        type == Tpath.MSG_BASEMAP_CHUNK ||
                        type == Tpath.MSG_BASEMAP_END
                    ) {
                        it.remove()
                    }
                }
            }
        }
    }

    @Volatile
    var state: LinkState = LinkState.IDLE
        private set

    @Volatile
    var rssi: Int = 0
        private set

    // ------------------------------------------------------------- scanning

    private val scanCallback = object : ScanCallback() {
        override fun onScanResult(callbackType: Int, result: ScanResult) {
            val found = result.device
            if (found == null) {
                return
            }
            Log.i(TAG, "found ${found.address}")
            stopScan()
            connect(found)
        }

        override fun onScanFailed(errorCode: Int) {
            Log.w(TAG, "the scan failed with $errorCode")
            setState(LinkState.ERROR, "scan failed")
        }
    }

    @SuppressLint("MissingPermission")
    fun startScan() {
        // Reading the scanner needs the Bluetooth permission, so it belongs
        // inside the guard: outside it, a denied permission threw straight out
        // of the service and killed the process.
        val scanner = try {
            adapter?.bluetoothLeScanner
        } catch (error: SecurityException) {
            setState(LinkState.ERROR, "no Bluetooth permission")
            return
        }
        if (scanner == null) {
            setState(LinkState.ERROR, "no BLE scanner")
            return
        }
        setState(LinkState.SCANNING)
        val settings = ScanSettings.Builder()
            .setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY)
            .build()
        val filters = listOf(
            android.bluetooth.le.ScanFilter.Builder()
                .setServiceUuid(android.os.ParcelUuid(SERVICE_UUID))
                .build(),
        )
        try {
            scanner.startScan(filters, settings, scanCallback)
            // Keep looking. A ten second window is short, and the watch may
            // still be booting when the scan starts.
            handler.removeCallbacks(rescan)
            handler.postDelayed(rescan, SCAN_PERIOD_MS)
        } catch (error: SecurityException) {
            setState(LinkState.ERROR, "no Bluetooth permission")
        }
    }

    /** Start the scan again, so the phone keeps looking for the watch. */
    private val rescan = Runnable {
        if (state == LinkState.SCANNING) {
            stopScan()
            startScan()
        }
    }

    @SuppressLint("MissingPermission")
    fun stopScan() {
        handler.removeCallbacks(rescan)
        try {
            adapter?.bluetoothLeScanner?.stopScan(scanCallback)
        } catch (error: Exception) {
            // Nothing to stop.
        }
    }

    // ----------------------------------------------------------- connecting

    @SuppressLint("MissingPermission")
    private fun connect(target: BluetoothDevice) {
        setState(LinkState.CONNECTING, target.address)
        device = target
        gatt = target.connectGatt(context, false, gattCallback, BluetoothDevice.TRANSPORT_LE)
    }

    private val gattCallback = object : BluetoothGattCallback() {
        @SuppressLint("MissingPermission")
        override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) {
            when (newState) {
                BluetoothProfile.STATE_CONNECTED -> {
                    Log.i(TAG, "connected")
                    setState(LinkState.CONNECTED)
                    discoveryStarted = false
                    // One GATT operation at a time: the stack refuses a second
                    // call while the first is still open. Ask for the MTU now
                    // and discover the services from its callback.
                    try {
                        g.requestMtu(MTU_REQUEST)
                    } catch (error: Exception) {
                        Log.w(TAG, "the MTU request failed: ${error.message}")
                    }
                    // If the exchange never reports back, do not stall here.
                    handler.postDelayed({ discoverServicesOnce(g) }, 1_500L)
                }

                BluetoothProfile.STATE_DISCONNECTED -> {
                    Log.i(TAG, "disconnected (status $status)")
                    close()
                    setState(LinkState.DISCONNECTED)
                }
            }
        }

        @SuppressLint("MissingPermission")
        private fun discoverServicesOnce(g: BluetoothGatt) {
            if (discoveryStarted) {
                return
            }
            discoveryStarted = true
            try {
                g.discoverServices()
            } catch (error: Exception) {
                Log.w(TAG, "the service discovery failed: ${error.message}")
            }
        }

        override fun onMtuChanged(g: BluetoothGatt, mtu: Int, status: Int) {
            attMtu = mtu
            Log.i(TAG, "the ATT MTU is now $mtu (status $status)")
            if (!mtuFitsChunks) {
                Log.w(TAG, "an MTU of $mtu cannot carry a 512 byte chunk frame")
            }
            discoverServicesOnce(g)
        }

        @SuppressLint("MissingPermission")
        override fun onServicesDiscovered(g: BluetoothGatt, status: Int) {
            if (status != BluetoothGatt.GATT_SUCCESS) {
                setState(LinkState.ERROR, "service discovery failed")
                return
            }
            val service = g.getService(SERVICE_UUID)
            if (service == null) {
                setState(LinkState.ERROR, "no TPATH service")
                return
            }
            ctrl = service.getCharacteristic(CTRL_UUID)
            data = service.getCharacteristic(DATA_UUID)
            event = service.getCharacteristic(EVENT_UUID)
            statusChar = service.getCharacteristic(STATUS_UUID)

            if (ctrl == null || data == null || event == null) {
                setState(LinkState.ERROR, "the TPATH characteristics are missing")
                return
            }

            // Subscribe to the watch's notifications. The descriptor write is
            // itself a GATT operation, so nothing else may be issued until it
            // reports back — see onDescriptorWrite.
            try {
                val notifyCharacteristic = event ?: return
                g.setCharacteristicNotification(notifyCharacteristic, true)
                // The descriptor setters are deprecated from API 33, but
                // they are the only path that works all the way down to the
                // app's minSdk of 26.
                val descriptor = notifyCharacteristic.getDescriptor(CCCD_UUID)
                if (descriptor == null) {
                    readStatusThenSend(g)
                    return
                }
                descriptor.value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
                if (!g.writeDescriptor(descriptor)) {
                    Log.w(TAG, "the descriptor write was refused")
                    readStatusThenSend(g)
                }
            } catch (error: Exception) {
                Log.w(TAG, "could not subscribe to the events: ${error.message}")
                readStatusThenSend(g)
            }
        }

        override fun onDescriptorWrite(
            g: BluetoothGatt,
            descriptor: BluetoothGattDescriptor,
            status: Int,
        ) {
            if (status != BluetoothGatt.GATT_SUCCESS) {
                Log.w(TAG, "the notification descriptor write returned $status")
            }
            readStatusThenSend(g)
        }

        /**
         * Read STATUS, then let the queued HELLO go out.
         *
         * Each step waits for the previous one's callback: issuing the read and
         * the write together gets the second one refused, and a refused HELLO
         * used to be dropped, which killed the session silently.
         */
        @SuppressLint("MissingPermission")
        private fun readStatusThenSend(g: BluetoothGatt) {
            val characteristic = statusChar
            if (characteristic == null) {
                flush()
                return
            }
            try {
                if (!g.readCharacteristic(characteristic)) {
                    Log.w(TAG, "the status read was refused")
                    flush()
                }
            } catch (error: Exception) {
                Log.w(TAG, "could not read the status: ${error.message}")
                flush()
            }
        }

        @SuppressLint("MissingPermission")
        override fun onCharacteristicWrite(
            g: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            status: Int,
        ) {
            val written: ByteArray?
            synchronized(outbox) {
                written = inFlight
                inFlight = null
            }
            if (status == BluetoothGatt.GATT_SUCCESS) {
                // Retire exactly the frame that was written — not whatever
                // happens to be at the head of the queue.
                synchronized(outbox) {
                    if (written != null) {
                        outbox.remove(written)
                    }
                }
                refusedWrites = 0
                flush()
                return
            }
            // The frame never reached the watch. Leave it at the head of the
            // queue: dropping it silently corrupts whatever object the watch
            // is reassembling, and the phone would carry on as if it had been
            // delivered.
            Log.w(TAG, "the write completed with $status; keeping the frame")
            retryAfterRefusal()
        }

        @SuppressLint("MissingPermission")
        override fun onCharacteristicChanged(
            g: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            value: ByteArray,
        ) {
            if (characteristic.uuid != EVENT_UUID) {
                return
            }
            reader.feed(value)
            while (true) {
                val frame = reader.next() ?: break
                when (frame.type) {
                    Tpath.MSG_REQUEST -> {
                        TpathCodec.parseRequest(frame)?.let {
                            listener.onRequest(it.code, it.value)
                        }
                    }

                    Tpath.MSG_PING -> {
                        // Answer the watch's liveness probe.
                        send(TpathCodec.Frame(Tpath.MSG_PONG, 0, 0, frame.payload))
                    }

                    else -> listener.onFrame(frame)
                }
            }
        }

        @Deprecated("Superseded by onCharacteristicChanged with the value")
        @Suppress("DEPRECATION")
        override fun onCharacteristicChanged(g: BluetoothGatt, characteristic: BluetoothGattCharacteristic) {
            onCharacteristicChanged(g, characteristic, characteristic.value ?: ByteArray(0))
        }

        override fun onCharacteristicRead(
            g: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            value: ByteArray,
            status: Int,
        ) {
            if (status == BluetoothGatt.GATT_SUCCESS &&
                characteristic.uuid == STATUS_UUID
            ) {
                // STATUS is a bare 16-byte payload, not a framed message. It
                // used to be handed on as an MSG_STATE frame, which made the
                // STATE parser read has_route/has_basemap/route_id as
                // reason/battery/rssi/uptime.
                val decoded = TpathCodec.decodeStatus(value)
                if (decoded == null) {
                    Log.w(TAG, "the status payload was ${value.size} bytes, not 16")
                } else {
                    Log.i(
                        TAG,
                        "the watch status: state=${decoded.state} route=${decoded.hasRoute} " +
                            "map=${decoded.hasBasemap} routeId=${decoded.routeId}",
                    )
                    listener.onStatus(decoded)
                }
            } else if (status != BluetoothGatt.GATT_SUCCESS) {
                Log.w(TAG, "the status read returned $status")
            }
            // The read is the last link in the start-up chain: anything queued
            // while the link was coming up (the HELLO) goes out now.
            flush()
        }

        override fun onReadRemoteRssi(g: BluetoothGatt, rssiValue: Int, status: Int) {
            rssi = rssiValue
        }
    }

    // ------------------------------------------------------------- sending

    /** Queue one frame for the watch. */
    fun send(frame: TpathCodec.Frame) {
        val wire: ByteArray
        synchronized(outbox) {
            // The sequence number is handed out under the same lock as the
            // queue, so two threads cannot end up with the same number.
            frame.seq = outSeq++
            wire = TpathCodec.encode(frame)
            outbox.addLast(wire)
        }
        flush()
    }

    /** Queue a frame that must not wait (a fix, for example). */
    fun sendUrgent(frame: TpathCodec.Frame) {
        frame.flags = frame.flags or Tpath.FLAG_URGENT
        send(frame)
    }

    /**
     * Write the head of the outbox, if there is one.
     *
     * The GATT stack accepts one write at a time: a second call before the
     * first has completed is rejected. So exactly one frame is in flight and
     * the next one goes out from onCharacteristicWrite. Without that, a
     * 40 KB basemap would stall after its first chunk.
     */
    @SuppressLint("MissingPermission")
    private fun flush() {
        val g = gatt ?: return
        val wire: ByteArray
        val characteristic: BluetoothGattCharacteristic
        synchronized(outbox) {
            // One write at a time: the GATT stack refuses a second write
            // while the first one is still open.
            if (inFlight != null) {
                return
            }
            wire = outbox.peekFirst() ?: return
            // The session-level commands go on CTRL so they are never stuck
            // behind a basemap transfer on DATA.
            characteristic = characteristicFor(wire) ?: return
            // Claim the frame in the same critical section that looked at the
            // queue. Peeking and marking in two separate blocks let two
            // threads both decide to write the same frame.
            inFlight = wire
        }
        val status = try {
            g.writeCharacteristic(
                characteristic,
                wire,
                BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT,
            )
        } catch (error: Exception) {
            Log.w(TAG, "the write failed: ${error.message}")
            BluetoothGatt.GATT_FAILURE
        }
        if (status != BluetoothGatt.GATT_SUCCESS) {
            // The stack refused the frame, so no callback will arrive for it.
            // The frame stays at the head of the queue and is retried: a
            // dropped chunk is a hole in the object the watch is rebuilding,
            // and it would only surface much later as a CRC failure.
            synchronized(outbox) {
                if (inFlight === wire) {
                    inFlight = null
                }
            }
            retryAfterRefusal()
        }
    }

    /** Back off and try the same frame again, or give up loudly. */
    private fun retryAfterRefusal() {
        refusedWrites++
        if (refusedWrites > MAX_REFUSED_WRITES) {
            setState(
                LinkState.ERROR,
                "the watch keeps refusing writes (ATT MTU $attMtu)",
            )
            return
        }
        handler.postDelayed({ flush() }, RETRY_DELAY_MS)
    }

    /** CTRL carries the small session commands, DATA the bulk stream. */
    private fun characteristicFor(wire: ByteArray): BluetoothGattCharacteristic? {
        if (wire.size < 3) {
            return data ?: ctrl
        }
        val type = wire[2].toInt() and 0xFF
        return when (type) {
            Tpath.MSG_HELLO, Tpath.MSG_SET_VIEW, Tpath.MSG_ROUTE_CLEAR,
            Tpath.MSG_PING, Tpath.MSG_SET_OPTIONS,
            -> ctrl ?: data

            else -> data ?: ctrl
        }
    }

    fun close() {
        // Stop looking for the watch: leaving the scan and its rescan timer
        // running meant a stopped session could still connect to it.
        stopScan()
        try {
            gatt?.close()
        } catch (error: Exception) {
            Log.w(TAG, "could not close the GATT client: ${error.message}")
        }
        gatt = null
        ctrl = null
        data = null
        event = null
        statusChar = null
        discoveryStarted = false
        refusedWrites = 0
        synchronized(outbox) {
            outbox.clear()
            inFlight = null
        }
        // A fresh reader: a half-received frame from the old connection must
        // not leak into the new one.
        reader = TpathCodec.FrameReader()
    }

    private fun setState(next: LinkState, detail: String = "") {
        state = next
        listener.onLinkState(next, detail)
    }
}
