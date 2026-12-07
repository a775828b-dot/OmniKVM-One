package com.omnikvm.android

import android.hardware.usb.UsbConstants
import android.hardware.usb.UsbDevice
import android.hardware.usb.UsbDeviceConnection
import android.hardware.usb.UsbEndpoint
import android.hardware.usb.UsbInterface
import android.hardware.usb.UsbManager
import android.util.Log
import java.nio.charset.StandardCharsets
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicReference

/**
 * Direct zero-dependency USB CDC-ACM driver for OmniKVM-One CH32V203C8T6 (VID 0x1A86, PID 0xFE0C).
 * Implements the exact same newline-JSON protocol & mouse-move coalescing as Windows native_app/serial_hid.h!
 */
class Ch32HidController(private val onStatusChanged: (StatusSnapshot) -> Unit) {

    data class StatusSnapshot(
        val connected: Boolean = false,
        val vbusB: Boolean = false,
        val hidReady: Boolean = false,
        val rttMs: Float = 0f,
        val fw: String = "",
    )

    companion object {
        private const val TAG = "OmniKVM-CH32"
        const val VID_CH32 = 0x1A86
        const val PID_OMNIKVM = 0xFE0C
    }

    private val running = AtomicBoolean(false)
    private var conn: UsbDeviceConnection? = null
    private var ctrlIface: UsbInterface? = null
    private var dataIface: UsbInterface? = null
    private var epOut: UsbEndpoint? = null
    private var epIn: UsbEndpoint? = null
    private var worker: Thread? = null

    private val cmdQueue = LinkedBlockingQueue<String>(256)
    private val pendingMove = AtomicReference<String?>(null)
    private val wakeSignal = Object()

    @Volatile var status = StatusSnapshot()
        private set

    // Active 6KRO keyboard state
    private var modMask = 0
    private val pressedKeys = LinkedHashSet<Int>()

    fun isConnected(): Boolean = running.get() && conn != null

    fun start(usbManager: UsbManager, device: UsbDevice): Boolean {
        stop()
        val c = usbManager.openDevice(device) ?: run {
            Log.e(TAG, "openDevice failed for CH32V203")
            return false
        }

        // Find CDC Control (class 2) and CDC Data (class 10) interfaces
        var iCtrl: UsbInterface? = null
        var iData: UsbInterface? = null
        for (i in 0 until device.interfaceCount) {
            val intf = device.getInterface(i)
            when (intf.interfaceClass) {
                UsbConstants.USB_CLASS_COMM -> if (iCtrl == null) iCtrl = intf
                UsbConstants.USB_CLASS_CDC_DATA -> if (iData == null) iData = intf
            }
        }
        if (iData == null && device.interfaceCount >= 2) {
            iCtrl = device.getInterface(0)
            iData = device.getInterface(1)
        }
        if (iData == null) {
            Log.e(TAG, "CDC Data interface not found")
            c.close()
            return false
        }

        if (iCtrl != null) c.claimInterface(iCtrl, true)
        if (!c.claimInterface(iData, true)) {
            Log.e(TAG, "Failed to claim CDC Data interface")
            if (iCtrl != null) c.releaseInterface(iCtrl)
            c.close()
            return false
        }

        var outEp: UsbEndpoint? = null
        var inEp: UsbEndpoint? = null
        for (i in 0 until iData.endpointCount) {
            val ep = iData.getEndpoint(i)
            if (ep.type == UsbConstants.USB_ENDPOINT_XFER_BULK) {
                if (ep.direction == UsbConstants.USB_DIR_OUT) outEp = ep
                else if (ep.direction == UsbConstants.USB_DIR_IN) inEp = ep
            }
        }
        if (outEp == null || inEp == null) {
            Log.e(TAG, "CDC bulk endpoints not found")
            c.releaseInterface(iData)
            if (iCtrl != null) c.releaseInterface(iCtrl)
            c.close()
            return false
        }

        // Configure CDC-ACM line coding: 115200 8N1 + DTR|RTS asserted
        val lineCoding = byteArrayOf(
            0x00, 0xC2.toByte(), 0x01, 0x00, // 115200 LE
            0x00, // 1 stop bit
            0x00, // no parity
            0x08  // 8 data bits
        )
        val ctrlIdx = iCtrl?.id ?: 0
        c.controlTransfer(0x21, 0x20, 0, ctrlIdx, lineCoding, lineCoding.size, 500)
        c.controlTransfer(0x21, 0x22, 0x03, ctrlIdx, null, 0, 500) // DTR=1, RTS=1

        conn = c
        ctrlIface = iCtrl
        dataIface = iData
        epOut = outEp
        epIn = inEp
        running.set(true)
        cmdQueue.clear()
        pendingMove.set(null)

        worker = Thread({ ioLoop() }, "OmniKVM-CH32-IO").apply {
            priority = Thread.MAX_PRIORITY
            start()
        }
        Log.i(TAG, "CH32V203 CDC connected (out=${outEp.address}, in=${inEp.address})")
        return true
    }

