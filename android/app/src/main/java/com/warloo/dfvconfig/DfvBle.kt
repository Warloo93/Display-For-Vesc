package com.warloo.dfvconfig

import android.annotation.SuppressLint
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothProfile
import android.content.Context
import android.os.Build
import android.os.Handler
import android.os.Looper
import java.util.UUID

/**
 * GATT client for the display's config service (see ble_config.h in the firmware).
 * Android allows one GATT operation at a time, so every operation goes through a queue.
 * All Listener calls arrive on the main thread.
 */
@SuppressLint("MissingPermission")   // MainActivity checks the permissions before connecting
class DfvBle(private val ctx: Context, private val listener: Listener) : BluetoothGattCallback() {

    interface Listener {
        fun onReady()
        fun onDisconnected(why: String)
        fun onConfig(json: String)
        fun onStatus(json: String)
        fun onSetReply(text: String)
        fun onCmd(json: String)
    }

    companion object {
        val SVC: UUID    = UUID.fromString("d1f0a000-5b3e-4c8a-9e21-7a4f00d5f0e1")
        val CONFIG: UUID = UUID.fromString("d1f0a001-5b3e-4c8a-9e21-7a4f00d5f0e1")
        val STATUS: UUID = UUID.fromString("d1f0a002-5b3e-4c8a-9e21-7a4f00d5f0e1")
        val SET: UUID    = UUID.fromString("d1f0a003-5b3e-4c8a-9e21-7a4f00d5f0e1")
        val CMD: UUID    = UUID.fromString("d1f0a004-5b3e-4c8a-9e21-7a4f00d5f0e1")
        private val CCCD: UUID = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")
        private const val OP_TIMEOUT_MS = 6000L
    }

    private val main = Handler(Looper.getMainLooper())
    private var gatt: BluetoothGatt? = null
    private var ready = false
    private var closed = false

    // ---- operation queue ----
    private val ops = ArrayDeque<() -> Boolean>()   // returns false if the call could not start
    private var busy = false
    private val timeout = Runnable { opDone() }      // a lost callback must not stall the queue

    private fun enqueue(op: () -> Boolean) { main.post { ops.addLast(op); next() } }

    private fun next() {
        if (busy || closed) return
        val op = ops.removeFirstOrNull() ?: return
        busy = true
        main.postDelayed(timeout, OP_TIMEOUT_MS)
        if (!op()) opDone()
    }

    private fun opDone() {
        main.removeCallbacks(timeout)
        busy = false
        next()
    }

    // ---- public API ----
    fun connect(dev: BluetoothDevice) {
        closed = false
        discoverTries = 0
        gatt = dev.connectGatt(ctx, false, this, BluetoothDevice.TRANSPORT_LE)
    }

    fun close() {
        closed = true
        ops.clear()
        main.removeCallbacks(timeout)
        gatt?.let { it.disconnect(); it.close() }
        gatt = null
        ready = false
    }

    fun readConfig() = read(CONFIG)
    fun readStatus() = read(STATUS)
    fun sendSettings(form: String) = write(SET, form)
    fun sendCommand(cmd: String) = write(CMD, cmd)

    private fun ch(u: UUID): BluetoothGattCharacteristic? = gatt?.getService(SVC)?.getCharacteristic(u)

    private fun read(u: UUID) = enqueue {
        val c = ch(u); val g = gatt
        c != null && g != null && g.readCharacteristic(c)
    }

    @Suppress("DEPRECATION")
    private fun write(u: UUID, text: String) = enqueue {
        val c = ch(u); val g = gatt
        if (c == null || g == null) return@enqueue false
        val bytes = text.toByteArray(Charsets.UTF_8)
        if (Build.VERSION.SDK_INT >= 33) {
            g.writeCharacteristic(c, bytes, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT) == BluetoothGatt.GATT_SUCCESS
        } else {
            c.writeType = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
            c.value = bytes
            g.writeCharacteristic(c)
        }
    }

