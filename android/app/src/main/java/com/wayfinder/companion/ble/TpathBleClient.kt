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
    }

    enum class LinkState { IDLE, SCANNING, CONNECTING, CONNECTED, DISCONNECTED, ERROR }

    companion object {
        private const val TAG = "TpathBleClient"
        private const val MTU_REQUEST = 517
        private const val SCAN_PERIOD_MS = 10_000L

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
        val scanner = adapter?.bluetoothLeScanner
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
                    // Ask for the largest ATT payload the watch can carry.
                    try {
                        g.requestMtu(MTU_REQUEST)
                    } catch (error: Exception) {
                        Log.w(TAG, "the MTU request failed: ${error.message}")
                    }
                    try {
                        g.discoverServices()
                    } catch (error: Exception) {
                        Log.w(TAG, "the service discovery failed: ${error.message}")
                    }
                }

                BluetoothProfile.STATE_DISCONNECTED -> {
                    Log.i(TAG, "disconnected (status $status)")
                    close()
                    setState(LinkState.DISCONNECTED)
                }
            }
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
            val statusChar = service.getCharacteristic(STATUS_UUID)

            if (ctrl == null || data == null || event == null) {
                setState(LinkState.ERROR, "the TPATH characteristics are missing")
                return
            }

            // Subscribe to the watch's notifications.
            try {
                val notifyCharacteristic = event ?: return
                g.setCharacteristicNotification(notifyCharacteristic, true)
                // The descriptor setters are deprecated from API 33, but
                // they are the only path that works all the way down to the
                // app's minSdk of 26.
                val descriptor = notifyCharacteristic.getDescriptor(CCCD_UUID)
                if (descriptor != null) {
                    descriptor.value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
                    g.writeDescriptor(descriptor)
                }
            } catch (error: Exception) {
                Log.w(TAG, "could not subscribe to the events: ${error.message}")
            }

            // Read the watch's status so the phone knows whether it already
            // holds a route.
            statusChar?.let {
                try {
                    g.readCharacteristic(it)
                } catch (error: Exception) {
                    Log.w(TAG, "could not read the status: ${error.message}")
                }
            }

            // The characteristics only exist now. Anything that was queued
            // before this point — the HELLO, which is sent as soon as the
            // link is up — can go out now.
            flush()
        }

        override fun onMtuChanged(g: BluetoothGatt, mtu: Int, status: Int) {
            Log.i(TAG, "the ATT MTU is now $mtu")
        }

        @SuppressLint("MissingPermission")
        override fun onCharacteristicWrite(
            g: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            status: Int,
        ) {
            if (status != BluetoothGatt.GATT_SUCCESS) {
                Log.w(TAG, "the write completed with $status")
            }
            // The stack is free again: retire exactly the frame that was
            // written — not whatever happens to be at the head of the queue —
            // and put the next one on the wire.
            synchronized(outbox) {
                val written = inFlight
                inFlight = null
                if (written != null) {
                    outbox.remove(written)
                }
            }
            flush()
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
            if (status != BluetoothGatt.GATT_SUCCESS) {
                Log.w(TAG, "the status read returned $status")
                return
            }
            if (characteristic.uuid == STATUS_UUID) {
                TpathCodec.decodeStatus(value)?.let { status ->
                    Log.i(TAG, "the watch status: state=${status.state} route=${status.hasRoute} map=${status.hasBasemap}")
                    listener.onFrame(
                        TpathCodec.Frame(Tpath.MSG_STATE, 0, 0, value),
                    )
                }
            }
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
        synchronized(outbox) {
            // One write at a time: the GATT stack refuses a second write
            // while the first one is still open.
            if (inFlight != null) {
                return
            }
            wire = outbox.peekFirst() ?: return
        }
        // The session-level commands go on CTRL so they are never stuck
        // behind a basemap transfer on DATA.
        val characteristic = characteristicFor(wire) ?: return
        synchronized(outbox) {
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
            Log.w(TAG, "the write returned $status")
            // The stack refused the frame, so no callback will arrive for it.
            // Drop it and try the next one: one refused frame must not stall
            // the queue.
            synchronized(outbox) {
                if (inFlight === wire) {
                    inFlight = null
                }
                outbox.remove(wire)
            }
            handler.post { flush() }
        }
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
        try {
            gatt?.close()
        } catch (error: Exception) {
            Log.w(TAG, "could not close the GATT client: ${error.message}")
        }
        gatt = null
        ctrl = null
        data = null
        event = null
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