    fun stop() {
        running.set(false)
        synchronized(wakeSignal) { wakeSignal.notifyAll() }
        worker?.let {
            try { it.join(400) } catch (_: InterruptedException) {}
        }
        worker = null
        try {
            dataIface?.let { conn?.releaseInterface(it) }
            ctrlIface?.let { conn?.releaseInterface(it) }
            conn?.close()
        } catch (_: Throwable) {}
        conn = null
        ctrlIface = null
        dataIface = null
        epOut = null
        epIn = null
        synchronized(this) {
            modMask = 0
            pressedKeys.clear()
        }
        updateStatus(StatusSnapshot(connected = false))
    }

    private fun updateStatus(s: StatusSnapshot) {
        status = s
        onStatusChanged(s)
    }

    private fun enqueue(json: String) {
        if (!running.get()) return
        if (!cmdQueue.offer(json)) {
            cmdQueue.poll()
            cmdQueue.offer(json)
        }
        synchronized(wakeSignal) { wakeSignal.notify() }
    }

    fun postMouseMove(normX: Float, normY: Float, buttons: Int = 0) {
        if (!running.get()) return
        val x = (normX.coerceIn(0f, 1f) * 32767f).toInt()
        val y = (normY.coerceIn(0f, 1f) * 32767f).toInt()
        // Coalesce rapid pointer moves so drags never queue lag!
        pendingMove.set("{\"cmd\":\"mouse_abs\",\"x\":$x,\"y\":$y,\"buttons\":$buttons,\"wheel\":0}")
        synchronized(wakeSignal) { wakeSignal.notify() }
    }

    fun postMouseAction(normX: Float, normY: Float, buttons: Int, wheel: Int = 0) {
        val x = (normX.coerceIn(0f, 1f) * 32767f).toInt()
        val y = (normY.coerceIn(0f, 1f) * 32767f).toInt()
        pendingMove.set(null)
        enqueue("{\"cmd\":\"mouse_abs\",\"x\":$x,\"y\":$y,\"buttons\":$buttons,\"wheel\":$wheel}")
    }

    fun postMouseClick(normX: Float, normY: Float, button: Int = 1, doubleClick: Boolean = false) {
        val x = (normX.coerceIn(0f, 1f) * 32767f).toInt()
        val y = (normY.coerceIn(0f, 1f) * 32767f).toInt()
        enqueue("{\"cmd\":\"mouse_click\",\"x\":$x,\"y\":$y,\"button\":$button,\"double\":$doubleClick}")
    }

    @Synchronized
    fun setModifier(modBit: Int, down: Boolean) {
        modMask = if (down) (modMask or modBit) else (modMask and modBit.inv())
        sendCurrentKeyReportLocked()
    }

    @Synchronized
    fun setKey(hidCode: Int, down: Boolean) {
        if (hidCode <= 0) return
        if (down) {
            if (pressedKeys.size < 6) pressedKeys.add(hidCode)
        } else {
            pressedKeys.remove(hidCode)
        }
        sendCurrentKeyReportLocked()
    }

    @Synchronized
    private fun sendCurrentKeyReportLocked() {
        val k = IntArray(6)
        var idx = 0
        for (code in pressedKeys) {
            if (idx >= 6) break
            k[idx++] = code
        }
        enqueue("{\"cmd\":\"key_report\",\"mod\":$modMask,\"keys\":[${k[0]},${k[1]},${k[2]},${k[3]},${k[4]},${k[5]}]}")
    }

