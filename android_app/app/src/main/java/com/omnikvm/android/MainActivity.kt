package com.omnikvm.android

import android.Manifest
import android.annotation.SuppressLint
import android.app.AlertDialog
import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.hardware.usb.UsbDevice
import android.hardware.usb.UsbManager
import android.opengl.GLSurfaceView
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.text.InputType
import android.util.Log
import android.util.TypedValue
import android.view.Gravity
import android.view.HapticFeedbackConstants
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.PointerIcon
import android.view.View
import android.view.WindowManager
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.HorizontalScrollView
import android.widget.LinearLayout
import android.widget.PopupMenu
import android.widget.TextView
import android.widget.Toast
import androidx.activity.OnBackPressedCallback
import androidx.appcompat.app.AppCompatActivity
import androidx.core.app.ActivityCompat
import androidx.core.content.ContextCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import java.util.ArrayDeque
import kotlin.math.abs
import kotlin.math.hypot

/**
 * OmniKVM-One Android Tablet Client — full feature parity with Windows OmniKVMNative.exe:
 *  - Direct 1080p60 YUY2 UVC Bulk video over USB 3.1 + OpenGL ES 3.0 BT.709 GPU shader
 *  - Zero-dependency CH32V203C8T6 CDC-ACM USB HID keyboard/mouse/ATX controller
 *  - 48kHz USB HDMI audio passthrough
 *  - Direct 1:1 Touch + Trackpad mode (with crisp virtual cursor) + full external Mouse & Keyboard
 *  - Floating dark PC Virtual Keyboard + Hardware ASCII Text Injector + ATX Power Menu
 */
class MainActivity : AppCompatActivity() {

    companion object {
        private const val TAG = "OmniKVM-App"
        private const val ACTION_USB_PERMISSION = "com.omnikvm.android.USB_PERMISSION"
        private const val PREFS_NAME = "omnikvm_prefs"
        private const val KEY_RES_PRESET = "res_preset"
        private const val KEY_SCALE_MODE = "scale_mode"
        private const val REQ_RECORD_AUDIO = 1001
        private const val REQ_CAMERA = 1002
    }

    private lateinit var usbManager: UsbManager
    private lateinit var glView: GLSurfaceView
    private lateinit var renderer: KvmGlRenderer
    private lateinit var touchOverlay: KvmInputOverlayView
    private lateinit var hid: Ch32HidController
    private lateinit var uvc: UvcVideoEngine
    private lateinit var audio: UsbAudioEngine

    private lateinit var topBar: LinearLayout
    private lateinit var collapsedPill: TextView
    private lateinit var statusDot: View
    private lateinit var statusText: TextView
    private lateinit var btnTouchMode: TextView
    private lateinit var btnResPreset: TextView
    private lateinit var btnScaleMode: TextView
    private lateinit var btnCaptureMouse: TextView
    private lateinit var btnAudio: TextView
    private lateinit var btnKeyboard: TextView
    private lateinit var standbyCard: LinearLayout
    private lateinit var standbyDetail: TextView
    private lateinit var vkbd: VirtualKeyboardView
    private lateinit var invisiblePointerIcon: PointerIcon
    private lateinit var arrowPointerIcon: PointerIcon

    private val mainHandler = Handler(Looper.getMainLooper())
    private val pendingPermQueue = ArrayDeque<UsbDevice>()
    private var requestingPermDevice: UsbDevice? = null

    private var trackpadMode = false
    private var cursorNormX = 0.5f
    private var cursorNormY = 0.5f
    private var currentMouseButtons = 0
    private var firstFrameReceived = false
    private var dialogOpen = false

    private var videoDevice: UsbDevice? = null
    private var hidDevice: UsbDevice? = null
    private var currentPreset: UvcVideoEngine.ResolutionPreset = UvcVideoEngine.ResolutionPreset.P1080_16_9

