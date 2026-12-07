package com.omnikvm.android

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.hardware.usb.UsbConstants
import android.hardware.usb.UsbDevice
import android.hardware.usb.UsbDeviceConnection
import android.hardware.usb.UsbEndpoint
import android.hardware.usb.UsbInterface
import android.hardware.usb.UsbManager
import android.hardware.usb.UsbRequest
import android.util.Log
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.atomic.AtomicBoolean

/**
 * Pure-Kotlin UVC 1.1 Bulk Video Engine for OmniKVM-One MS2130 (VID 0x345F / 0x534D, PID 0x2130).
 *
 * Key design choices verified against real MS2130 descriptors on Android 16 (USB 3.1 SuperSpeed):
 * - Claims ONLY Video Control (class 14, sub 1) and Video Streaming (class 14, sub 2) interfaces.
 *   Never claims Audio interfaces (class 1) so Android's kernel snd-usb-audio driver keeps
 *   feeding AudioRecord for 48kHz HDMI audio passthrough!
 * - Negotiates UVC 1.1 VS_PROBE / VS_COMMIT preferring lossless 1080p60 YUY2 on USB 3.0
 *   (and automatically falling back to MJPEG on USB 2.0 hubs/cables).
 * - Uses multi-queued direct-ByteBuffer UsbRequests on Bulk EP 0x83 with proper UVC bulk payload
 *   boundary tracking (matching Linux uvcvideo's uvc_video_decode_bulk).
 */
