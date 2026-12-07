package com.omnikvm.android

import android.content.Context
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.util.TypedValue
import android.view.Gravity
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import android.widget.LinearLayout
import android.widget.TextView

/**
 * Floating semi-transparent dark PC virtual keyboard overlay for OmniKVM-One tablet control.
 * Supports full PC keys (Esc, F1-F12, Tab, Caps, Arrows, Home/End/PgUp/PgDn, Del),
 * sticky modifier toggles (Ctrl / Shift / Alt / Win), and one-tap server shortcuts
 * (Ctrl+Alt+Del, Win+R, Alt+F4, TTY1, TTY3).
 */
class VirtualKeyboardView(
    context: Context,
    private val hid: Ch32HidController,
    private val onCloseRequested: () -> Unit,
) : LinearLayout(context) {

    private data class KeySpec(
        val label: String,
        val hidCode: Int = 0,
        val modBit: Int = 0,
        val weight: Float = 1f,
        val accent: Boolean = false,
        val special: (() -> Unit)? = null,
    )

    private val stickyMods = HashMap<Int, Boolean>()
    private val modViews = HashMap<Int, TextView>()

    private fun dp(v: Float): Int =
        TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, resources.displayMetrics).toInt()

    init {
        orientation = VERTICAL
        val padH = dp(8f)
        val padV = dp(6f)
        setPadding(padH, padV, padH, padV)
        background = GradientDrawable().apply {
            setColor(Color.parseColor("#E6101620"))
            cornerRadius = dp(12f).toFloat()
            setStroke(dp(1f), Color.parseColor("#334155"))
        }
        isClickable = true

        // Row 0: Function & Shortcuts
        addKeyRow(
            listOf(
                KeySpec("Esc", 0x29, weight = 1.1f),
                KeySpec("F1", 0x3A), KeySpec("F2", 0x3B), KeySpec("F3", 0x3C), KeySpec("F4", 0x3D),
                KeySpec("F5", 0x3E), KeySpec("F6", 0x3F), KeySpec("F7", 0x40), KeySpec("F8", 0x41),
                KeySpec("F9", 0x42), KeySpec("F10", 0x43), KeySpec("F11", 0x44), KeySpec("F12", 0x45),
                KeySpec("Del", 0x4C, weight = 1.1f),
                KeySpec("C+A+Del", weight = 1.7f, accent = true) {
                    hid.postComboTap(HidKeyMap.MOD_LCTRL or HidKeyMap.MOD_LALT, 0x4C)
                },
                KeySpec("Win+R", weight = 1.3f, accent = true) {
                    hid.postComboTap(HidKeyMap.MOD_LGUI, 0x15)
                },
                KeySpec("Alt+F4", weight = 1.3f, accent = true) {
                    hid.postComboTap(HidKeyMap.MOD_LALT, 0x3D)
                },
                KeySpec("TTY1", weight = 1.1f) {
                    hid.postComboTap(HidKeyMap.MOD_LCTRL or HidKeyMap.MOD_LALT, 0x3A)
                },
                KeySpec("收起", weight = 1.1f, accent = true) { onCloseRequested() },
            ),
            rowHeightDp = 34f,
        )

        // Row 1: Number row
        addKeyRow(
            listOf(
                KeySpec("`", 0x35), KeySpec("1", 0x1E), KeySpec("2", 0x1F), KeySpec("3", 0x20),
                KeySpec("4", 0x21), KeySpec("5", 0x22), KeySpec("6", 0x23), KeySpec("7", 0x24),
                KeySpec("8", 0x25), KeySpec("9", 0x26), KeySpec("0", 0x27), KeySpec("-", 0x2D),
                KeySpec("=", 0x2E), KeySpec("⌫", 0x2A, weight = 1.8f),
            ),
            rowHeightDp = 40f,
        )

        // Row 2: QWERTY
        addKeyRow(
            listOf(
                KeySpec("Tab", 0x2B, weight = 1.4f),
                KeySpec("Q", 0x14), KeySpec("W", 0x1A), KeySpec("E", 0x08), KeySpec("R", 0x15),
                KeySpec("T", 0x17), KeySpec("Y", 0x1C), KeySpec("U", 0x18), KeySpec("I", 0x0C),
                KeySpec("O", 0x12), KeySpec("P", 0x13), KeySpec("[", 0x2F), KeySpec("]", 0x30),
                KeySpec("\\", 0x31, weight = 1.4f),
            ),
            rowHeightDp = 40f,
        )

        // Row 3: ASDF
        addKeyRow(
            listOf(
                KeySpec("Caps", 0x39, weight = 1.6f),
                KeySpec("A", 0x04), KeySpec("S", 0x16), KeySpec("D", 0x07), KeySpec("F", 0x09),
                KeySpec("G", 0x0A), KeySpec("H", 0x0B), KeySpec("J", 0x0D), KeySpec("K", 0x0E),
                KeySpec("L", 0x0F), KeySpec(";", 0x33), KeySpec("'", 0x34),
                KeySpec("Enter", 0x28, weight = 2.0f, accent = true),
            ),
            rowHeightDp = 40f,
        )

        // Row 4: ZXCV + Up/Home/End
        addKeyRow(
            listOf(
                KeySpec("Shift", modBit = HidKeyMap.MOD_LSHIFT, weight = 2.0f),
                KeySpec("Z", 0x1D), KeySpec("X", 0x1B), KeySpec("C", 0x06), KeySpec("V", 0x19),
                KeySpec("B", 0x05), KeySpec("N", 0x11), KeySpec("M", 0x10), KeySpec(",", 0x36),
                KeySpec(".", 0x37), KeySpec("/", 0x38),
                KeySpec("↑", 0x52, weight = 1.0f),
                KeySpec("Home", 0x4A, weight = 1.1f),
                KeySpec("End", 0x4D, weight = 1.1f),
            ),
            rowHeightDp = 40f,
        )

        // Row 5: Modifiers + Space + Arrows + PgUp/PgDn
        addKeyRow(
            listOf(
                KeySpec("Ctrl", modBit = HidKeyMap.MOD_LCTRL, weight = 1.4f),
                KeySpec("Win", modBit = HidKeyMap.MOD_LGUI, weight = 1.2f),
                KeySpec("Alt", modBit = HidKeyMap.MOD_LALT, weight = 1.2f),
                KeySpec("Space", 0x2C, weight = 5.4f),
                KeySpec("←", 0x50, weight = 1.0f),
                KeySpec("↓", 0x51, weight = 1.0f),
                KeySpec("→", 0x4F, weight = 1.0f),
                KeySpec("PgUp", 0x4B, weight = 1.1f),
                KeySpec("PgDn", 0x4E, weight = 1.1f),
            ),
            rowHeightDp = 40f,
        )
    }

    private fun addKeyRow(keys: List<KeySpec>, rowHeightDp: Float) {
        val row = LinearLayout(context).apply {
            orientation = HORIZONTAL
            layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, dp(rowHeightDp)).apply {
                topMargin = dp(3f)
            }
        }
        val m = dp(2f)
        for (spec in keys) {
            val tv = TextView(context).apply {
                text = spec.label
                gravity = Gravity.CENTER
                setTextColor(if (spec.accent) Color.parseColor("#E0F2FE") else Color.parseColor("#E2E8F0"))
                setTextSize(TypedValue.COMPLEX_UNIT_SP, if (spec.label.length > 3) 11f else 13f)
                typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
                isAllCaps = false
                background = makeKeyBg(pressed = false, active = false, accent = spec.accent)
                layoutParams = LayoutParams(0, LayoutParams.MATCH_PARENT, spec.weight).apply {
                    setMargins(m, 0, m, 0)
                }
            }

            if (spec.modBit != 0) {
                modViews[spec.modBit] = tv
                tv.setOnClickListener {
                    performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP)
                    val next = !(stickyMods[spec.modBit] ?: false)
                    stickyMods[spec.modBit] = next
                    hid.setModifier(spec.modBit, next)
                    tv.background = makeKeyBg(pressed = false, active = next, accent = false)
                    tv.setTextColor(if (next) Color.parseColor("#0B1120") else Color.parseColor("#E2E8F0"))
                }
            } else if (spec.special != null) {
                tv.setOnClickListener {
                    performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP)
                    clearStickyModifiers()
                    spec.special.invoke()
                }
            } else {
                tv.setOnTouchListener { v, ev ->
                    when (ev.actionMasked) {
                        MotionEvent.ACTION_DOWN -> {
                            v.performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP)
                            v.background = makeKeyBg(pressed = true, active = false, accent = spec.accent)
                            hid.setKey(spec.hidCode, true)
                            true
                        }
                        MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                            v.background = makeKeyBg(pressed = false, active = false, accent = spec.accent)
                            hid.setKey(spec.hidCode, false)
                            if (stickyMods.values.any { it }) {
                                clearStickyModifiers()
                            }
                            true
                        }
                        else -> true
                    }
                }
            }
            row.addView(tv)
        }
        addView(row)
    }

    fun clearStickyModifiers() {
        for ((bit, active) in stickyMods.entries) {
            if (active) {
                stickyMods[bit] = false
                hid.setModifier(bit, false)
                modViews[bit]?.let { tv ->
                    tv.background = makeKeyBg(pressed = false, active = false, accent = false)
                    tv.setTextColor(Color.parseColor("#E2E8F0"))
                }
            }
        }
    }

    private fun makeKeyBg(pressed: Boolean, active: Boolean, accent: Boolean): GradientDrawable {
        return GradientDrawable().apply {
            cornerRadius = dp(6f).toFloat()
            val fill = when {
                active -> Color.parseColor("#22D3EE")
                pressed -> Color.parseColor("#38BDF8")
                accent -> Color.parseColor("#1E3A5F")
                else -> Color.parseColor("#1E293B")
            }
            val stroke = when {
                active || pressed -> Color.parseColor("#7DD3FC")
                accent -> Color.parseColor("#38BDF8")
                else -> Color.parseColor("#334155")
            }
            setColor(fill)
            setStroke(dp(1f), stroke)
        }
    }
}
