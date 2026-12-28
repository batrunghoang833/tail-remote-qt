package io.github.tailremoteqt.input

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.text.InputType
import android.view.HapticFeedbackConstants
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import android.view.ViewConfiguration
import android.view.inputmethod.BaseInputConnection
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputConnection
import android.view.inputmethod.InputMethodManager
import kotlin.math.abs
import kotlin.math.hypot

/**
 * Fullscreen input overlay sitting above WebView:
 * - Relative Moonlight-style Touchpad & Direct Touch modes with 2-finger scroll & right-click, 3-finger menu
 * - External Bluetooth/USB Mouse Pointer Capture (API 26+) + 5 mouse buttons + wheel scroll
 * - Hardware Keyboard raw evdev scancode + KeyCode forwarding (Ctrl+W/T/Tab/Esc/F1-F12) + Moonlight hotkeys
 * - Android IME Soft Keyboard bridge with Vietnamese/Unicode opcode-7 text & sticky modifier combos
 */
class RemoteInputOverlayView(
    context: Context,
) : View(context) {

    enum class MoonlightAction {
        TOGGLE_GRAB,
        DISCONNECT,
        TOGGLE_STATS_HUD,
        TOGGLE_MUTE,
        NEXT_DISPLAY,
        TYPE_CLIPBOARD,
        DOWNLOAD_REMOTE_FILE,
        TOGGLE_SWAP_CTRL_SUPER,
        REQUEST_KEYFRAME,
        TOGGLE_TOOLBAR,
        SEND_CTRL_ALT_DEL,
        OPEN_LOGS,
    }

    interface InputSink {
        fun onReliablePacket(packet: ByteArray)
        fun onUnreliableMousePacket(packet: ByteArray)
        fun onMoonlightAction(action: MoonlightAction)
        fun onStickyModifiersChanged(stickyMask: Int)
    }

    var inputSink: InputSink? = null
    var streamingActive: Boolean = false
        set(value) {
            if (field == value) return
            field = value
            if (!value) releaseAllRemoteInputs()
        }
    var touchMode: String = "trackpad" // "trackpad" or "direct"
    var scaleMode: String = "fit"
    var trackpadSensitivity: Double = 1.35
    var swapCtrlSuper: Boolean = false
        set(value) {
            if (field == value) return
            releaseAllRemoteInputs()
            field = value
        }
    var pointerCaptureDesired: Boolean = true

    private var videoWidth = 1920
    private var videoHeight = 1080
    private var cursorEmbedded = false
    private var remoteHideCursor = false

    private var seq: Long = 0L
    private var normX: Double = 0.5
    private var normY: Double = 0.5
    private var pressedButtonsMask: Int = 0
    private var capsLockActive: Boolean = false

    private val activeKeyMap = LinkedHashMap<Int, String>() // scanOrNegKeyCode -> remoteDomCode
    private val physicalModsHeld = HashSet<Int>()
    var stickyModifiersMask: Int = 0
        private set

    private val mainHandler = Handler(Looper.getMainLooper())
    private val touchSlop = ViewConfiguration.get(context).scaledTouchSlop.toFloat()
    private var lastHoverSentMs = 0L

    // Trackpad gesture state
    private var activePointerCountMax = 0
    private var gestureStartTimeMs = 0L
    private var gestureMoved = false
    private var draggingFromDoubleTap = false
    private var lastSingleTapUpTimeMs = 0L
    private var downX0 = 0f
    private var downY0 = 0f
    private var prevX0 = 0f
    private var prevY0 = 0f
    private var downX1 = 0f
    private var downY1 = 0f
    private var prevScrollX = 0f
    private var prevScrollY = 0f

    // Direct-touch long press for right click
    private var directRightClicked = false
    private val directLongPressRunnable = Runnable {
        if (streamingActive && touchMode == "direct" && !gestureMoved && (pressedButtonsMask and (1 shl TailRemoteProtocol.BTN_LEFT)) != 0) {
            directRightClicked = true
            performHapticFeedback(HapticFeedbackConstants.LONG_PRESS)
            sendMouseButton(false, TailRemoteProtocol.BTN_LEFT, normX, normY)
            sendMouseButton(true, TailRemoteProtocol.BTN_RIGHT, normX, normY)
            sendMouseButton(false, TailRemoteProtocol.BTN_RIGHT, normX, normY)
        }
    }

    // Visual cursor ring drawn only in trackpad mode when host doesn't embed cursor into video
    private val cursorFillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.argb(215, 248, 250, 252)
        style = Paint.Style.FILL
    }
    private val cursorStrokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.argb(230, 15, 23, 42)
        style = Paint.Style.STROKE
        strokeWidth = 3f
    }

    init {
        setBackgroundColor(Color.TRANSPARENT)
        isFocusable = true
        isFocusableInTouchMode = true
        importantForAccessibility = IMPORTANT_FOR_ACCESSIBILITY_NO
    }

    fun setVideoDimensions(w: Int, h: Int) {
        if (w > 0 && h > 0) {
            videoWidth = w
            videoHeight = h
            invalidate()
        }
    }

    fun setCursorVisibilityState(embedded: Boolean, remoteHidden: Boolean) {
        cursorEmbedded = embedded
        remoteHideCursor = remoteHidden
        invalidate()
    }

    fun showSoftKeyboard() {
        requestFocus()
        val imm = context.getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager ?: return
        imm.showSoftInput(this, InputMethodManager.SHOW_IMPLICIT)
    }

    fun hideSoftKeyboard() {
        val imm = context.getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager ?: return
        imm.hideSoftInputFromWindow(windowToken, 0)
    }

    fun toggleStickyModifier(modBit: Int) {
        stickyModifiersMask = stickyModifiersMask xor modBit
        val domCode = when (modBit) {
            TailRemoteProtocol.MOD_CTRL -> AndroidEvdevKeyMap.applyCtrlSuperSwap("ControlLeft", swapCtrlSuper)
            TailRemoteProtocol.MOD_ALT -> "AltLeft"
            TailRemoteProtocol.MOD_SHIFT -> "ShiftLeft"
            TailRemoteProtocol.MOD_META -> AndroidEvdevKeyMap.applyCtrlSuperSwap("MetaLeft", swapCtrlSuper)
            else -> ""
        }
        val isNowHeld = (stickyModifiersMask and modBit) != 0
        if (domCode.isNotEmpty() && streamingActive) {
            val pkt = TailRemoteProtocol.encodeKey(isNowHeld, domCode, currentEffectiveModifiers(), false)
            if (pkt.isNotEmpty()) inputSink?.onReliablePacket(pkt)
        }
        inputSink?.onStickyModifiersChanged(stickyModifiersMask)
    }

    fun clearStickyModifiers() {
        if (stickyModifiersMask == 0) return
        val oldMask = stickyModifiersMask
        stickyModifiersMask = 0
        val bits = intArrayOf(
            TailRemoteProtocol.MOD_CTRL,
            TailRemoteProtocol.MOD_ALT,
            TailRemoteProtocol.MOD_SHIFT,
            TailRemoteProtocol.MOD_META,
        )
        for (bit in bits) {
            if ((oldMask and bit) != 0) {
                val domCode = when (bit) {
                    TailRemoteProtocol.MOD_CTRL -> AndroidEvdevKeyMap.applyCtrlSuperSwap("ControlLeft", swapCtrlSuper)
                    TailRemoteProtocol.MOD_ALT -> "AltLeft"
                    TailRemoteProtocol.MOD_SHIFT -> "ShiftLeft"
                    TailRemoteProtocol.MOD_META -> AndroidEvdevKeyMap.applyCtrlSuperSwap("MetaLeft", swapCtrlSuper)
                    else -> ""
                }
                if (domCode.isNotEmpty()) {
                    val pkt = TailRemoteProtocol.encodeKey(false, domCode, TailRemoteProtocol.MOD_NONE, false)
                    if (pkt.isNotEmpty()) inputSink?.onReliablePacket(pkt)
                }
            }
        }
        inputSink?.onStickyModifiersChanged(0)
    }

    fun tapVirtualKey(domCode: String) {
        if (!streamingActive || domCode.isEmpty()) return
        val mapped = AndroidEvdevKeyMap.applyCtrlSuperSwap(domCode, swapCtrlSuper)
        val mods = currentEffectiveModifiers()
        inputSink?.onReliablePacket(TailRemoteProtocol.encodeKey(true, mapped, mods, false))
        inputSink?.onReliablePacket(TailRemoteProtocol.encodeKey(false, mapped, mods, false))
        clearStickyModifiersIfNonModifier(mapped)
    }

    fun tapKeyCombo(vararg domCodes: String) {
        if (!streamingActive || domCodes.isEmpty()) return
        var modBits = stickyModifiersMask
        for (code in domCodes) {
            val mapped = AndroidEvdevKeyMap.applyCtrlSuperSwap(code, swapCtrlSuper)
            modBits = modBits or AndroidEvdevKeyMap.modifierBitForDomCode(mapped)
            inputSink?.onReliablePacket(TailRemoteProtocol.encodeKey(true, mapped, modBits, false))
        }
        for (i in domCodes.indices.reversed()) {
            val mapped = AndroidEvdevKeyMap.applyCtrlSuperSwap(domCodes[i], swapCtrlSuper)
            modBits = modBits and AndroidEvdevKeyMap.modifierBitForDomCode(mapped).inv()
            inputSink?.onReliablePacket(TailRemoteProtocol.encodeKey(false, mapped, modBits, false))
        }
        clearStickyModifiers()
    }

    fun releaseAllRemoteInputs() {
        mainHandler.removeCallbacks(directLongPressRunnable)
        if (activeKeyMap.isNotEmpty()) {
            val held = activeKeyMap.values.toList()
            activeKeyMap.clear()
            for (dom in held) {
                val pkt = TailRemoteProtocol.encodeKey(false, dom, TailRemoteProtocol.MOD_NONE, false)
                if (pkt.isNotEmpty()) inputSink?.onReliablePacket(pkt)
            }
        }
        physicalModsHeld.clear()
        clearStickyModifiers()

        if (pressedButtonsMask != 0) {
            for (domBtn in 0..4) {
                if ((pressedButtonsMask and (1 shl domBtn)) != 0) {
                    val pkt = TailRemoteProtocol.encodeMouseButton(false, domBtn, normX, normY, TailRemoteProtocol.MOD_NONE, nextSeq())
                    inputSink?.onReliablePacket(pkt)
                }
            }
            pressedButtonsMask = 0
        }
    }

    fun tryUpdatePointerCapture(enable: Boolean) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) return
        if (enable && streamingActive && hasWindowFocus() && !hasPointerCapture()) {
            requestPointerCapture()
        } else if (!enable && hasPointerCapture()) {
            releasePointerCapture()
        }
    }

    override fun onWindowFocusChanged(hasWindowFocus: Boolean) {
        super.onWindowFocusChanged(hasWindowFocus)
        if (!hasWindowFocus) {
            releaseAllRemoteInputs()
        }
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        if (!streamingActive || touchMode != "trackpad" || cursorEmbedded || remoteHideCursor) return
        val rect = VideoCoordMapper.computeContentRect(
            width, height, videoWidth, videoHeight,
            resources.displayMetrics.density.toDouble(), scaleMode,
        )
        val cx = (rect.left + normX * rect.width).toFloat()
        val cy = (rect.top + normY * rect.height).toFloat()
        val r = 6f * resources.displayMetrics.density
        canvas.drawCircle(cx, cy, r, cursorFillPaint)
        canvas.drawCircle(cx, cy, r, cursorStrokePaint)
    }

    override fun onCheckIsTextEditor(): Boolean = true

    override fun onCreateInputConnection(outAttrs: EditorInfo): InputConnection {
        outAttrs.inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
        outAttrs.imeOptions = EditorInfo.IME_FLAG_NO_EXTRACT_UI or EditorInfo.IME_ACTION_NONE
        return object : BaseInputConnection(this, false) {
            override fun commitText(text: CharSequence?, newCursorPosition: Int): Boolean {
                if (!streamingActive || text.isNullOrEmpty()) return super.commitText(text, newCursorPosition)
                val s = text.toString()
                if (s == "\n") {
                    tapVirtualKey("Enter")
                    return true
                }
                // If user has sticky modifiers active and types 1 ASCII key, send as real keystroke combo
                if (stickyModifiersMask != 0 && s.length == 1) {
                    val dom = asciiCharToDomCode(s[0])
                    if (dom != null) {
                        tapVirtualKey(dom)
                        return true
                    }
                }
                // Send full UTF-8 chunk (handles Vietnamese Telex/VNI, symbols, emoji cleanly!)
                var pos = 0
                while (pos < s.length) {
                    val chunk = s.substring(pos, minOf(pos + 512, s.length))
                    val pkt = TailRemoteProtocol.encodeText(chunk)
                    if (pkt.isNotEmpty()) inputSink?.onReliablePacket(pkt)
                    pos += 512
                }
                return true
            }

            override fun deleteSurroundingText(beforeLength: Int, afterLength: Int): Boolean {
                if (!streamingActive) return super.deleteSurroundingText(beforeLength, afterLength)
                repeat(beforeLength.coerceIn(1, 8)) { tapVirtualKey("Backspace") }
                return true
            }

            override fun sendKeyEvent(event: KeyEvent): Boolean {
                return handleKeyEvent(event) || super.sendKeyEvent(event)
            }
        }
    }

    override fun onCapturedPointerEvent(event: MotionEvent): Boolean {
        if (!streamingActive) return false
        when (event.actionMasked) {
            MotionEvent.ACTION_MOVE, MotionEvent.ACTION_HOVER_MOVE -> {
                val rect = VideoCoordMapper.computeContentRect(
                    width, height, videoWidth, videoHeight,
                    resources.displayMetrics.density.toDouble(), scaleMode,
                )
                normX = (normX + event.x / maxOf(1.0, rect.width)).coerceIn(0.0, 1.0)
                normY = (normY + event.y / maxOf(1.0, rect.height)).coerceIn(0.0, 1.0)
                sendMouseMove(normX, normY, force = pressedButtonsMask != 0)
                return true
            }
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_BUTTON_PRESS -> {
                handleAndroidMouseButtonChange(event.actionButton, down = true)
                return true
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_BUTTON_RELEASE -> {
                handleAndroidMouseButtonChange(event.actionButton, down = false)
                return true
            }
            MotionEvent.ACTION_SCROLL -> {
                val dx = event.getAxisValue(MotionEvent.AXIS_HSCROLL) * 120f
                val dy = -event.getAxisValue(MotionEvent.AXIS_VSCROLL) * 120f
                if (dx != 0f || dy != 0f) {
                    inputSink?.onReliablePacket(
                        TailRemoteProtocol.encodeWheel(normX, normY, dx, dy, currentEffectiveModifiers(), true),
                    )
                }
                return true
            }
        }
        return false
    }

    override fun onGenericMotionEvent(event: MotionEvent): Boolean {
        if (!streamingActive) return super.onGenericMotionEvent(event)
        val isMouseOrStylus = event.isFromSource(InputDevice.SOURCE_MOUSE) ||
            event.isFromSource(InputDevice.SOURCE_STYLUS)
        if (!isMouseOrStylus) return super.onGenericMotionEvent(event)

        when (event.actionMasked) {
            MotionEvent.ACTION_HOVER_MOVE, MotionEvent.ACTION_MOVE -> {
                updateNormFromViewPoint(event.x.toDouble(), event.y.toDouble(), clamp = true)?.let {
                    sendMouseMove(it.x, it.y, force = pressedButtonsMask != 0)
                }
                return true
            }
            MotionEvent.ACTION_BUTTON_PRESS -> {
                updateNormFromViewPoint(event.x.toDouble(), event.y.toDouble(), clamp = true)
                handleAndroidMouseButtonChange(event.actionButton, down = true)
                return true
            }
            MotionEvent.ACTION_BUTTON_RELEASE -> {
                updateNormFromViewPoint(event.x.toDouble(), event.y.toDouble(), clamp = true)
                handleAndroidMouseButtonChange(event.actionButton, down = false)
                return true
            }
            MotionEvent.ACTION_SCROLL -> {
                updateNormFromViewPoint(event.x.toDouble(), event.y.toDouble(), clamp = true)
                val dx = event.getAxisValue(MotionEvent.AXIS_HSCROLL) * 120f
                val dy = -event.getAxisValue(MotionEvent.AXIS_VSCROLL) * 120f
                if (dx != 0f || dy != 0f) {
                    inputSink?.onReliablePacket(
                        TailRemoteProtocol.encodeWheel(normX, normY, dx, dy, currentEffectiveModifiers(), true),
                    )
                }
                return true
            }
        }
        return super.onGenericMotionEvent(event)
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (!streamingActive) return super.onTouchEvent(event)
        requestFocus()

        // Physical mouse click/drag (non-captured mouse sends DOWN/MOVE/UP with SOURCE_MOUSE)
        if (event.isFromSource(InputDevice.SOURCE_MOUSE)) {
            return handleDirectMouseTouchEvent(event)
        }

        // Stylus or Direct Touch mode -> 1:1 coordinate mapping
        val tool = event.getToolType(0)
        if (touchMode == "direct" || tool == MotionEvent.TOOL_TYPE_STYLUS || tool == MotionEvent.TOOL_TYPE_ERASER) {
            return handleDirectTouchEvent(event)
        }

        return handleTrackpadTouchEvent(event)
    }

    private fun handleDirectMouseTouchEvent(event: MotionEvent): Boolean {
        updateNormFromViewPoint(event.x.toDouble(), event.y.toDouble(), clamp = true)
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                if (pointerCaptureDesired && Build.VERSION.SDK_INT >= Build.VERSION_CODES.O && !hasPointerCapture()) {
                    requestPointerCapture()
                }
                val btnState = event.buttonState
                syncPressedMaskFromButtonState(btnState)
                return true
            }
            MotionEvent.ACTION_MOVE -> {
                syncPressedMaskFromButtonState(event.buttonState)
                sendMouseMove(normX, normY, force = pressedButtonsMask != 0)
                return true
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                syncPressedMaskFromButtonState(event.buttonState and 0)
                return true
            }
        }
        return true
    }

    private fun syncPressedMaskFromButtonState(buttonState: Int) {
        val mapping = arrayOf(
            MotionEvent.BUTTON_PRIMARY to TailRemoteProtocol.BTN_LEFT,
            MotionEvent.BUTTON_TERTIARY to TailRemoteProtocol.BTN_MIDDLE,
            MotionEvent.BUTTON_SECONDARY to TailRemoteProtocol.BTN_RIGHT,
            MotionEvent.BUTTON_BACK to TailRemoteProtocol.BTN_BACK,
            MotionEvent.BUTTON_FORWARD to TailRemoteProtocol.BTN_FORWARD,
        )
        for ((androidBtn, domBtn) in mapping) {
            val wantDown = (buttonState and androidBtn) != 0
            val wasDown = (pressedButtonsMask and (1 shl domBtn)) != 0
            if (wantDown != wasDown) {
                sendMouseButton(wantDown, domBtn, normX, normY)
            }
        }
    }

    private fun handleAndroidMouseButtonChange(actionButton: Int, down: Boolean) {
        val domBtn = when (actionButton) {
            MotionEvent.BUTTON_PRIMARY -> TailRemoteProtocol.BTN_LEFT
            MotionEvent.BUTTON_TERTIARY -> TailRemoteProtocol.BTN_MIDDLE
            MotionEvent.BUTTON_SECONDARY -> TailRemoteProtocol.BTN_RIGHT
            MotionEvent.BUTTON_BACK -> TailRemoteProtocol.BTN_BACK
            MotionEvent.BUTTON_FORWARD -> TailRemoteProtocol.BTN_FORWARD
            else -> -1
        }
        if (domBtn >= 0) sendMouseButton(down, domBtn, normX, normY)
    }

    private fun handleDirectTouchEvent(event: MotionEvent): Boolean {
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                activePointerCountMax = 1
                gestureStartTimeMs = System.currentTimeMillis()
                gestureMoved = false
                directRightClicked = false
                downX0 = event.x
                downY0 = event.y
                updateNormFromViewPoint(event.x.toDouble(), event.y.toDouble(), clamp = true)?.let {
                    sendMouseMove(it.x, it.y, force = true)
                    sendMouseButton(true, TailRemoteProtocol.BTN_LEFT, it.x, it.y)
                }
                mainHandler.postDelayed(directLongPressRunnable, 460L)
            }
            MotionEvent.ACTION_POINTER_DOWN -> {
                activePointerCountMax = maxOf(activePointerCountMax, event.pointerCount)
                mainHandler.removeCallbacks(directLongPressRunnable)
            }
            MotionEvent.ACTION_MOVE -> {
                if (hypot(event.x - downX0, event.y - downY0) > touchSlop) {
                    gestureMoved = true
                    mainHandler.removeCallbacks(directLongPressRunnable)
                }
                updateNormFromViewPoint(event.x.toDouble(), event.y.toDouble(), clamp = true)?.let {
                    sendMouseMove(it.x, it.y, force = true)
                }
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                mainHandler.removeCallbacks(directLongPressRunnable)
                if (!directRightClicked) {
                    sendMouseButton(false, TailRemoteProtocol.BTN_LEFT, normX, normY)
                }
                if (activePointerCountMax >= 3 && !gestureMoved && System.currentTimeMillis() - gestureStartTimeMs < 350) {
                    inputSink?.onMoonlightAction(MoonlightAction.TOGGLE_TOOLBAR)
                }
            }
        }
        return true
    }

    private fun handleTrackpadTouchEvent(event: MotionEvent): Boolean {
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                activePointerCountMax = 1
                gestureStartTimeMs = System.currentTimeMillis()
                gestureMoved = false
                downX0 = event.x
                downY0 = event.y
                prevX0 = event.x
                prevY0 = event.y

                // Tap-then-hold-and-drag detection (2nd finger down quickly after tap -> hold Left Button)
                if (System.currentTimeMillis() - lastSingleTapUpTimeMs <= 260L) {
                    draggingFromDoubleTap = true
                    sendMouseButton(true, TailRemoteProtocol.BTN_LEFT, normX, normY)
                }
            }
            MotionEvent.ACTION_POINTER_DOWN -> {
                activePointerCountMax = maxOf(activePointerCountMax, event.pointerCount)
                if (draggingFromDoubleTap) {
                    draggingFromDoubleTap = false
                    sendMouseButton(false, TailRemoteProtocol.BTN_LEFT, normX, normY)
                }
                if (event.pointerCount == 2) {
                    downX1 = event.getX(1)
                    downY1 = event.getY(1)
                    prevScrollX = (event.getX(0) + downX1) * 0.5f
                    prevScrollY = (event.getY(0) + downY1) * 0.5f
                }
            }
            MotionEvent.ACTION_MOVE -> {
                if (event.pointerCount == 1 && activePointerCountMax == 1) {
                    val dx = event.x - prevX0
                    val dy = event.y - prevY0
                    prevX0 = event.x
                    prevY0 = event.y
                    if (hypot(event.x - downX0, event.y - downY0) > touchSlop) {
                        gestureMoved = true
                    }
                    if (dx != 0f || dy != 0f) {
                        val rect = VideoCoordMapper.computeContentRect(
                            width, height, videoWidth, videoHeight,
                            resources.displayMetrics.density.toDouble(), scaleMode,
                        )
                        normX = (normX + (dx * trackpadSensitivity) / maxOf(1.0, rect.width)).coerceIn(0.0, 1.0)
                        normY = (normY + (dy * trackpadSensitivity) / maxOf(1.0, rect.height)).coerceIn(0.0, 1.0)
                        sendMouseMove(normX, normY, force = draggingFromDoubleTap)
                    }
                } else if (event.pointerCount >= 2) {
                    val curX = (event.getX(0) + event.getX(1)) * 0.5f
                    val curY = (event.getY(0) + event.getY(1)) * 0.5f
                    val sdx = curX - prevScrollX
                    val sdy = curY - prevScrollY
                    prevScrollX = curX
                    prevScrollY = curY
                    if (hypot(sdx, sdy) > 1.5f) {
                        gestureMoved = true
                        // Natural touch scroll on remote screen
                        inputSink?.onReliablePacket(
                            TailRemoteProtocol.encodeWheel(normX, normY, -sdx * 2.2f, -sdy * 2.2f, currentEffectiveModifiers(), true),
                        )
                    }
                }
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                val dur = System.currentTimeMillis() - gestureStartTimeMs
                if (draggingFromDoubleTap) {
                    draggingFromDoubleTap = false
                    sendMouseButton(false, TailRemoteProtocol.BTN_LEFT, normX, normY)
                    lastSingleTapUpTimeMs = 0L
                } else if (event.actionMasked == MotionEvent.ACTION_UP && !gestureMoved && dur < 280L) {
                    when (activePointerCountMax) {
                        1 -> {
                            lastSingleTapUpTimeMs = System.currentTimeMillis()
                            sendMouseButton(true, TailRemoteProtocol.BTN_LEFT, normX, normY)
                            mainHandler.postDelayed({
                                if (!draggingFromDoubleTap && (pressedButtonsMask and (1 shl TailRemoteProtocol.BTN_LEFT)) != 0) {
                                    sendMouseButton(false, TailRemoteProtocol.BTN_LEFT, normX, normY)
                                }
                            }, 32L)
                        }
                        2 -> {
                            performHapticFeedback(HapticFeedbackConstants.CONTEXT_CLICK)
                            sendMouseButton(true, TailRemoteProtocol.BTN_RIGHT, normX, normY)
                            sendMouseButton(false, TailRemoteProtocol.BTN_RIGHT, normX, normY)
                        }
                        else -> {
                            inputSink?.onMoonlightAction(MoonlightAction.TOGGLE_TOOLBAR)
                        }
                    }
                }
            }
        }
        return true
    }

    fun handleKeyEvent(event: KeyEvent): Boolean {
        if (!streamingActive) return false
        val action = event.action
        if (action != KeyEvent.ACTION_DOWN && action != KeyEvent.ACTION_UP) return false
        val isPress = action == KeyEvent.ACTION_DOWN
        val isRepeat = isPress && event.repeatCount > 0

        if (event.keyCode == KeyEvent.KEYCODE_CAPS_LOCK && isPress && !isRepeat) {
            capsLockActive = !capsLockActive
        }

        val physDom = AndroidEvdevKeyMap.mapKeyEventToDomCode(event) ?: return false
        val trackId = if (event.scanCode > 0) event.scanCode else -(event.keyCode + 1000)

        // Check physical Moonlight chords (Ctrl + Alt + Shift + Key)
        if (isPress && !isRepeat) {
            val mods = currentEffectiveModifiers()
            val allThree = (mods and TailRemoteProtocol.MOD_CTRL) != 0 &&
                (mods and TailRemoteProtocol.MOD_ALT) != 0 &&
                (mods and TailRemoteProtocol.MOD_SHIFT) != 0
            if (allThree) {
                val mlAction = when (physDom) {
                    "KeyZ" -> MoonlightAction.TOGGLE_GRAB
                    "KeyQ" -> MoonlightAction.DISCONNECT
                    "KeyS" -> MoonlightAction.TOGGLE_STATS_HUD
                    "KeyM" -> MoonlightAction.TOGGLE_MUTE
                    "KeyD" -> MoonlightAction.NEXT_DISPLAY
                    "KeyV" -> MoonlightAction.TYPE_CLIPBOARD
                    "KeyF" -> MoonlightAction.DOWNLOAD_REMOTE_FILE
                    "KeyC" -> MoonlightAction.TOGGLE_SWAP_CTRL_SUPER
                    "KeyR" -> MoonlightAction.REQUEST_KEYFRAME
                    "KeyB" -> MoonlightAction.TOGGLE_TOOLBAR
                    "KeyE" -> MoonlightAction.OPEN_LOGS
                    "Delete", "Backspace" -> MoonlightAction.SEND_CTRL_ALT_DEL
                    else -> null
                }
                if (mlAction != null) {
                    releaseAllRemoteInputs()
                    inputSink?.onMoonlightAction(mlAction)
                    return true
                }
            }
        }

        val remoteDom = AndroidEvdevKeyMap.applyCtrlSuperSwap(physDom, swapCtrlSuper)
        val modBit = AndroidEvdevKeyMap.modifierBitForDomCode(physDom)

        if (isPress) {
            activeKeyMap[trackId] = remoteDom
            if (modBit != 0) physicalModsHeld.add(trackId)
            val pkt = TailRemoteProtocol.encodeKey(true, remoteDom, currentEffectiveModifiers(), isRepeat)
            if (pkt.isNotEmpty()) inputSink?.onReliablePacket(pkt)
        } else {
            val heldRemote = activeKeyMap.remove(trackId) ?: remoteDom
            physicalModsHeld.remove(trackId)
            val pkt = TailRemoteProtocol.encodeKey(false, heldRemote, currentEffectiveModifiers(), false)
            if (pkt.isNotEmpty()) inputSink?.onReliablePacket(pkt)
            clearStickyModifiersIfNonModifier(heldRemote)
        }
        return true
    }

    private fun clearStickyModifiersIfNonModifier(domCode: String) {
        if (stickyModifiersMask != 0 && AndroidEvdevKeyMap.modifierBitForDomCode(domCode) == 0) {
            clearStickyModifiers()
        }
    }

    private fun currentEffectiveModifiers(): Int {
        var mods = if (capsLockActive) TailRemoteProtocol.MOD_CAPS_LOCK else TailRemoteProtocol.MOD_NONE
        mods = mods or stickyModifiersMask
        for (dom in activeKeyMap.values) {
            mods = mods or AndroidEvdevKeyMap.modifierBitForDomCode(dom)
        }
        return mods
    }

    private fun updateNormFromViewPoint(vx: Double, vy: Double, clamp: Boolean): VideoCoordMapper.NormPoint? {
        val pt = VideoCoordMapper.mapViewportPoint(
            vx, vy, width, height, videoWidth, videoHeight,
            resources.displayMetrics.density.toDouble(), scaleMode, clamp,
        ) ?: return null
        normX = pt.x
        normY = pt.y
        return pt
    }

    private fun nextSeq(): Long {
        seq++
        if (seq == 0L) seq = 1L
        return seq
    }

    private fun sendMouseMove(x: Double, y: Double, force: Boolean) {
        val now = android.os.SystemClock.elapsedRealtime()
        if (!force && (now - lastHoverSentMs) < 8L) return
        lastHoverSentMs = now
        val pkt = TailRemoteProtocol.encodeMouseMove(x, y, currentEffectiveModifiers(), nextSeq())
        if (pressedButtonsMask != 0 || force) {
            inputSink?.onReliablePacket(pkt)
        } else {
            inputSink?.onUnreliableMousePacket(pkt)
        }
        if (touchMode == "trackpad" && !cursorEmbedded && !remoteHideCursor) {
            invalidate()
        }
    }

    private fun sendMouseButton(down: Boolean, domButton: Int, x: Double, y: Double) {
        if (down) {
            pressedButtonsMask = pressedButtonsMask or (1 shl domButton)
        } else {
            pressedButtonsMask = pressedButtonsMask and (1 shl domButton).inv()
        }
        val pkt = TailRemoteProtocol.encodeMouseButton(down, domButton, x, y, currentEffectiveModifiers(), nextSeq())
        inputSink?.onReliablePacket(pkt)
    }

    private fun asciiCharToDomCode(c: Char): String? = when (c) {
        in 'a'..'z' -> "Key${c.uppercaseChar()}"
        in 'A'..'Z' -> "Key$c"
        in '0'..'9' -> "Digit$c"
        ' ' -> "Space"
        '-' -> "Minus"
        '=' -> "Equal"
        '[' -> "BracketLeft"
        ']' -> "BracketRight"
        '\\' -> "Backslash"
        ';' -> "Semicolon"
        '\'' -> "Quote"
        '`' -> "Backquote"
        ',' -> "Comma"
        '.' -> "Period"
        '/' -> "Slash"
        else -> null
    }
}