class UvcVideoEngine(
    private val onYuy2Frame: (data: ByteBuffer, width: Int, height: Int) -> Unit,
    private val onMjpegFrame: (bitmap: Bitmap) -> Unit,
    private val onStatsChanged: (VideoStats) -> Unit,
) {
    data class VideoStats(
        val streaming: Boolean = false,
        val width: Int = 0,
        val height: Int = 0,
        val fps: Float = 0f,
        val format: String = "",
        val statusText: String = "等待 MS2130 视频设备...",
    )

    data class StreamMode(
        val formatIndex: Int,
        val frameIndex: Int,
        val isMjpeg: Boolean,
        val width: Int,
        val height: Int,
        val frameInterval100ns: Int,
        val maxFrameSize: Int,
    ) {
        val targetFps: Int get() = if (frameInterval100ns > 0) (10_000_000 / frameInterval100ns) else 0
    }

    enum class ResolutionPreset(
        val shortLabel: String,
        val menuLabel: String,
        val width: Int,
        val height: Int,
    ) {
        P1080_16_9("1K 16:9", "1K 标准 · 1920×1080 @ 60fps (16:9)", 1920, 1080),
        P1200_TABLET("1K 平板", "1K 平板比例 · 1920×1200 @ 60fps (16:10)", 1920, 1200),
        P1440_16_9("2K 16:9", "2K 标准 · 2560×1440 @ 50fps (16:9)", 2560, 1440),
        P1600_TABLET("2K 平板", "2K 平板比例 · 2560×1600 @ 50fps (16:10)", 2560, 1600),
    }

    companion object {
        private const val TAG = "OmniKVM-UVC"
        val SUPPORTED_VIDS = setOf(0x345F, 0x534D)
        const val PID_MS2130 = 0x2130

        private const val USB_CLASS_VIDEO = 14
        private const val SUBCLASS_VC = 1
        private const val SUBCLASS_VS = 2

        private const val UVC_SET_CUR = 0x01
        private const val UVC_GET_CUR = 0x81
        private const val VS_PROBE_CONTROL = 0x0100
        private const val VS_COMMIT_CONTROL = 0x0200

        private const val QUEUE_DEPTH = 24
    }

    private val running = AtomicBoolean(false)
    private var conn: UsbDeviceConnection? = null
    private var vcIface: UsbInterface? = null
    private var vsIface: UsbInterface? = null
    private var epIn: UsbEndpoint? = null
    private var worker: Thread? = null
    private val activeRequests = ArrayList<UsbRequest>()

    @Volatile var stats = VideoStats()
        private set

    fun isStreaming(): Boolean = running.get() && conn != null

    fun start(
        usbManager: UsbManager,
        device: UsbDevice,
        preset: ResolutionPreset = ResolutionPreset.P1080_16_9,
    ): Boolean {
        stop()
        updateStats(VideoStats(statusText = "正在打开 MS2130..."))
        val c = usbManager.openDevice(device) ?: run {
            Log.e(TAG, "openDevice failed for MS2130")
            updateStats(VideoStats(statusText = "无法打开 MS2130 USB 设备"))
            return false
        }

        // Locate VC (class 14, sub 1) and VS (class 14, sub 2, alt 0) interfaces ONLY.
        var iVc: UsbInterface? = null
        var iVs: UsbInterface? = null
        var bulkIn: UsbEndpoint? = null
        for (i in 0 until device.interfaceCount) {
            val intf = device.getInterface(i)
            if (intf.interfaceClass != USB_CLASS_VIDEO) continue
            if (intf.interfaceSubclass == SUBCLASS_VC && iVc == null) {
                iVc = intf
            } else if (intf.interfaceSubclass == SUBCLASS_VS) {
                for (e in 0 until intf.endpointCount) {
                    val ep = intf.getEndpoint(e)
                    if (ep.direction == UsbConstants.USB_DIR_IN &&
                        ep.type == UsbConstants.USB_ENDPOINT_XFER_BULK
                    ) {
                        iVs = intf
                        bulkIn = ep
                        break
                    }
                }
            }
        }

        if (iVs == null || bulkIn == null) {
            Log.e(TAG, "No UVC Bulk VideoStreaming interface found on device ${device.deviceName}")
            c.close()
            updateStats(VideoStats(statusText = "未找到 UVC Bulk 视频端点"))
            return false
        }

        if (iVc != null) {
            val okVc = c.claimInterface(iVc, true)
            Log.i(TAG, "Claimed VC iface=${iVc.id}: $okVc")
        }
        if (!c.claimInterface(iVs, true)) {
            Log.e(TAG, "Failed to claim VS iface=${iVs.id}")
            if (iVc != null) c.releaseInterface(iVc)
            c.close()
            updateStats(VideoStats(statusText = "独占视频流接口失败"))
            return false
        }

        val isSuperSpeed = bulkIn.maxPacketSize >= 1024
        val modes = parseUvcModes(c.rawDescriptors)
        Log.i(TAG, "MS2130 Bulk EP=0x${bulkIn.address.toString(16)} maxPkt=${bulkIn.maxPacketSize} modes=${modes.size}")
        modes.forEach { m ->
            Log.i(TAG, "  mode fmt=${m.formatIndex}(${if (m.isMjpeg) "MJPEG" else "YUY2"}) frame=${m.frameIndex} ${m.width}x${m.height}@${m.targetFps}fps iv=${m.frameInterval100ns} maxSz=${m.maxFrameSize}")
        }

        val chosen = selectBestMode(modes, isSuperSpeed, preset)
        Log.i(TAG, "Selected mode: ${if (chosen.isMjpeg) "MJPEG" else "YUY2"} ${chosen.width}x${chosen.height}@${chosen.targetFps}fps (fmt=${chosen.formatIndex}, frame=${chosen.frameIndex}, iv=${chosen.frameInterval100ns})")

        // Clear any leftover HALT on Bulk IN before committing
        c.controlTransfer(0x02, 0x01, 0, bulkIn.address, null, 0, 200)

        val negotiated = negotiateProbeCommit(c, iVs.id, chosen)
        if (negotiated == null) {
            Log.e(TAG, "UVC PROBE/COMMIT failed")
            c.releaseInterface(iVs)
            if (iVc != null) c.releaseInterface(iVc)
            c.close()
            updateStats(VideoStats(statusText = "UVC 协议协商失败"))
            return false
        }

        conn = c
        vcIface = iVc
        vsIface = iVs
        epIn = bulkIn
        running.set(true)

        val fmtName = if (chosen.isMjpeg) "MJPEG" else "YUY2"
        updateStats(
            VideoStats(
                streaming = true,
                width = chosen.width,
                height = chosen.height,
                fps = 0f,
                format = fmtName,
                statusText = "${chosen.width}×${chosen.height} $fmtName 启动中...",
            )
        )

        worker = Thread({
            streamLoop(c, bulkIn, chosen, negotiated.maxFrameSize, negotiated.maxPayloadSize)
        }, "OmniKVM-UVC-Bulk").apply {
            priority = Thread.MAX_PRIORITY
            start()
        }
        return true
    }

    fun stop() {
        running.set(false)
        synchronized(activeRequests) {
            for (req in activeRequests) {
                try { req.cancel() } catch (_: Throwable) {}
            }
        }
        worker?.let {
            try { it.join(800) } catch (_: InterruptedException) {}
        }
        worker = null
        synchronized(activeRequests) {
            for (req in activeRequests) {
                try { req.close() } catch (_: Throwable) {}
            }
            activeRequests.clear()
        }
        try {
            epIn?.let { ep ->
                conn?.controlTransfer(0x02, 0x01, 0, ep.address, null, 0, 150)
            }
            vsIface?.let { conn?.releaseInterface(it) }
            vcIface?.let { conn?.releaseInterface(it) }
            conn?.close()
        } catch (_: Throwable) {}
        conn = null
        vcIface = null
        vsIface = null
        epIn = null
        updateStats(VideoStats(streaming = false, statusText = "视频未连接"))
    }

    private fun updateStats(s: VideoStats) {
        stats = s
        onStatsChanged(s)
    }

    private data class NegotiatedParams(val maxFrameSize: Int, val maxPayloadSize: Int)

    private fun negotiateProbeCommit(
        c: UsbDeviceConnection,
        vsIfaceId: Int,
        mode: StreamMode,
    ): NegotiatedParams? {
        // Try UVC 1.1 (34 bytes) first, then UVC 1.0 (26 bytes)
        for (ctrlLen in intArrayOf(34, 26)) {
            val probe = ByteArray(ctrlLen)
            val bb = ByteBuffer.wrap(probe).order(ByteOrder.LITTLE_ENDIAN)
            bb.putShort(0, 0x0001.toShort()) // bmHint = keep dwFrameInterval
            bb.put(2, mode.formatIndex.toByte())
            bb.put(3, mode.frameIndex.toByte())
            bb.putInt(4, mode.frameInterval100ns)

            val rSet = c.controlTransfer(0x21, UVC_SET_CUR, VS_PROBE_CONTROL, vsIfaceId, probe, ctrlLen, 500)
            Log.i(TAG, "VS_PROBE SET_CUR($ctrlLen) rc=$rSet")
            if (rSet < 0) continue

            val reply = ByteArray(ctrlLen)
            val rGet = c.controlTransfer(0xA1, UVC_GET_CUR, VS_PROBE_CONTROL, vsIfaceId, reply, ctrlLen, 500)
            Log.i(TAG, "VS_PROBE GET_CUR($ctrlLen) rc=$rGet")
            val commitBuf = if (rGet >= 26) reply else probe

            val rCommit = c.controlTransfer(0x21, UVC_SET_CUR, VS_COMMIT_CONTROL, vsIfaceId, commitBuf, ctrlLen, 500)
            Log.i(TAG, "VS_COMMIT SET_CUR($ctrlLen) rc=$rCommit")
            if (rCommit < 0) continue

            val rbb = ByteBuffer.wrap(commitBuf).order(ByteOrder.LITTLE_ENDIAN)
            val negFmt = rbb.get(2).toInt() and 0xFF
            val negFrame = rbb.get(3).toInt() and 0xFF
            val negIv = rbb.getInt(4)
            val negMaxFrame = rbb.getInt(18)
            val negMaxPayload = rbb.getInt(22)
            Log.i(
                TAG,
                "Negotiated: fmt=$negFmt frame=$negFrame iv=$negIv maxFrame=$negMaxFrame maxPayload=$negMaxPayload"
            )
            val fallbackFrame = if (mode.isMjpeg) 1024 * 1024 else mode.width * mode.height * 2
            val finalFrame = if (negMaxFrame > 0) negMaxFrame else fallbackFrame
            val finalPayload = if (negMaxPayload > 0) negMaxPayload else finalFrame
            return NegotiatedParams(finalFrame, finalPayload)
        }
        return null
    }

    private fun streamLoop(
        c: UsbDeviceConnection,
        ep: UsbEndpoint,
        mode: StreamMode,
        maxFrameSize: Int,
        maxPayloadSize: Int,
    ) {
        val expectedYuy2Bytes = mode.width * mode.height * 2
        val frameCap = maxOf(maxFrameSize, expectedYuy2Bytes, 2 * 1024 * 1024) + 65536
        val frameBuf = ByteBuffer.allocateDirect(frameCap)
        var framePos = 0

        // Choose URB buffer size:
        // Pick a power-of-two / multiple of maxPacketSize that Android usbfs accepts cleanly.
        // Start with 16384 bytes (universally supported by Android libusbhost/usbfs without splitting).
        // If maxPayloadSize is a clean small value <= 16384 and multiple of maxPacketSize, match it!
        val pkt = ep.maxPacketSize.coerceAtLeast(512)
        val preferredUrb = when {
            maxPayloadSize in pkt..65536 && (maxPayloadSize % pkt == 0) -> maxPayloadSize
            maxPayloadSize > 16384 && (maxPayloadSize % 16384 == 0) -> 16384
            else -> 16384
        }
        val urbCandidates = if (preferredUrb != 16384) intArrayOf(preferredUrb, 16384) else intArrayOf(16384)
        var urbSize = 16384

        // Create & queue multiple direct UsbRequests so USB3 xHCI pipe stays 100% saturated (up to 400+ MB/s for 2K!)
        val reqs = ArrayList<UsbRequest>(QUEUE_DEPTH)
        val bufs = ArrayList<ByteBuffer>(QUEUE_DEPTH)
        var useAsyncRequests = false
        for (candSize in urbCandidates) {
            reqs.clear()
            bufs.clear()
            var okAll = true
            for (i in 0 until QUEUE_DEPTH) {
                val req = UsbRequest()
                if (!req.initialize(c, ep)) {
                    okAll = false
                    break
                }
                val buf = ByteBuffer.allocateDirect(candSize)
                req.clientData = buf
                if (!req.queue(buf)) {
                    req.close()
                    okAll = false
                    break
                }
                reqs.add(req)
                bufs.add(buf)
            }
            if (okAll) {
                urbSize = candSize
                useAsyncRequests = true
                break
            } else {
                for (r in reqs) {
                    try { r.cancel(); r.close() } catch (_: Throwable) {}
                }
                Log.w(TAG, "UsbRequest.queue failed for candSize=$candSize, trying fallback...")
            }
        }
        Log.i(TAG, "Starting bulk stream: urbSize=$urbSize depth=$QUEUE_DEPTH maxPayload=$maxPayloadSize expectedYuy2=$expectedYuy2Bytes")

        if (!useAsyncRequests) {
            streamLoopSyncFallback(c, ep, mode, frameBuf, expectedYuy2Bytes, maxPayloadSize, 16384)
            return
        }

        synchronized(activeRequests) {
            activeRequests.clear()
            activeRequests.addAll(reqs)
        }

        var payloadBytes = 0
        var payloadHasEof = false
        var payloadHasErr = false
        var lastFid = -1
        var synced = false

        var fpsFrames = 0
        var totalFrames = 0L
        var totalUrbs = 0L
        var fpsWindowStartNs = System.nanoTime()
        val fmtName = if (mode.isMjpeg) "MJPEG" else "YUY2"

        fun emitFrame() {
            if (framePos <= 0) return
            if (mode.isMjpeg) {
                if (framePos >= 128) {
                    val bytes = ByteArray(framePos)
                    frameBuf.position(0)
                    frameBuf.limit(framePos)
                    frameBuf.get(bytes)
                    frameBuf.clear()
                    val bmp = BitmapFactory.decodeByteArray(bytes, 0, bytes.size)
                    if (bmp != null) {
                        onMjpegFrame(bmp)
                        fpsFrames++
                        totalFrames++
                    }
                }
            } else {
                // Accept full YUY2 frames (allow slight tolerance in case trailing bytes exist)
                if (framePos >= expectedYuy2Bytes) {
                    frameBuf.position(0)
                    frameBuf.limit(expectedYuy2Bytes)
                    onYuy2Frame(frameBuf, mode.width, mode.height)
                    frameBuf.clear()
                    fpsFrames++
                    totalFrames++
                    if (totalFrames == 1L) {
                        Log.i(TAG, "FIRST YUY2 FRAME DELIVERED! bytes=$framePos (${mode.width}x${mode.height})")
                    }
                }
            }
            framePos = 0

            val now = System.nanoTime()
            val dt = now - fpsWindowStartNs
            if (dt >= 1_000_000_000L) {
                val fps = fpsFrames * 1_000_000_000f / dt
                fpsFrames = 0
                fpsWindowStartNs = now
                updateStats(
                    VideoStats(
                        streaming = true,
                        width = mode.width,
                        height = mode.height,
                        fps = fps,
                        format = fmtName,
                        statusText = "${mode.width}×${mode.height} ${"%.1f".format(fps)}fps $fmtName",
                    )
                )
            }
        }

        while (running.get()) {
            val doneReq = try {
                c.requestWait()
            } catch (t: Throwable) {
                if (running.get()) Log.e(TAG, "requestWait threw: ${t.message}")
                break
            }
            if (doneReq == null) {
                if (running.get()) Log.w(TAG, "requestWait returned null")
                break
            }
            if (!running.get()) break

            val buf = doneReq.clientData as ByteBuffer
            val len = buf.position()
            totalUrbs++

            if (totalUrbs <= 8) {
                val h0 = if (len > 0) buf.get(0).toInt() and 0xFF else -1
                val h1 = if (len > 1) buf.get(1).toInt() and 0xFF else -1
                Log.i(TAG, "URB#$totalUrbs len=$len b0=0x${h0.toString(16)} b1=0x${h1.toString(16)} payloadBytes=$payloadBytes framePos=$framePos")
            }

            if (len > 0) {
                var dataOff = 0
                if (payloadBytes == 0) {
                    // Start of a UVC bulk payload: inspect header
                    val hdrLen = buf.get(0).toInt() and 0xFF
                    val bmInfo = if (len > 1) buf.get(1).toInt() and 0xFF else 0
                    val validHeader = hdrLen in 2..12 && hdrLen <= len && ((bmInfo and 0x80) != 0)
                    if (validHeader) {
                        synced = true
                        val fid = bmInfo and 0x01
                        payloadHasEof = (bmInfo and 0x02) != 0
                        payloadHasErr = (bmInfo and 0x40) != 0
                        if (lastFid != -1 && fid != lastFid) {
                            emitFrame()
                        }
                        lastFid = fid
                        dataOff = hdrLen
                    } else if (!synced) {
                        // Still mid-payload from before stream synced; wait for short packet
                        dataOff = len
                    }
                }

                val copyLen = len - dataOff
                if (synced && !payloadHasErr && copyLen > 0) {
                    val room = frameCap - framePos
                    val toCopy = copyLen.coerceAtMost(room)
                    if (toCopy > 0) {
                        buf.limit(dataOff + toCopy)
                        buf.position(dataOff)
                        frameBuf.limit(frameCap)
                        frameBuf.position(framePos)
                        frameBuf.put(buf)
                        framePos += toCopy
                    }
                }

                payloadBytes += len
                val shortPacket = len < urbSize
                val hitPayloadCap = maxPayloadSize > 0 && payloadBytes >= maxPayloadSize
                if (shortPacket || hitPayloadCap) {
                    payloadBytes = 0
                    if (synced && !payloadHasErr && (payloadHasEof || (!mode.isMjpeg && framePos >= expectedYuy2Bytes))) {
                        emitFrame()
                    } else if (payloadHasErr) {
                        framePos = 0
                    }
                    payloadHasEof = false
                    payloadHasErr = false
                }
            } else {
                // Zero-length packet (ZLP) explicitly terminates current bulk payload!
                if (payloadBytes > 0) {
                    payloadBytes = 0
                    if (synced && !payloadHasErr && (payloadHasEof || (!mode.isMjpeg && framePos >= expectedYuy2Bytes))) {
                        emitFrame()
                    }
                    payloadHasEof = false
                    payloadHasErr = false
                }
            }

            // Immediately re-queue this request
            buf.clear()
            if (running.get() && !doneReq.queue(buf)) {
                Log.w(TAG, "Failed to re-queue UsbRequest")
                break
            }
        }
        Log.i(TAG, "Stream loop exited (totalFrames=$totalFrames, totalUrbs=$totalUrbs)")
    }

    private fun streamLoopSyncFallback(
        c: UsbDeviceConnection,
        ep: UsbEndpoint,
        mode: StreamMode,
        frameBuf: ByteBuffer,
        expectedYuy2Bytes: Int,
        maxPayloadSize: Int,
        urbSize: Int,
    ) {
        Log.i(TAG, "Running synchronous bulkTransfer fallback (urbSize=$urbSize)")
        val tmp = ByteArray(urbSize)
        var framePos = 0
        var payloadBytes = 0
        var payloadHasEof = false
        var lastFid = -1
        var fpsFrames = 0
        var fpsWindowStartNs = System.nanoTime()
        val fmtName = if (mode.isMjpeg) "MJPEG" else "YUY2"

        while (running.get()) {
            val len = c.bulkTransfer(ep, tmp, tmp.size, 200)
            if (len < 0) continue
            if (len == 0) {
                payloadBytes = 0
                if (payloadHasEof && framePos >= expectedYuy2Bytes) {
                    frameBuf.position(0)
                    frameBuf.limit(expectedYuy2Bytes)
                    onYuy2Frame(frameBuf, mode.width, mode.height)
                    frameBuf.clear()
                    fpsFrames++
                    framePos = 0
                }
                continue
            }
            var off = 0
            if (payloadBytes == 0) {
                val hdrLen = tmp[0].toInt() and 0xFF
                val bmInfo = if (len > 1) tmp[1].toInt() and 0xFF else 0
                if (hdrLen in 2..12 && hdrLen <= len && ((bmInfo and 0x80) != 0)) {
                    val fid = bmInfo and 0x01
                    payloadHasEof = (bmInfo and 0x02) != 0
                    if (lastFid != -1 && fid != lastFid && framePos >= expectedYuy2Bytes) {
                        frameBuf.position(0)
                        frameBuf.limit(expectedYuy2Bytes)
                        onYuy2Frame(frameBuf, mode.width, mode.height)
                        frameBuf.clear()
                        fpsFrames++
                        framePos = 0
                    }
                    lastFid = fid
                    off = hdrLen
                }
            }
            val n = len - off
            if (n > 0 && framePos + n <= frameBuf.capacity()) {
                frameBuf.position(framePos)
                frameBuf.put(tmp, off, n)
                framePos += n
            }
            payloadBytes += len
            if (len < urbSize || (maxPayloadSize > 0 && payloadBytes >= maxPayloadSize)) {
                payloadBytes = 0
                if ((payloadHasEof || framePos >= expectedYuy2Bytes) && framePos > 0) {
                    if (mode.isMjpeg) {
                        val bytes = ByteArray(framePos)
                        frameBuf.position(0); frameBuf.limit(framePos); frameBuf.get(bytes); frameBuf.clear()
                        BitmapFactory.decodeByteArray(bytes, 0, bytes.size)?.let { onMjpegFrame(it); fpsFrames++ }
                    } else if (framePos >= expectedYuy2Bytes) {
                        frameBuf.position(0); frameBuf.limit(expectedYuy2Bytes)
                        onYuy2Frame(frameBuf, mode.width, mode.height)
                        frameBuf.clear()
                        fpsFrames++
                    }
                    framePos = 0
                }
                payloadHasEof = false
            }

            val now = System.nanoTime()
            if (now - fpsWindowStartNs >= 1_000_000_000L) {
                val fps = fpsFrames * 1_000_000_000f / (now - fpsWindowStartNs)
                fpsFrames = 0
                fpsWindowStartNs = now
                updateStats(VideoStats(true, mode.width, mode.height, fps, fmtName, "${mode.width}×${mode.height} ${"%.1f".format(fps)}fps $fmtName"))
            }
        }
    }

    private fun selectBestMode(
        modes: List<StreamMode>,
        isSuperSpeed: Boolean,
        preset: ResolutionPreset,
    ): StreamMode {
        if (modes.isEmpty()) {
            return StreamMode(2, 8, false, preset.width, preset.height, 166666, preset.width * preset.height * 2)
        }
        // Cap strictly to 1K / 2K (exclude 4K 3840x2160 @ 18fps)
        val capped = modes.filter { it.width <= 2560 && it.height <= 1600 }.ifEmpty { modes }
        val yuy2 = capped.filter { !it.isMjpeg }
        val mjpeg = capped.filter { it.isMjpeg }

        if (isSuperSpeed && yuy2.isNotEmpty()) {
            // 1. Exact requested 1K/2K/tablet-aspect preset in lossless YUY2 at fastest fps
            yuy2.filter { it.width == preset.width && it.height == preset.height }
                .minByOrNull { it.frameInterval100ns }
                ?.let { return it }
            // 2. Fallback to 1920x1080@60 YUY2
            yuy2.filter { it.width == 1920 && it.height == 1080 }
                .minByOrNull { it.frameInterval100ns }
                ?.let { return it }
            return yuy2.sortedWith(
                compareByDescending<StreamMode> { it.width * it.height }.thenBy { it.frameInterval100ns }
            ).first()
        }
        // On USB 2.0 prefer MJPEG matching preset (or 1080p/720p) for smooth fps
        if (mjpeg.isNotEmpty()) {
            mjpeg.filter { it.width == preset.width && it.height == preset.height }
                .minByOrNull { it.frameInterval100ns }
                ?.let { return it }
            mjpeg.filter { it.width == 1920 && it.height == 1080 }
                .minByOrNull { it.frameInterval100ns }
                ?.let { return it }
            return mjpeg.sortedWith(
                compareByDescending<StreamMode> { it.width * it.height }.thenBy { it.frameInterval100ns }
            ).first()
        }
        return capped.first()
    }

    private fun parseUvcModes(raw: ByteArray?): List<StreamMode> {
        if (raw == null || raw.isEmpty()) return emptyList()
        val result = ArrayList<StreamMode>()
        var inVs = false
        var curFmtIdx = 0
        var curIsMjpeg = false
        var curIsYuy2 = false

        var pos = 0
        while (pos + 2 <= raw.size) {
            val len = raw[pos].toInt() and 0xFF
            if (len < 2 || pos + len > raw.size) break
            val type = raw[pos + 1].toInt() and 0xFF

            if (type == 0x04 && len >= 9) { // INTERFACE descriptor
                val cls = raw[pos + 5].toInt() and 0xFF
                val sub = raw[pos + 6].toInt() and 0xFF
                inVs = (cls == USB_CLASS_VIDEO && sub == SUBCLASS_VS)
            } else if (inVs && type == 0x24 && len >= 4) { // CS_INTERFACE inside VS
                val subType = raw[pos + 2].toInt() and 0xFF
                when (subType) {
                    0x04 -> { // VS_FORMAT_UNCOMPRESSED
                        if (len >= 21) {
                            curFmtIdx = raw[pos + 3].toInt() and 0xFF
                            curIsMjpeg = false
                            // Check YUY2 FourCC ('Y','U','Y','2' = 59 55 59 32)
                            curIsYuy2 = (raw[pos + 5].toInt() == 0x59 &&
                                raw[pos + 6].toInt() == 0x55 &&
                                raw[pos + 7].toInt() == 0x59 &&
                                raw[pos + 8].toInt() == 0x32)
                        }
                    }
                    0x06 -> { // VS_FORMAT_MJPEG
                        curFmtIdx = raw[pos + 3].toInt() and 0xFF
                        curIsMjpeg = true
                        curIsYuy2 = false
                    }
                    0x05, 0x07 -> { // VS_FRAME_UNCOMPRESSED / VS_FRAME_MJPEG
                        if (len >= 26 && (curIsMjpeg || curIsYuy2)) {
                            val frameIdx = raw[pos + 3].toInt() and 0xFF
                            val w = u16(raw, pos + 5)
                            val h = u16(raw, pos + 7)
                            val maxSz = u32(raw, pos + 17)
                            val defIv = u32(raw, pos + 21)
                            val ivType = raw[pos + 25].toInt() and 0xFF
                            var bestIv = defIv
                            if (ivType > 0) {
                                // Discrete intervals: pick fastest interval (>= 166666 i.e. <= 60fps)
                                var fastest = Int.MAX_VALUE
                                for (k in 0 until ivType) {
                                    val o = pos + 26 + k * 4
                                    if (o + 4 <= pos + len) {
                                        val iv = u32(raw, o)
                                        if (iv in 160000 until fastest) fastest = iv
                                    }
                                }
                                if (fastest != Int.MAX_VALUE) bestIv = fastest
                            }
                            result.add(StreamMode(curFmtIdx, frameIdx, curIsMjpeg, w, h, bestIv, maxSz))
                        }
                    }
                }
            }
            pos += len
        }
        return result
    }

    private fun u16(a: ByteArray, o: Int): Int =
        (a[o].toInt() and 0xFF) or ((a[o + 1].toInt() and 0xFF) shl 8)

    private fun u32(a: ByteArray, o: Int): Int =
        (a[o].toInt() and 0xFF) or
            ((a[o + 1].toInt() and 0xFF) shl 8) or
            ((a[o + 2].toInt() and 0xFF) shl 16) or
            ((a[o + 3].toInt() and 0xFF) shl 24)
}