    @Suppress("DEPRECATION")
    private fun subscribe(u: UUID) = enqueue {
        val c = ch(u); val g = gatt
        val d = c?.getDescriptor(CCCD)
        if (c == null || g == null || d == null || !g.setCharacteristicNotification(c, true)) return@enqueue false
        val v = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
        if (Build.VERSION.SDK_INT >= 33) {
            g.writeDescriptor(d, v) == BluetoothGatt.GATT_SUCCESS
        } else {
            d.value = v
            g.writeDescriptor(d)
        }
    }

    // ---- callbacks (binder thread -> main) ----
    override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) {
        main.post {
            if (closed) return@post
            if (newState == BluetoothProfile.STATE_CONNECTED && status == BluetoothGatt.GATT_SUCCESS) {
                // Big MTU first: the display's notifications are cut to MTU - 3 bytes.
                if (!g.requestMtu(247)) g.discoverServices()
            } else {
                val why = if (ready) "Disconnected" else "Could not connect (status $status)"
                close()
                listener.onDisconnected(why)
            }
        }
    }

    override fun onMtuChanged(g: BluetoothGatt, mtu: Int, status: Int) {
        // A short pause before discovery: some phones (Xiaomi among them) return an
        // empty service list when discovery starts right after the MTU exchange.
        main.postDelayed({ if (!closed) g.discoverServices() }, 300)
    }

    private var discoverTries = 0

    // Hidden API: drops Android's cached service list of this device.
    private fun refreshCache(g: BluetoothGatt) = try {
        g.javaClass.getMethod("refresh").invoke(g) as Boolean
    } catch (_: Exception) { false }

    override fun onServicesDiscovered(g: BluetoothGatt, status: Int) {
        main.post {
            if (closed) return@post
            if (g.getService(SVC) == null) {
                if (discoverTries++ < 2) {           // stale cache or an early empty answer: try again
                    refreshCache(g)
                    main.postDelayed({ if (!closed) g.discoverServices() }, 800)
                    return@post
                }
                val seen = g.services.joinToString { it.uuid.toString().substring(0, 8) }.ifEmpty { "none" }
                close()
                listener.onDisconnected("This device has no DFV config service (status $status, services: $seen)")
                return@post
            }
            subscribe(SET)
            subscribe(CMD)
            read(CONFIG)
            read(STATUS)
            enqueue { ready = true; listener.onReady(); false }
        }
    }

    override fun onCharacteristicRead(g: BluetoothGatt, c: BluetoothGattCharacteristic, value: ByteArray, status: Int) {
        val text = String(value, Charsets.UTF_8)
        main.post {
            if (status == BluetoothGatt.GATT_SUCCESS) when (c.uuid) {
                CONFIG -> listener.onConfig(text)
                STATUS -> listener.onStatus(text)
            }
            opDone()
        }
    }

    @Deprecated("API < 33")
    @Suppress("DEPRECATION")
    override fun onCharacteristicRead(g: BluetoothGatt, c: BluetoothGattCharacteristic, status: Int) {
        if (Build.VERSION.SDK_INT < 33) onCharacteristicRead(g, c, c.value ?: ByteArray(0), status)
    }

    override fun onCharacteristicWrite(g: BluetoothGatt, c: BluetoothGattCharacteristic, status: Int) {
        main.post { opDone() }
    }

    override fun onDescriptorWrite(g: BluetoothGatt, d: BluetoothGattDescriptor, status: Int) {
        main.post { opDone() }
    }

    override fun onCharacteristicChanged(g: BluetoothGatt, c: BluetoothGattCharacteristic, value: ByteArray) {
        val text = String(value, Charsets.UTF_8)
        main.post {
            when (c.uuid) {
                SET -> listener.onSetReply(text)
                CMD -> listener.onCmd(text)
            }
        }
    }

    @Deprecated("API < 33")
    @Suppress("DEPRECATION")
    override fun onCharacteristicChanged(g: BluetoothGatt, c: BluetoothGattCharacteristic) {
        if (Build.VERSION.SDK_INT < 33) onCharacteristicChanged(g, c, c.value ?: ByteArray(0))
    }
}