    fun postKeyTap(hidCode: Int, mod: Int = 0) {
        enqueue("{\"cmd\":\"key_report\",\"mod\":$mod,\"keys\":[$hidCode,0,0,0,0,0]}")
        enqueue("{\"cmd\":\"key_release\"}")
    }

    fun postComboTap(mod: Int, hidCode: Int) {
        enqueue("{\"cmd\":\"key_report\",\"mod\":$mod,\"keys\":[$hidCode,0,0,0,0,0]}")
        enqueue("{\"cmd\":\"key_release\"}")
    }

    fun postTypeAscii(text: String) {
        Thread {
            for (ch in text) {
                if (!running.get()) break
                if (ch == '\r') continue
                val pair = HidKeyMap.asciiToHid(ch) ?: continue
                enqueue("{\"cmd\":\"key_report\",\"mod\":${pair.first},\"keys\":[${pair.second},0,0,0,0,0]}")
                Thread.sleep(12)
                enqueue("{\"cmd\":\"key_release\"}")
                Thread.sleep(10)
            }
        }.start()
    }

    @Synchronized
    fun postHidReset() {
        modMask = 0
        pressedKeys.clear()
        pendingMove.set(null)
        enqueue("{\"cmd\":\"hid_reset\"}")
    }

    fun postAtx(action: String, ms: Int) {
        enqueue("{\"cmd\":\"atx\",\"action\":\"$action\",\"ms\":$ms}")
    }

    private fun ioLoop() {
        val c = conn ?: return
        val outE = epOut ?: return
        val inE = epIn ?: return
        val rxBuf = ByteArray(256)
        val rxSb = StringBuilder()

        // Flush any stale bytes
        c.bulkTransfer(inE, rxBuf, rxBuf.size, 30)

        var lastPollNs = 0L
        var curFw = ""
        var curVbus = false
        var curHid = false
        var lastRtt = 0f

        fun sendAndRead(line: String, timeoutMs: Int = 120): String? {
            val payload = (line + "\n").toByteArray(StandardCharsets.UTF_8)
            val t0 = System.nanoTime()
            val w = c.bulkTransfer(outE, payload, payload.size, timeoutMs)
            if (w <= 0) return null
            val deadline = System.nanoTime() + timeoutMs * 1_000_000L
            while (running.get() && System.nanoTime() < deadline) {
                val n = c.bulkTransfer(inE, rxBuf, rxBuf.size, 25)
                if (n > 0) {
                    rxSb.append(String(rxBuf, 0, n, StandardCharsets.UTF_8))
                    val nl = rxSb.indexOf("\n")
                    if (nl >= 0) {
                        val resp = rxSb.substring(0, nl).trim()
                        rxSb.delete(0, nl + 1)
                        lastRtt = (System.nanoTime() - t0) / 1_000_000f
                        return resp
                    }
                }
            }
            return null
        }

        // Initial ping + status handshake
        sendAndRead("{\"cmd\":\"ping\"}", 300)?.let { resp ->
            val m = Regex("\"fw\":\"([^\"]+)\"").find(resp)
            if (m != null) curFw = m.groupValues[1]
            Log.i(TAG, "Ping OK (${"%.2f".format(lastRtt)}ms): $resp")
        }

        while (running.get()) {
            var cmd = cmdQueue.poll()
            if (cmd == null) cmd = pendingMove.getAndSet(null)

            val now = System.nanoTime()
            if (cmd == null && (now - lastPollNs) >= 1_800_000_000L) {
                lastPollNs = now
                val resp = sendAndRead("{\"cmd\":\"status\"}", 250)
                if (resp != null) {
                    curVbus = resp.contains("\"vbus_b\":true")
                    curHid = resp.contains("\"hid_ready\":true")
                    updateStatus(StatusSnapshot(true, curVbus, curHid, lastRtt, curFw))
                } else {
                    Log.w(TAG, "Status poll timeout")
                }
                continue
            }

            if (cmd != null) {
                val resp = sendAndRead(cmd, 150)
                if (resp != null && cmd.contains("mouse_abs")) {
                    // Keep RTT fresh on live moves
                    status = status.copy(connected = true, rttMs = lastRtt)
                }
            } else {
                synchronized(wakeSignal) {
                    try { wakeSignal.wait(200) } catch (_: InterruptedException) {}
                }
            }
        }
    }
}