    private fun dp(v: Float): Int =
        TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, resources.displayMetrics).toInt()

    private val usbReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            val device: UsbDevice? = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                intent.getParcelableExtra(UsbManager.EXTRA_DEVICE, UsbDevice::class.java)
            } else {
                @Suppress("DEPRECATION")
                intent.getParcelableExtra(UsbManager.EXTRA_DEVICE)
            }

            when (intent.action) {
                ACTION_USB_PERMISSION -> {
                    val granted = intent.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false)
                    Log.i(TAG, "USB permission result for ${device?.deviceName} (${device?.vendorId}:${device?.productId}): granted=$granted")
                    requestingPermDevice = null
                    if (granted && device != null) {
                        connectDeviceIfKnown(device)
                    } else if (device != null) {
                        Toast.makeText(this@MainActivity, "未授予 USB 权限: ${device.productName ?: device.deviceName}", Toast.LENGTH_SHORT).show()
                    }
                    processNextPermissionRequest()
                    refreshTelemetryUi()
                }
                UsbManager.ACTION_USB_DEVICE_ATTACHED -> {
                    Log.i(TAG, "USB attached: ${device?.productName} (${device?.vendorId}:${device?.productId})")
                    scanAndConnectUsbDevices()
                }
                UsbManager.ACTION_USB_DEVICE_DETACHED -> {
                    Log.i(TAG, "USB detached: ${device?.productName}")
                    if (device != null) {
                        if (device.deviceId == videoDevice?.deviceId) {
                            videoDevice = null
                            uvc.stop()
                            audio.stop()
                            firstFrameReceived = false
                            renderer.clearToStandby()
                            glView.requestRender()
                            updateAudioButton()
                        }
                        if (device.deviceId == hidDevice?.deviceId) {
                            hidDevice = null
                            hid.stop()
                        }
                        refreshTelemetryUi()
                    }
                }
            }
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            window.attributes.layoutInDisplayCutoutMode =
                WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
        }
        enableImmersiveFullscreen()

        usbManager = getSystemService(Context.USB_SERVICE) as UsbManager
        audio = UsbAudioEngine(this)

        hid = Ch32HidController { _ ->
            mainHandler.post { refreshTelemetryUi() }
        }

        renderer = KvmGlRenderer()
        loadSavedDisplayPrefs()
        uvc = UvcVideoEngine(
            onYuy2Frame = { buf, w, h ->
                renderer.submitYuy2Frame(buf, w, h)
                glView.requestRender()
                if (!firstFrameReceived) {
                    firstFrameReceived = true
                    mainHandler.post {
                        standbyCard.visibility = View.GONE
                        refreshTelemetryUi()
                    }
                }
            },
            onMjpegFrame = { bmp ->
                renderer.submitMjpegBitmap(bmp)
                glView.requestRender()
                if (!firstFrameReceived) {
                    firstFrameReceived = true
                    mainHandler.post {
                        standbyCard.visibility = View.GONE
                        refreshTelemetryUi()
                    }
                }
            },
            onStatsChanged = { _ ->
                mainHandler.post { refreshTelemetryUi() }
            },
        )

        buildContentView()
        registerUsbReceiver()

        // Prevent accidental Back press (including external mouse right-click fallback) from closing KVM
        onBackPressedDispatcher.addCallback(this, object : OnBackPressedCallback(true) {
            override fun handleOnBackPressed() {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O && touchOverlay.hasPointerCapture()) {
                    touchOverlay.releasePointerCapture()
                    updateCaptureButton()
                } else if (vkbd.visibility == View.VISIBLE) {
                    vkbd.visibility = View.GONE
                    updateKeyboardButton()
                } else {
                    hid.postKeyTap(0x29) // Send Esc to target PC instead!
                }
            }
        })

        scanAndConnectUsbDevices()
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        scanAndConnectUsbDevices()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) enableImmersiveFullscreen()
    }

    override fun onResume() {
        super.onResume()
        glView.onResume()
        enableImmersiveFullscreen()
        if (requestingPermDevice == null && (!uvc.isStreaming() || !hid.isConnected())) {
            scanAndConnectUsbDevices()
        }
    }

    override fun onPause() {
        super.onPause()
        glView.onPause()
    }

    override fun onDestroy() {
        super.onDestroy()
        try { unregisterReceiver(usbReceiver) } catch (_: Throwable) {}
        audio.stop()
        uvc.stop()
        hid.stop()
    }

    private fun enableImmersiveFullscreen() {
        WindowCompat.setDecorFitsSystemWindows(window, false)
        val controller = WindowInsetsControllerCompat(window, window.decorView)
        controller.hide(WindowInsetsCompat.Type.systemBars())
        controller.systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
    }

    private fun registerUsbReceiver() {
        val filter = IntentFilter().apply {
            addAction(ACTION_USB_PERMISSION)
            addAction(UsbManager.ACTION_USB_DEVICE_ATTACHED)
            addAction(UsbManager.ACTION_USB_DEVICE_DETACHED)
        }
        ContextCompat.registerReceiver(this, usbReceiver, filter, ContextCompat.RECEIVER_NOT_EXPORTED)
    }

    private fun buildContentView() {
        // 2x2 transparent bitmap PointerIcon hides Android's local cursor on EVERY OEM ROM
        // (including Lenovo ZUI where TYPE_NULL may fall back to the default arrow!)
        val emptyBmp = Bitmap.createBitmap(2, 2, Bitmap.Config.ARGB_8888)
        invisiblePointerIcon = PointerIcon.create(emptyBmp, 0f, 0f)
        arrowPointerIcon = PointerIcon.getSystemIcon(this, PointerIcon.TYPE_ARROW)

        val root = FrameLayout(this).apply {
            setBackgroundColor(Color.parseColor("#0A0D12"))
        }

        // 1. Fullscreen OpenGL ES 3.0 Video Surface
        glView = GLSurfaceView(this).apply {
            setEGLContextClientVersion(3)
            setRenderer(renderer)
            renderMode = GLSurfaceView.RENDERMODE_WHEN_DIRTY
            pointerIcon = invisiblePointerIcon
        }
        root.addView(glView, FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT,
            FrameLayout.LayoutParams.MATCH_PARENT,
        ))

        // 2. Touch + External Mouse + Trackpad Cursor Overlay (hides local OS mouse cursor!)
        touchOverlay = KvmInputOverlayView(this).apply {
            isFocusable = true
            isFocusableInTouchMode = true
            pointerIcon = invisiblePointerIcon
        }
        root.addView(touchOverlay, FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT,
            FrameLayout.LayoutParams.MATCH_PARENT,
        ))

        // 3. Standby Status Card (auto-hides on first video frame)
        standbyCard = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_HORIZONTAL
            val p = dp(24f)
            setPadding(p, p, p, p)
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#E6111827"))
                cornerRadius = dp(16f).toFloat()
                setStroke(dp(1f), Color.parseColor("#334155"))
            }
        }
        val titleTv = TextView(this).apply {
            text = "OmniKVM-One"
            setTextColor(Color.parseColor("#F8FAFC"))
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 22f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            gravity = Gravity.CENTER
        }
        standbyDetail = TextView(this).apply {
            text = "正在扫描 USB-C 设备..."
            setTextColor(Color.parseColor("#94A3B8"))
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f)
            gravity = Gravity.CENTER
            setPadding(0, dp(10f), 0, dp(16f))
        }
        val btnConnect = makeToolbarButton("授权并连接 USB", accent = true) {
            scanAndConnectUsbDevices(forceReset = true)
        }
        standbyCard.addView(titleTv)
        standbyCard.addView(standbyDetail)
        standbyCard.addView(btnConnect)
        root.addView(
            standbyCard,
            FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.CENTER,
            ),
        )

        // 4. Collapsible Dark Obsidian Top Toolbar
        topBar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(12f), dp(6f), dp(12f), dp(6f))
            pointerIcon = arrowPointerIcon
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#D90F172A"))
                cornerRadius = dp(12f).toFloat()
                setStroke(dp(1f), Color.parseColor("#334155"))
            }
        }

        statusDot = View(this).apply {
            background = GradientDrawable().apply {
                shape = GradientDrawable.OVAL
                setColor(Color.parseColor("#F59E0B"))
            }
            layoutParams = LinearLayout.LayoutParams(dp(9f), dp(9f)).apply {
                marginEnd = dp(8f)
            }
        }
        statusText = TextView(this).apply {
            text = "OmniKVM · 初始化..."
            setTextColor(Color.parseColor("#E2E8F0"))
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
            typeface = Typeface.MONOSPACE
            setPadding(0, 0, dp(12f), 0)
        }
        topBar.addView(statusDot)
        topBar.addView(statusText)

        btnTouchMode = makeToolbarButton("直点模式") {
            trackpadMode = !trackpadMode
            btnTouchMode.text = if (trackpadMode) "触控板" else "直点模式"
            styleButton(btnTouchMode, active = trackpadMode)
            touchOverlay.invalidate()
            Toast.makeText(
                this,
                if (trackpadMode) "已切换为触控板模式（单指滑动/点击，双指右键/滚轮）" else "已切换为直点模式（指哪点哪，长按右键）",
                Toast.LENGTH_SHORT,
            ).show()
        }
        topBar.addView(btnTouchMode)

        btnResPreset = makeToolbarButton(currentPreset.shortLabel, accent = currentPreset.width >= 2560) { v ->
            showResolutionMenu(v)
        }
        topBar.addView(btnResPreset)

        btnScaleMode = makeToolbarButton(renderer.scaleMode.label, accent = renderer.scaleMode != KvmGlRenderer.ScaleMode.FIT) {
            val modes = KvmGlRenderer.ScaleMode.values()
            renderer.scaleMode = modes[(renderer.scaleMode.ordinal + 1) % modes.size]
            btnScaleMode.text = renderer.scaleMode.label
            styleButton(btnScaleMode, active = renderer.scaleMode != KvmGlRenderer.ScaleMode.FIT)
            saveDisplayPrefs()
            glView.requestRender()
            touchOverlay.invalidate()
        }
        topBar.addView(btnScaleMode)

        btnCaptureMouse = makeToolbarButton("锁鼠标") {
            togglePointerCapture()
        }
        topBar.addView(btnCaptureMouse)

        btnKeyboard = makeToolbarButton("软键盘") {
            vkbd.visibility = if (vkbd.visibility == View.VISIBLE) View.GONE else View.VISIBLE
            updateKeyboardButton()
        }
        topBar.addView(btnKeyboard)

        topBar.addView(makeToolbarButton("键入文本") { showTypeTextDialog() })

        btnAudio = makeToolbarButton("声音:关") { toggleAudio() }
        topBar.addView(btnAudio)

        topBar.addView(makeToolbarButton("释键") {
            vkbd.clearStickyModifiers()
            hid.postHidReset()
            Toast.makeText(this, "已释放所有卡键", Toast.LENGTH_SHORT).show()
        })

        val btnAtx = makeToolbarButton("ATX 电源", accent = true) { v -> showAtxMenu(v) }
        topBar.addView(btnAtx)

        topBar.addView(makeToolbarButton("重连") {
            scanAndConnectUsbDevices(forceReset = true)
        })

        topBar.addView(makeToolbarButton("▴") {
            topBar.visibility = View.GONE
            collapsedPill.visibility = View.VISIBLE
        })

        val barScroll = HorizontalScrollView(this).apply {
            isHorizontalScrollBarEnabled = false
            addView(topBar)
        }
        root.addView(
            barScroll,
            FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.TOP or Gravity.CENTER_HORIZONTAL,
            ).apply {
                topMargin = dp(8f)
            },
        )

        // 5. Collapsed Mini Corner Pill
        collapsedPill = TextView(this).apply {
            text = "OmniKVM ▾"
            pointerIcon = arrowPointerIcon
            setTextColor(Color.parseColor("#CBD5E1"))
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            setPadding(dp(12f), dp(5f), dp(12f), dp(5f))
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#B30F172A"))
                cornerRadius = dp(16f).toFloat()
                setStroke(dp(1f), Color.parseColor("#334155"))
            }
            visibility = View.GONE
            setOnClickListener {
                visibility = View.GONE
                topBar.visibility = View.VISIBLE
            }
        }
        root.addView(
            collapsedPill,
            FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.TOP or Gravity.END,
            ).apply {
                topMargin = dp(8f)
                marginEnd = dp(12f)
            },
        )

        // 6. Floating Dark PC Virtual Keyboard (bottom docked)
        vkbd = VirtualKeyboardView(this, hid) {
            vkbd.visibility = View.GONE
            updateKeyboardButton()
        }.apply {
            visibility = View.GONE
            pointerIcon = arrowPointerIcon
        }
        root.addView(
            vkbd,
            FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL,
            ).apply {
                val m = dp(14f)
                setMargins(m, 0, m, dp(10f))
            },
        )

        setContentView(root)
    }

    private fun makeToolbarButton(label: String, accent: Boolean = false, onClick: (View) -> Unit): TextView {
        return TextView(this).apply {
            text = label
            pointerIcon = arrowPointerIcon
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            setPadding(dp(10f), dp(5f), dp(10f), dp(5f))
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT,
            ).apply {
                marginStart = dp(6f)
            }
            styleButton(this, active = accent)
            setOnClickListener(onClick)
        }
    }

    private fun styleButton(tv: TextView, active: Boolean) {
        tv.setTextColor(if (active) Color.parseColor("#E0F2FE") else Color.parseColor("#CBD5E1"))
        tv.background = GradientDrawable().apply {
            cornerRadius = dp(7f).toFloat()
            setColor(if (active) Color.parseColor("#0284C7") else Color.parseColor("#1E293B"))
            setStroke(dp(1f), if (active) Color.parseColor("#38BDF8") else Color.parseColor("#334155"))
        }
    }

    private fun updateKeyboardButton() {
        styleButton(btnKeyboard, active = vkbd.visibility == View.VISIBLE)
    }

    private fun updateCaptureButton() {
        val captured = Build.VERSION.SDK_INT >= Build.VERSION_CODES.O && touchOverlay.hasPointerCapture()
        btnCaptureMouse.text = if (captured) "已锁鼠标" else "锁鼠标"
        styleButton(btnCaptureMouse, active = captured)
    }

    private fun togglePointerCapture() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) return
        if (touchOverlay.hasPointerCapture()) {
            touchOverlay.releasePointerCapture()
        } else {
            touchOverlay.requestFocus()
            touchOverlay.requestPointerCapture()
            Toast.makeText(this, "已锁定外接鼠标（双指点击或按返回键退出锁定）", Toast.LENGTH_SHORT).show()
        }
        mainHandler.postDelayed({ updateCaptureButton() }, 100)
    }

    private fun updateAudioButton() {
        val on = audio.isRunning()
        btnAudio.text = if (on) "声音:开" else "声音:关"
        styleButton(btnAudio, active = on)
    }

    private fun toggleAudio() {
        if (audio.isRunning()) {
            audio.stop()
            updateAudioButton()
            return
        }
        if (ContextCompat.checkSelfPermission(this, Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            ActivityCompat.requestPermissions(this, arrayOf(Manifest.permission.RECORD_AUDIO), REQ_RECORD_AUDIO)
            return
        }
        val ok = audio.start()
        updateAudioButton()
        if (!ok) {
            Toast.makeText(this, "未检测到 MS2130 USB 音频输入设备", Toast.LENGTH_SHORT).show()
        }
    }

    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == REQ_RECORD_AUDIO && grantResults.firstOrNull() == PackageManager.PERMISSION_GRANTED) {
            audio.start()
            updateAudioButton()
        } else if (requestCode == REQ_CAMERA && grantResults.firstOrNull() == PackageManager.PERMISSION_GRANTED) {
            scanAndConnectUsbDevices()
        }
    }

    private fun showTypeTextDialog() {
        dialogOpen = true
        val input = EditText(this).apply {
            hint = "输入英文/符号/命令（通过硬件 USB 键盘逐字键入）"
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_MULTI_LINE
            minLines = 2
            maxLines = 5
            setPadding(dp(16f), dp(12f), dp(16f), dp(12f))
        }
        AlertDialog.Builder(this)
            .setTitle("硬件键入 ASCII 文本")
            .setView(input)
            .setPositiveButton("键入") { _, _ ->
                val txt = input.text?.toString() ?: ""
                if (txt.isNotEmpty()) hid.postTypeAscii(txt)
            }
            .setNeutralButton("键入+回车") { _, _ ->
                val txt = input.text?.toString() ?: ""
                if (txt.isNotEmpty()) hid.postTypeAscii(txt + "\n")
            }
            .setNegativeButton("取消", null)
            .setOnDismissListener {
                dialogOpen = false
                enableImmersiveFullscreen()
            }
            .show()
    }

    private fun loadSavedDisplayPrefs() {
        val prefs = getSharedPreferences(PREFS_NAME, MODE_PRIVATE)
        val savedPreset = prefs.getString(KEY_RES_PRESET, null)
        currentPreset = UvcVideoEngine.ResolutionPreset.values().firstOrNull { it.name == savedPreset }
            ?: UvcVideoEngine.ResolutionPreset.P1080_16_9
        val savedScale = prefs.getString(KEY_SCALE_MODE, null)
        renderer.scaleMode = KvmGlRenderer.ScaleMode.values().firstOrNull { it.name == savedScale }
            ?: KvmGlRenderer.ScaleMode.FILL
    }

    private fun saveDisplayPrefs() {
        getSharedPreferences(PREFS_NAME, MODE_PRIVATE).edit()
            .putString(KEY_RES_PRESET, currentPreset.name)
            .putString(KEY_SCALE_MODE, renderer.scaleMode.name)
            .apply()
    }

    private fun showResolutionMenu(anchor: View) {
        val popup = PopupMenu(this, anchor)
        val presets = UvcVideoEngine.ResolutionPreset.values()
        presets.forEachIndexed { idx, p ->
            val mark = if (p == currentPreset) "✓ " else "   "
            popup.menu.add(0, idx, idx, "$mark${p.menuLabel}")
        }
        popup.setOnMenuItemClickListener { item ->
            val chosen = presets.getOrNull(item.itemId) ?: return@setOnMenuItemClickListener true
            if (chosen != currentPreset) {
                currentPreset = chosen
                btnResPreset.text = chosen.shortLabel
                styleButton(btnResPreset, active = chosen.width >= 2560)
                saveDisplayPrefs()
                val dev = videoDevice
                if (dev != null && usbManager.hasPermission(dev)) {
                    Toast.makeText(this, "正在切换 ${chosen.menuLabel}...", Toast.LENGTH_SHORT).show()
                    Thread {
                        uvc.start(usbManager, dev, chosen)
                    }.start()
                }
            }
            true
        }
        popup.show()
    }

    private fun showAtxMenu(anchor: View) {
        val popup = PopupMenu(this, anchor)
        popup.menu.add(0, 1, 0, "⚡ 开机 / 软关机 (Power 300ms)")
        popup.menu.add(0, 2, 1, "🔄 硬件重启 (Reset 300ms)")
        popup.menu.add(0, 3, 2, "🛑 强制断电 (长按 Power 5 秒)")
        popup.setOnMenuItemClickListener { item ->
            when (item.itemId) {
                1 -> {
                    hid.postAtx("power", 300)
                    Toast.makeText(this, "已发送 ATX 开机/关机脉冲 (300ms)", Toast.LENGTH_SHORT).show()
                }
                2 -> {
                    hid.postAtx("reset", 300)
                    Toast.makeText(this, "已发送 ATX 硬件重启脉冲 (300ms)", Toast.LENGTH_SHORT).show()
                }
                3 -> {
                    dialogOpen = true
                    AlertDialog.Builder(this)
                        .setTitle("确认强制断电？")
                        .setMessage("这将控制光耦长按被控主机 Power 键 5 秒，可能导致未保存数据丢失。")
                        .setPositiveButton("确认强断") { _, _ ->
                            hid.postAtx("power", 5000)
                            Toast.makeText(this, "正在执行 5 秒强断...", Toast.LENGTH_SHORT).show()
                        }
                        .setNegativeButton("取消", null)
                        .setOnDismissListener {
                            dialogOpen = false
                            enableImmersiveFullscreen()
                        }
                        .show()
                }
            }
            true
        }
        popup.show()
    }

    private fun isMs2130(d: UsbDevice): Boolean =
        d.vendorId in UvcVideoEngine.SUPPORTED_VIDS && d.productId == UvcVideoEngine.PID_MS2130

    private fun isCh32(d: UsbDevice): Boolean =
        d.vendorId == Ch32HidController.VID_CH32 && d.productId == Ch32HidController.PID_OMNIKVM

    private fun scanAndConnectUsbDevices(forceReset: Boolean = false) {
        if (forceReset) {
            uvc.stop()
            hid.stop()
            videoDevice = null
            hidDevice = null
            firstFrameReceived = false
            standbyCard.visibility = View.VISIBLE
            pendingPermQueue.clear()
            requestingPermDevice = null
        }

        if (hasVideoWithoutCamPerm()) {
            Log.i(TAG, "Requesting CAMERA permission required by Android 10+ for USB Video Class (MS2130)")
            ActivityCompat.requestPermissions(this, arrayOf(Manifest.permission.CAMERA), REQ_CAMERA)
            refreshTelemetryUi()
            return
        }

        val devices = usbManager.deviceList.values
        Log.i(TAG, "USB scan found ${devices.size} device(s)")
        for (d in devices) {
            Log.i(TAG, "  USB dev: ${d.deviceName} VID=0x${d.vendorId.toString(16)} PID=0x${d.productId.toString(16)} name=${d.productName} perm=${usbManager.hasPermission(d)}")
            if (!isMs2130(d) && !isCh32(d)) continue
            if (usbManager.hasPermission(d)) {
                connectDeviceIfKnown(d)
            } else if (requestingPermDevice?.deviceId != d.deviceId &&
                pendingPermQueue.none { it.deviceId == d.deviceId }
            ) {
                pendingPermQueue.addLast(d)
            }
        }
        processNextPermissionRequest()
        refreshTelemetryUi()
    }

    private fun hasVideoWithoutCamPerm(): Boolean {
        val hasVideo = usbManager.deviceList.values.any { isMs2130(it) }
        if (!hasVideo) return false
        return ContextCompat.checkSelfPermission(this, Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED
    }

    private fun processNextPermissionRequest() {
        if (requestingPermDevice != null) return
        val next = pendingPermQueue.pollFirst() ?: return
        if (usbManager.hasPermission(next)) {
            connectDeviceIfKnown(next)
            processNextPermissionRequest()
            return
        }
        requestingPermDevice = next
        val intent = Intent(ACTION_USB_PERMISSION).setPackage(packageName)
        val flags = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_MUTABLE
        } else {
            PendingIntent.FLAG_UPDATE_CURRENT
        }
        val pi = PendingIntent.getBroadcast(this, next.deviceId, intent, flags)
        Log.i(TAG, "Requesting USB permission for ${next.productName} (${next.deviceName})")
        usbManager.requestPermission(next, pi)
    }

    private fun connectDeviceIfKnown(d: UsbDevice) {
        if (isMs2130(d) && !uvc.isStreaming()) {
            videoDevice = d
            uvc.start(usbManager, d, currentPreset)
        } else if (isCh32(d) && !hid.isConnected()) {
            hidDevice = d
            hid.start(usbManager, d)
        }
    }

    private fun refreshTelemetryUi() {
        val vs = uvc.stats
        val hs = hid.status

        val videoLabel = when {
            vs.streaming && vs.fps > 0.1f -> "${vs.width}×${vs.height} ${"%.1f".format(vs.fps)}fps ${vs.format}"
            vs.streaming -> "${vs.width}×${vs.height} ${vs.format}"
            else -> "视频待机"
        }
        val hidLabel = when {
            hs.connected -> {
                val vbus = if (hs.vbusB) "VBUS:ON" else "VBUS:OFF"
                "HID ${"%.1f".format(hs.rttMs)}ms · $vbus"
            }
            else -> "HID 未连接"
        }
        statusText.text = "$videoLabel · $hidLabel"

        val dotColor = when {
            vs.streaming && hs.connected -> Color.parseColor("#22C55E")
            vs.streaming || hs.connected -> Color.parseColor("#F59E0B")
            else -> Color.parseColor("#64748B")
        }
        (statusDot.background as? GradientDrawable)?.setColor(dotColor)

        if (!firstFrameReceived) {
            val foundVideo = usbManager.deviceList.values.firstOrNull { isMs2130(it) }
            val foundHid = usbManager.deviceList.values.firstOrNull { isCh32(it) }
            val vState = when {
                vs.streaming -> "已启动 (${vs.statusText})"
                foundVideo != null && !usbManager.hasPermission(foundVideo) -> "已检测到，等待授权 USB 权限"
                foundVideo != null -> "已检测到 (${foundVideo.productName})"
                else -> "未检测到 (请检查 USB-C 连接)"
            }
            val hState = when {
                hs.connected -> "已就绪 (${"%.1f".format(hs.rttMs)}ms, ${if (hs.vbusB) "目标已接入" else "等待目标端"})"
                foundHid != null && !usbManager.hasPermission(foundHid) -> "已检测到，等待授权 USB 权限"
                foundHid != null -> "已检测到 (${foundHid.productName})"
                else -> "未检测到"
            }
            standbyDetail.text = "MS2130 视频采集: $vState\nCH32V203 键鼠控制: $hState"
        }
    }

    // Physical External Bluetooth / USB Keyboard -> Direct USB HID 6KRO (bypasses Android Chinese IME!)
    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (dialogOpen) return super.dispatchKeyEvent(event)
        val kc = event.keyCode
        // Let tablet volume hardware buttons work normally
        if (kc == KeyEvent.KEYCODE_VOLUME_UP || kc == KeyEvent.KEYCODE_VOLUME_DOWN || kc == KeyEvent.KEYCODE_VOLUME_MUTE) {
            return super.dispatchKeyEvent(event)
        }
        // Only intercept real physical keyboards (or explicit hardware key events)
        if (hid.isConnected() && event.deviceId > 0) {
            val down = event.action == KeyEvent.ACTION_DOWN
            val up = event.action == KeyEvent.ACTION_UP
            if (down || up) {
                val mod = HidKeyMap.eventToModBit(event)
                if (mod != 0) {
                    if (event.repeatCount == 0 || up) hid.setModifier(mod, down)
                    return true
                }
                val code = HidKeyMap.eventToHidCode(event)
                if (code != 0) {
                    if (event.repeatCount == 0 || up) hid.setKey(code, down)
                    return true
                }
            }
        }
        return super.dispatchKeyEvent(event)
    }

    /**
     * Fullscreen transparent input layer handling:
     *  - External Bluetooth/USB Mouse (hover, left/right/middle buttons, drag, wheel)
     *  - Direct 1:1 Touchscreen Mode (tap, drag, long-press right-click, 2-finger scroll/right-click)
     *  - Relative Trackpad Mode (glide with rendered reticle, 1-finger tap left, 2-finger tap right, 2-finger scroll)
     */
    private inner class KvmInputOverlayView(context: Context) : View(context) {
        private val cursorStroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#0F172A")
            style = Paint.Style.STROKE
            strokeWidth = dp(3f).toFloat()
        }
        private val cursorFill = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.parseColor("#38BDF8")
            style = Paint.Style.FILL
        }
        private val cursorRing = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.WHITE
            style = Paint.Style.STROKE
            strokeWidth = dp(1.8f).toFloat()
        }

        private var downX = 0f
        private var downY = 0f
        private var lastX = 0f
        private var lastY = 0f
        private var downTime = 0L
        private var maxPointers = 0
        private var dragging = false
        private var twoFingerScrolled = false
        private var longPressFired = false
        private var scrollAccumY = 0f
        private var lastTwoY = 0f

        private val longPressRunnable = Runnable {
            if (!dragging && maxPointers == 1 && !trackpadMode) {
                longPressFired = true
                performHapticFeedback(HapticFeedbackConstants.LONG_PRESS)
                val (nx, ny) = renderer.screenToNorm(downX, downY)
                cursorNormX = nx
                cursorNormY = ny
                hid.postMouseClick(nx, ny, button = 2)
            }
        }

        override fun onDraw(canvas: Canvas) {
            super.onDraw(canvas)
            if (trackpadMode) {
                val r = renderer.getVideoRect()
                val px = r.left + cursorNormX * r.width()
                val py = r.top + cursorNormY * r.height()
                val rad = dp(7f).toFloat()
                canvas.drawCircle(px, py, rad + dp(1.5f), cursorStroke)
                canvas.drawCircle(px, py, rad, cursorFill)
                canvas.drawCircle(px, py, rad, cursorRing)
            }
        }

        private fun mapMouseButtons(buttonState: Int): Int {
            var b = 0
            if ((buttonState and MotionEvent.BUTTON_PRIMARY) != 0) b = b or 0x01
            if ((buttonState and MotionEvent.BUTTON_SECONDARY) != 0) b = b or 0x02
            if ((buttonState and MotionEvent.BUTTON_TERTIARY) != 0) b = b or 0x04
            return b
        }

        override fun onResolvePointerIcon(event: MotionEvent, pointerIndex: Int): PointerIcon {
            return invisiblePointerIcon
        }

        override fun onPointerCaptureChange(hasCapture: Boolean) {
            super.onPointerCaptureChange(hasCapture)
            mainHandler.post { updateCaptureButton() }
        }

        override fun onCapturedPointerEvent(event: MotionEvent): Boolean {
            when (event.actionMasked) {
                MotionEvent.ACTION_MOVE -> {
                    val dx = event.x / renderer.videoWidth.coerceAtLeast(1).toFloat()
                    val dy = event.y / renderer.videoHeight.coerceAtLeast(1).toFloat()
                    cursorNormX = (cursorNormX + dx).coerceIn(0f, 1f)
                    cursorNormY = (cursorNormY + dy).coerceIn(0f, 1f)
                    currentMouseButtons = mapMouseButtons(event.buttonState)
                    hid.postMouseMove(cursorNormX, cursorNormY, currentMouseButtons)
                    return true
                }
                MotionEvent.ACTION_BUTTON_PRESS, MotionEvent.ACTION_BUTTON_RELEASE,
                MotionEvent.ACTION_DOWN, MotionEvent.ACTION_UP -> {
                    currentMouseButtons = mapMouseButtons(event.buttonState)
                    hid.postMouseAction(cursorNormX, cursorNormY, currentMouseButtons, 0)
                    return true
                }
                MotionEvent.ACTION_SCROLL -> {
                    val v = event.getAxisValue(MotionEvent.AXIS_VSCROLL)
                    val wheel = when {
                        v > 0f -> 1
                        v < 0f -> -1
                        else -> 0
                    }
                    if (wheel != 0) hid.postMouseAction(cursorNormX, cursorNormY, currentMouseButtons, wheel)
                    return true
                }
            }
            return true
        }

        override fun onGenericMotionEvent(event: MotionEvent): Boolean {
            val isMouse = event.isFromSource(InputDevice.SOURCE_MOUSE) ||
                event.isFromSource(InputDevice.SOURCE_MOUSE_RELATIVE) ||
                event.getToolType(0) == MotionEvent.TOOL_TYPE_MOUSE
            if (!isMouse) {
                return super.onGenericMotionEvent(event)
            }
            val (nx, ny) = renderer.screenToNorm(event.x, event.y)
            cursorNormX = nx
            cursorNormY = ny
            when (event.actionMasked) {
                MotionEvent.ACTION_HOVER_MOVE, MotionEvent.ACTION_HOVER_ENTER -> {
                    val btns = mapMouseButtons(event.buttonState)
                    currentMouseButtons = btns
                    hid.postMouseMove(nx, ny, btns)
                    return true
                }
                MotionEvent.ACTION_SCROLL -> {
                    val v = event.getAxisValue(MotionEvent.AXIS_VSCROLL)
                    val wheel = when {
                        v > 0f -> 1
                        v < 0f -> -1
                        else -> 0
                    }
                    if (wheel != 0) hid.postMouseAction(nx, ny, currentMouseButtons, wheel)
                    return true
                }
                MotionEvent.ACTION_BUTTON_PRESS, MotionEvent.ACTION_BUTTON_RELEASE -> {
                    val btns = mapMouseButtons(event.buttonState)
                    if (btns != currentMouseButtons) {
                        currentMouseButtons = btns
                        hid.postMouseAction(nx, ny, currentMouseButtons, 0)
                    }
                    return true
                }
            }
            return super.onGenericMotionEvent(event)
        }

        @SuppressLint("ClickableViewAccessibility")
        override fun onTouchEvent(event: MotionEvent): Boolean {
            // External USB/Bluetooth Mouse clicks & drags
            if (event.getToolType(0) == MotionEvent.TOOL_TYPE_MOUSE ||
                event.isFromSource(InputDevice.SOURCE_MOUSE)
            ) {
                val (nx, ny) = renderer.screenToNorm(event.x, event.y)
                cursorNormX = nx
                cursorNormY = ny
                val btns = mapMouseButtons(event.buttonState)
                when (event.actionMasked) {
                    MotionEvent.ACTION_DOWN -> {
                        val nextBtns = if (btns != 0) btns else 0x01
                        if (nextBtns != currentMouseButtons) {
                            currentMouseButtons = nextBtns
                            hid.postMouseAction(nx, ny, currentMouseButtons, 0)
                        }
                    }
                    MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                        if (currentMouseButtons != 0) {
                            currentMouseButtons = 0
                            hid.postMouseAction(nx, ny, 0, 0)
                        }
                    }
                    MotionEvent.ACTION_MOVE -> {
                        currentMouseButtons = btns
                        hid.postMouseMove(nx, ny, currentMouseButtons)
                    }
                }
                return true
            }

            // Touchscreen Direct-Touch & Trackpad gestures
            val touchSlop = dp(10f).toFloat()
            when (event.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    downX = event.x
                    downY = event.y
                    lastX = event.x
                    lastY = event.y
                    downTime = System.currentTimeMillis()
                    maxPointers = 1
                    dragging = false
                    twoFingerScrolled = false
                    longPressFired = false
                    scrollAccumY = 0f
                    if (!trackpadMode) {
                        val (nx, ny) = renderer.screenToNorm(downX, downY)
                        cursorNormX = nx
                        cursorNormY = ny
                        hid.postMouseMove(nx, ny, 0)
                        mainHandler.postDelayed(longPressRunnable, 480L)
                    }
                }
                MotionEvent.ACTION_POINTER_DOWN -> {
                    mainHandler.removeCallbacks(longPressRunnable)
                    maxPointers = maxOf(maxPointers, event.pointerCount)
                    if (event.pointerCount == 2) {
                        lastTwoY = (event.getY(0) + event.getY(1)) * 0.5f
                        scrollAccumY = 0f
                    }
                }
                MotionEvent.ACTION_MOVE -> {
                    if (event.pointerCount >= 2) {
                        mainHandler.removeCallbacks(longPressRunnable)
                        val curY = (event.getY(0) + event.getY(1)) * 0.5f
                        val dy = curY - lastTwoY
                        lastTwoY = curY
                        scrollAccumY += dy
                        val stepPx = dp(18f).toFloat()
                        if (abs(scrollAccumY) >= stepPx) {
                            val steps = (scrollAccumY / stepPx).toInt()
                            scrollAccumY -= steps * stepPx
                            twoFingerScrolled = true
                            hid.postMouseAction(cursorNormX, cursorNormY, 0, steps.coerceIn(-3, 3))
                        }
                    } else if (maxPointers == 1 && !longPressFired) {
                        val dist = hypot((event.x - downX).toDouble(), (event.y - downY).toDouble()).toFloat()
                        if (trackpadMode) {
                            val r = renderer.getVideoRect()
                            val dx = (event.x - lastX) / r.width().coerceAtLeast(1f) * 1.45f
                            val dy = (event.y - lastY) / r.height().coerceAtLeast(1f) * 1.45f
                            lastX = event.x
                            lastY = event.y
                            if (dist > touchSlop * 0.5f) dragging = true
                            cursorNormX = (cursorNormX + dx).coerceIn(0f, 1f)
                            cursorNormY = (cursorNormY + dy).coerceIn(0f, 1f)
                            hid.postMouseMove(cursorNormX, cursorNormY, 0)
                            invalidate()
                        } else {
                            if (!dragging && dist > touchSlop) {
                                mainHandler.removeCallbacks(longPressRunnable)
                                dragging = true
                                val (nx0, ny0) = renderer.screenToNorm(downX, downY)
                                hid.postMouseAction(nx0, ny0, 0x01, 0)
                            }
                            if (dragging) {
                                val (nx, ny) = renderer.screenToNorm(event.x, event.y)
                                cursorNormX = nx
                                cursorNormY = ny
                                hid.postMouseMove(nx, ny, 0x01)
                            }
                        }
                    }
                }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                    mainHandler.removeCallbacks(longPressRunnable)
                    val elapsed = System.currentTimeMillis() - downTime
                    if (maxPointers >= 2) {
                        if (!twoFingerScrolled && elapsed < 380L) {
                            hid.postMouseClick(cursorNormX, cursorNormY, button = 2)
                        }
                    } else if (!longPressFired) {
                        if (trackpadMode) {
                            if (!dragging && elapsed < 320L) {
                                hid.postMouseClick(cursorNormX, cursorNormY, button = 1)
                            }
                        } else {
                            val (nx, ny) = renderer.screenToNorm(event.x, event.y)
                            cursorNormX = nx
                            cursorNormY = ny
                            if (dragging) {
                                hid.postMouseAction(nx, ny, 0, 0)
                            } else {
                                hid.postMouseClick(nx, ny, button = 1)
                            }
                        }
                    }
                    dragging = false
                    maxPointers = 0
                }
            }
            return true
        }
    }
}
