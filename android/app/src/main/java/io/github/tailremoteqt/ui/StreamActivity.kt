package io.github.tailremoteqt.ui

import android.annotation.SuppressLint
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.provider.OpenableColumns
import android.text.InputType
import android.view.Gravity
import android.view.KeyEvent
import android.view.View
import android.view.ViewGroup
import android.view.WindowManager
import android.webkit.ConsoleMessage
import android.webkit.PermissionRequest
import android.webkit.RenderProcessGoneDetail
import android.webkit.WebChromeClient
import android.webkit.WebResourceError
import android.webkit.WebResourceRequest
import android.webkit.WebResourceResponse
import android.webkit.WebSettings
import android.webkit.WebView
import android.webkit.WebViewClient
import android.widget.Button
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.HorizontalScrollView
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import androidx.activity.OnBackPressedCallback
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import androidx.core.view.ViewCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import io.github.tailremoteqt.diag.DiagnosticLogger
import io.github.tailremoteqt.input.RemoteInputOverlayView
import io.github.tailremoteqt.input.TailRemoteProtocol
import io.github.tailremoteqt.net.HostEncoderStats
import io.github.tailremoteqt.net.HostStatusInfo
import io.github.tailremoteqt.net.HostStore
import io.github.tailremoteqt.net.OfferParams
import io.github.tailremoteqt.net.RemoteDisplayInfo
import io.github.tailremoteqt.net.TailRemoteApi
import io.github.tailremoteqt.rtc.ClientRtcStats
import io.github.tailremoteqt.rtc.WebRtcBridge
import java.util.UUID

class StreamActivity : AppCompatActivity(), WebRtcBridge.BridgeListener, RemoteInputOverlayView.InputSink {

    companion object {
        const val EXTRA_HOST_URL = "host_url"
        const val EXTRA_HOST_NAME = "host_name"
        const val EXTRA_HOST_TOKEN = "host_token"
        const val EXTRA_LAST_DISPLAY = "last_display"
    }

    private lateinit var store: HostStore
    private lateinit var api: TailRemoteApi
    private lateinit var rtcBridge: WebRtcBridge

    private lateinit var webView: WebView
    private lateinit var overlayView: RemoteInputOverlayView

    private lateinit var statsHud: TextView
    private lateinit var topHandleBtn: Button
    private lateinit var toolbarScroll: HorizontalScrollView
    private lateinit var quickKeysBar: HorizontalScrollView

    private lateinit var pinBtn: Button
    private lateinit var modeBtn: Button
    private lateinit var muteBtn: Button
    private lateinit var statsBtn: Button

    private lateinit var ctrlToggleBtn: Button
    private lateinit var altToggleBtn: Button
    private lateinit var shiftToggleBtn: Button
    private lateinit var winToggleBtn: Button

    private lateinit var connectingCard: LinearLayout
    private lateinit var connectingTitle: TextView
    private lateinit var connectingSub: TextView
    private lateinit var retryBtn: Button
    private lateinit var copyLogBtn: Button
    private lateinit var viewLogBtn: Button
    private lateinit var backHubBtn: Button

    private lateinit var toastPill: LinearLayout
    private lateinit var toastLabel: TextView
    private lateinit var toastActionBtn: Button

    private val mainHandler = Handler(Looper.getMainLooper())
    private var hostStatsRunnable: Runnable? = null
    private var reconnectRunnable: Runnable? = null
    private var hideToolbarRunnable: Runnable? = null
    private var hideToastRunnable: Runnable? = null
    private var stageWatchdogRunnable: Runnable? = null
    private var currentStageLabel: String = "init"

    private var baseUrl = ""
    private var hostName = ""
    private var savedToken = ""
    private var lastDisplayId = ""

    private var hostStatus: HostStatusInfo? = null
    private var currentDisplay: RemoteDisplayInfo? = null
    private var sessionId = ""
    private var codecOverride = ""
    private var activeMaxBitrateMbps = 0

    private var active = false
    private var audioMuted = false
    private var toolbarPinned = false
    private var quickKeysVisible = false
    private var pointerCapturedPref = true
    private var forceSwitchDirection = false
    private var reconnectAttempt = 0
    private var generation = 0L

    private var clientStats = ClientRtcStats()
    private var latestHostStats: HostEncoderStats? = null
    private var prevHostFrames = 0L
    private var prevHostEncodeTime = 0.0
    private var hostEncodeMsPerFrame = 0.0

    private var pendingUploadDestination = "downloads"
    private var pendingRemoteFiles: List<TailRemoteProtocol.ClipboardFileItem> = emptyList()

    private val filePickerLauncher = registerForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { uris ->
        if (uris.isNullOrEmpty()) return@registerForActivityResult
        uploadPickedUris(uris, pendingUploadDestination)
    }

    @SuppressLint("SetJavaScriptEnabled")
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        DiagnosticLogger.initialize(this)

        WindowCompat.setDecorFitsSystemWindows(window, false)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            window.attributes = window.attributes.apply {
                layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
            }
        }
        hideSystemBars()

        baseUrl = intent.getStringExtra(EXTRA_HOST_URL) ?: ""
        hostName = intent.getStringExtra(EXTRA_HOST_NAME) ?: baseUrl
        savedToken = intent.getStringExtra(EXTRA_HOST_TOKEN) ?: ""
        lastDisplayId = intent.getStringExtra(EXTRA_LAST_DISPLAY) ?: ""
        if (baseUrl.isEmpty()) {
            finish()
            return
        }

        store = HostStore(this)
        api = TailRemoteApi(this, store)
        rtcBridge = WebRtcBridge(this, this)

        val settings = store.settings
        activeMaxBitrateMbps = settings.effectiveMaxBitrateMbps()
        audioMuted = !settings.audioEnabled
        pointerCapturedPref = settings.captureExternalPointer

        buildStreamUi()
        applySettingsToOverlay()

        rtcBridge.attachWebView(webView)
        webView.loadUrl(WebRtcBridge.ENGINE_URL)

        onBackPressedDispatcher.addCallback(this, object : OnBackPressedCallback(true) {
            override fun handleOnBackPressed() {
                when {
                    quickKeysVisible -> setQuickKeysVisible(false)
                    toolbarScroll.visibility == View.VISIBLE && !toolbarPinned -> hideToolbar()
                    else -> showBackActionMenu()
                }
            }
        })

        active = true
        generation++
        DiagnosticLogger.info("SESSION", "Starting Android stream -> host='$hostName' ($baseUrl)")
        DiagnosticLogger.setSessionContext(baseUrl, "", "connecting")
        connectAndFetchStatus(false)
    }

    private fun hideSystemBars() {
        val ctrl = WindowCompat.getInsetsController(window, window.decorView)
        ctrl.systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        ctrl.hide(WindowInsetsCompat.Type.systemBars())
    }

    private fun dp(v: Int): Int = (v * resources.displayMetrics.density).toInt()

    @SuppressLint("SetJavaScriptEnabled")
    private fun buildStreamUi() {
        val root = FrameLayout(this).apply {
            setBackgroundColor(Color.parseColor("#07080b"))
        }

        // Layer 0: Chromium WebView (receives zero touch/key focus directly)
        webView = WebView(this).apply {
            setBackgroundColor(Color.parseColor("#07080b"))
            isFocusable = false
            isFocusableInTouchMode = false
            settings.javaScriptEnabled = true
            settings.domStorageEnabled = true
            settings.mediaPlaybackRequiresUserGesture = false
            settings.mixedContentMode = WebSettings.MIXED_CONTENT_ALWAYS_ALLOW
            webViewClient = object : WebViewClient() {
                override fun shouldInterceptRequest(view: WebView, request: WebResourceRequest): WebResourceResponse? {
                    return rtcBridge.assetLoader.shouldInterceptRequest(request.url)
                }

                override fun onPageStarted(view: WebView?, url: String?, favicon: android.graphics.Bitmap?) {
                    DiagnosticLogger.info("WEBVIEW", "Loading engine page: $url")
                }

                override fun onPageFinished(view: WebView?, url: String?) {
                    DiagnosticLogger.info("WEBVIEW", "Finished loading engine page: $url")
                }

                override fun onReceivedError(view: WebView?, request: WebResourceRequest?, error: WebResourceError?) {
                    DiagnosticLogger.error("WEBVIEW", "WebView load error (${request?.url}): ${error?.errorCode} ${error?.description}")
                }

                override fun onRenderProcessGone(view: WebView?, detail: RenderProcessGoneDetail?): Boolean {
                    DiagnosticLogger.error("WEBVIEW", "WebView renderer gone (didCrash=${detail?.didCrash()})")
                    return true
                }
            }
            webChromeClient = object : WebChromeClient() {
                override fun onConsoleMessage(cm: ConsoleMessage): Boolean {
                    val lvl = cm.messageLevel()
                    val txt = "JS(${cm.lineNumber()}): ${cm.message()}"
                    when (lvl) {
                        ConsoleMessage.MessageLevel.ERROR -> DiagnosticLogger.error("WEBVIEW", txt)
                        ConsoleMessage.MessageLevel.WARNING -> DiagnosticLogger.warn("WEBVIEW", txt)
                        else -> DiagnosticLogger.info("WEBVIEW", txt)
                    }
                    return true
                }

                override fun onPermissionRequest(request: PermissionRequest) {
                    request.deny()
                }
            }
        }
        root.addView(webView, FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT))

        // Layer 1: Touchpad / Direct Touch / Captured Mouse / Hardware Keyboard / IME Overlay
        overlayView = RemoteInputOverlayView(this).apply {
            inputSink = this@StreamActivity
        }
        root.addView(overlayView, FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT))

        // Layer 2: Top-left Stats HUD
        statsHud = TextView(this).apply {
            typeface = Typeface.MONOSPACE
            textSize = 11f
            setTextColor(Color.parseColor("#E2E8F0"))
            setPadding(dp(10), dp(8), dp(10), dp(8))
            isClickable = false
            isFocusable = false
            visibility = if (store.settings.showStatsHud) View.VISIBLE else View.GONE
            background = GradientDrawable().apply {
                setColor(Color.argb(210, 10, 14, 24))
                setStroke(dp(1), Color.argb(80, 96, 165, 250))
                cornerRadius = dp(10).toFloat()
            }
            text = "TailRemote Stats HUD\nĐang chờ WebRTC..."
        }
        root.addView(statsHud, FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            gravity = Gravity.TOP or Gravity.START
            leftMargin = dp(12)
            topMargin = dp(14)
        })

        // Layer 3A: Tiny top-center pill handle when toolbar is hidden
        topHandleBtn = makeChip("⋯ Menu", Color.argb(135, 15, 23, 42)) {
            revealToolbarTemporarily(4000)
        }.apply {
            textSize = 11f
            setPadding(dp(12), dp(4), dp(12), dp(4))
        }
        root.addView(topHandleBtn, FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            gravity = Gravity.TOP or Gravity.CENTER_HORIZONTAL
            topMargin = dp(6)
        })

        // Layer 3B: Floating Collapsible Pill Toolbar
        toolbarScroll = HorizontalScrollView(this).apply {
            isHorizontalScrollBarEnabled = false
            visibility = View.GONE
            setPadding(dp(8), dp(6), dp(8), dp(6))
            background = GradientDrawable().apply {
                setColor(Color.argb(232, 13, 18, 30))
                setStroke(dp(1), Color.argb(90, 148, 163, 184))
                cornerRadius = dp(20).toFloat()
            }
        }
        val barRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }

        pinBtn = makeChip("📌 Ghim", Color.parseColor("#1E293B")) {
            toolbarPinned = !toolbarPinned
            pinBtn.text = if (toolbarPinned) "📌 Đã ghim" else "📌 Ghim"
            if (toolbarPinned) cancelAutoHideToolbar() else revealToolbarTemporarily(3200)
        }
        modeBtn = makeChip("", Color.parseColor("#1E293B")) { cycleInputMode() }
        val kbBtn = makeChip("⌨ Bàn phím", Color.parseColor("#1E293B")) {
            overlayView.showSoftKeyboard()
            setQuickKeysVisible(true)
        }
        val keysBtn = makeChip("⚡ Phím nhanh", Color.parseColor("#1E293B")) {
            setQuickKeysVisible(!quickKeysVisible)
        }
        val dispBtn = makeChip("🖥 Màn hình", Color.parseColor("#1E293B")) { showDisplayMenu() }
        val clipBtn = makeChip("📋 File/Clip", Color.parseColor("#1E293B")) { showClipboardAndFileMenu() }
        muteBtn = makeChip("", Color.parseColor("#1E293B")) { toggleAudioMute() }
        statsBtn = makeChip("📊 Stats", Color.parseColor("#1E293B")) { toggleStatsHud() }
        val keyframeBtn = makeChip("🧩 IDR", Color.parseColor("#1E293B")) {
            rtcBridge.sendControlText("request-keyframe")
            showToast("Đã gửi yêu cầu IDR Keyframe", false, 2400)
        }
        val logsBtn = makeChip("🩺 Log", Color.parseColor("#1E293B")) { openLogViewer() }
        val discBtn = makeChip("✕ Ngắt", Color.parseColor("#B91C1C")) { stopAndFinish() }

        listOf(pinBtn, modeBtn, kbBtn, keysBtn, dispBtn, clipBtn, muteBtn, statsBtn, keyframeBtn, logsBtn, discBtn)
            .forEachIndexed { i, b ->
                barRow.addView(b, LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                    if (i > 0) leftMargin = dp(6)
                })
            }
        toolbarScroll.addView(barRow)
        root.addView(toolbarScroll, FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            gravity = Gravity.TOP or Gravity.CENTER_HORIZONTAL
            topMargin = dp(10)
            leftMargin = dp(10)
            rightMargin = dp(10)
        })

        // Layer 3C: Bottom Quick Keys Drawer (stays nicely above IME when keyboard opens!)
        quickKeysBar = HorizontalScrollView(this).apply {
            isHorizontalScrollBarEnabled = false
            visibility = View.GONE
            setPadding(dp(8), dp(6), dp(8), dp(6))
            background = GradientDrawable().apply {
                setColor(Color.argb(232, 13, 18, 30))
                setStroke(dp(1), Color.argb(80, 96, 165, 250))
                cornerRadius = dp(14).toFloat()
            }
        }
        val qRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }

        ctrlToggleBtn = makeChip("Ctrl", Color.parseColor("#1E293B")) { overlayView.toggleStickyModifier(TailRemoteProtocol.MOD_CTRL) }
        altToggleBtn = makeChip("Alt", Color.parseColor("#1E293B")) { overlayView.toggleStickyModifier(TailRemoteProtocol.MOD_ALT) }
        shiftToggleBtn = makeChip("Shift", Color.parseColor("#1E293B")) { overlayView.toggleStickyModifier(TailRemoteProtocol.MOD_SHIFT) }
        winToggleBtn = makeChip("Win", Color.parseColor("#1E293B")) { overlayView.toggleStickyModifier(TailRemoteProtocol.MOD_META) }

        val quickActions: List<Pair<String, () -> Unit>> = listOf(
            "Esc" to { overlayView.tapVirtualKey("Escape") },
            "Tab" to { overlayView.tapVirtualKey("Tab") },
            "Del" to { overlayView.tapVirtualKey("Delete") },
            "Ctrl+C" to { overlayView.tapKeyCombo("ControlLeft", "KeyC") },
            "Ctrl+V" to { overlayView.tapKeyCombo("ControlLeft", "KeyV") },
            "Ctrl+Z" to { overlayView.tapKeyCombo("ControlLeft", "KeyZ") },
            "Alt+Tab" to { overlayView.tapKeyCombo("AltLeft", "Tab") },
            "Alt+F4" to { overlayView.tapKeyCombo("AltLeft", "F4") },
            "Win+D" to { overlayView.tapKeyCombo("MetaLeft", "KeyD") },
            "Ctrl+Alt+Del" to {
                rtcBridge.sendControlText("sas")
                showToast("Đã gửi Ctrl+Alt+Del (SAS)", false, 2400)
            },
            "←" to { overlayView.tapVirtualKey("ArrowLeft") },
            "↑" to { overlayView.tapVirtualKey("ArrowUp") },
            "↓" to { overlayView.tapVirtualKey("ArrowDown") },
            "→" to { overlayView.tapVirtualKey("ArrowRight") },
            "Home" to { overlayView.tapVirtualKey("Home") },
            "End" to { overlayView.tapVirtualKey("End") },
            "PgUp" to { overlayView.tapVirtualKey("PageUp") },
            "PgDn" to { overlayView.tapVirtualKey("PageDown") },
            "F1..F12" to { showFunctionKeysDialog() },
            "✕" to { setQuickKeysVisible(false) },
        )

        val allQuickBtns = mutableListOf<View>(ctrlToggleBtn, altToggleBtn, shiftToggleBtn, winToggleBtn)
        for ((label, action) in quickActions) {
            allQuickBtns.add(makeChip(label, Color.parseColor("#334155"), action))
        }
        allQuickBtns.forEachIndexed { i, v ->
            qRow.addView(v, LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                if (i > 0) leftMargin = dp(6)
            })
        }
        quickKeysBar.addView(qRow)
        val qkLp = FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            gravity = Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL
            bottomMargin = dp(12)
            leftMargin = dp(10)
            rightMargin = dp(10)
        }
        root.addView(quickKeysBar, qkLp)

        // Reposition ONLY the quick keys drawer above the on-screen IME without shrinking the WebView video!
        ViewCompat.setOnApplyWindowInsetsListener(root) { _, insets ->
            val imeBottom = insets.getInsets(WindowInsetsCompat.Type.ime()).bottom
            val lp = quickKeysBar.layoutParams as FrameLayout.LayoutParams
            lp.bottomMargin = dp(12) + imeBottom
            quickKeysBar.layoutParams = lp
            insets
        }

        // Layer 4: Center Connecting / Error Overlay Card
        connectingCard = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(20), dp(18), dp(20), dp(18))
            gravity = Gravity.CENTER_HORIZONTAL
            visibility = View.GONE
            background = GradientDrawable().apply {
                setColor(Color.argb(235, 10, 14, 24))
                setStroke(dp(1), Color.argb(65, 255, 255, 255))
                cornerRadius = dp(14).toFloat()
            }
        }
        connectingTitle = TextView(this).apply {
            textSize = 16.5f
            setTypeface(null, Typeface.BOLD)
            setTextColor(Color.parseColor("#F8FAFC"))
            gravity = Gravity.CENTER
        }
        connectingSub = TextView(this).apply {
            textSize = 12.5f
            setTextColor(Color.parseColor("#94A3B8"))
            gravity = Gravity.CENTER
            setPadding(0, dp(6), 0, dp(12))
        }
        val connBtnsScroll = HorizontalScrollView(this).apply {
            isHorizontalScrollBarEnabled = false
        }
        val connBtns = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
        }
        retryBtn = makeChip("Thử lại", Color.parseColor("#2563EB")) {
            reconnectAttempt = 0
            connectAndFetchStatus(false)
        }
        copyLogBtn = makeChip("📋 Copy Log Lỗi", Color.parseColor("#1E293B")) {
            LogViewerActivity.copyFeedbackReport(this)
            copyLogBtn.text = "✅ Đã Copy!"
            mainHandler.postDelayed({ copyLogBtn.text = "📋 Copy Log Lỗi" }, 2400)
        }
        viewLogBtn = makeChip("Xem Log", Color.parseColor("#1E293B")) { openLogViewer() }
        backHubBtn = makeChip("Về Hub", Color.parseColor("#334155")) { stopAndFinish() }
        listOf(retryBtn, copyLogBtn, viewLogBtn, backHubBtn).forEachIndexed { i, b ->
            connBtns.addView(b, LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                if (i > 0) leftMargin = dp(6)
            })
        }
        connBtnsScroll.addView(connBtns)
        connectingCard.addView(connectingTitle)
        connectingCard.addView(connectingSub)
        connectingCard.addView(connBtnsScroll, LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT))
        root.addView(connectingCard, FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            gravity = Gravity.CENTER
            leftMargin = dp(20)
            rightMargin = dp(20)
        })

        // Layer 5: Toast Notification Pill (bottom-right)
        toastPill = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(14), dp(8), dp(14), dp(8))
            visibility = View.GONE
            background = GradientDrawable().apply {
                setColor(Color.argb(238, 15, 19, 30))
                setStroke(dp(1), Color.argb(100, 96, 165, 250))
                cornerRadius = dp(10).toFloat()
            }
        }
        toastLabel = TextView(this).apply {
            textSize = 12.5f
            setTextColor(Color.parseColor("#F1F5F9"))
        }
        toastActionBtn = makeChip("Tải về", Color.parseColor("#2563EB")) {
            downloadPendingFiles()
        }.apply { visibility = View.GONE }
        toastPill.addView(toastLabel)
        toastPill.addView(toastActionBtn, LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            leftMargin = dp(8)
        })
        root.addView(toastPill, FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            gravity = Gravity.BOTTOM or Gravity.END
            rightMargin = dp(16)
            bottomMargin = dp(16)
        })

        setContentView(root)
        refreshToolbarStates()
    }

    private fun makeChip(label: String, bgColor: Int, onClick: () -> Unit): Button = Button(this).apply {
        text = label
        isAllCaps = false
        textSize = 12.5f
        setTextColor(Color.parseColor("#F8FAFC"))
        isFocusable = false
        isFocusableInTouchMode = false
        setPadding(dp(11), dp(6), dp(11), dp(6))
        minHeight = 0
        minimumHeight = 0
        minWidth = 0
        minimumWidth = 0
        background = GradientDrawable().apply {
            setColor(bgColor)
            cornerRadius = dp(8).toFloat()
        }
        setOnClickListener { onClick() }
    }

    private fun applySettingsToOverlay() {
        val s = store.settings
        overlayView.touchMode = s.touchMode
        overlayView.scaleMode = s.scaleMode
        overlayView.trackpadSensitivity = s.trackpadSensitivity
        overlayView.swapCtrlSuper = s.swapCtrlSuper
        overlayView.pointerCaptureDesired = s.captureExternalPointer
        overlayView.streamingActive = true
        rtcBridge.setScaleMode(s.scaleMode)
        rtcBridge.setAudioMuted(audioMuted)
        refreshToolbarStates()
    }

    private fun refreshToolbarStates() {
        modeBtn.text = if (overlayView.touchMode == "direct") "👆 Direct Touch" else "🖐 Trackpad"
        muteBtn.text = if (audioMuted) "🔇 Đang tắt tiếng" else "🔊 Âm thanh"
        statsBtn.text = if (statsHud.visibility == View.VISIBLE) "📊 Ẩn Stats" else "📊 Stats"
    }

    private fun cycleInputMode() {
        val next = if (overlayView.touchMode == "trackpad") "direct" else "trackpad"
        overlayView.touchMode = next
        store.updateSettings(store.settings.copy(touchMode = next))
        refreshToolbarStates()
        showToast(if (next == "direct") "Chế độ: Chạm trực tiếp (Giữ để chuột phải)" else "Chế độ: Trackpad (2 ngón cuộn/chuột phải)", false, 2800)
    }

    private fun toggleAudioMute() {
        audioMuted = !audioMuted
        rtcBridge.setAudioMuted(audioMuted)
        refreshToolbarStates()
        showToast(if (audioMuted) "Đã tắt âm thanh từ xa" else "Đã bật âm thanh từ xa", false, 2200)
    }

    private fun toggleStatsHud() {
        val show = statsHud.visibility != View.VISIBLE
        statsHud.visibility = if (show) View.VISIBLE else View.GONE
        refreshToolbarStates()
    }

    private fun setQuickKeysVisible(visible: Boolean) {
        quickKeysVisible = visible
        quickKeysBar.visibility = if (visible) View.VISIBLE else View.GONE
    }

    private fun revealToolbarTemporarily(ms: Long) {
        topHandleBtn.visibility = View.GONE
        toolbarScroll.visibility = View.VISIBLE
        cancelAutoHideToolbar()
        if (!toolbarPinned) {
            hideToolbarRunnable = Runnable { hideToolbar() }.also {
                mainHandler.postDelayed(it, ms)
            }
        }
    }

    private fun hideToolbar() {
        cancelAutoHideToolbar()
        toolbarScroll.visibility = View.GONE
        topHandleBtn.visibility = View.VISIBLE
    }

    private fun cancelAutoHideToolbar() {
        hideToolbarRunnable?.let { mainHandler.removeCallbacks(it) }
        hideToolbarRunnable = null
    }

    private fun showBackActionMenu() {
        val items = arrayOf(
            if (toolbarScroll.visibility == View.VISIBLE) "Ẩn thanh công cụ" else "Mở thanh công cụ",
            if (quickKeysVisible) "Ẩn phím nhanh" else "Mở thanh phím nhanh + Bàn phím",
            "Gửi phím Esc sang PC",
            "Ngắt kết nối về Hub",
        )
        AlertDialog.Builder(this)
            .setTitle(hostName)
            .setItems(items) { _, idx ->
                when (idx) {
                    0 -> if (toolbarScroll.visibility == View.VISIBLE) hideToolbar() else revealToolbarTemporarily(4500)
                    1 -> setQuickKeysVisible(!quickKeysVisible)
                    2 -> overlayView.tapVirtualKey("Escape")
                    3 -> stopAndFinish()
                }
            }
            .setNegativeButton("Tiếp tục điều khiển", null)
            .show()
    }

    private fun showFunctionKeysDialog() {
        val fKeys = (1..12).map { "F$it" }.toTypedArray()
        AlertDialog.Builder(this)
            .setTitle("Chọn phím F1 – F12")
            .setItems(fKeys) { _, idx -> overlayView.tapVirtualKey(fKeys[idx]) }
            .show()
    }

    private fun showDisplayMenu() {
        val st = hostStatus ?: return
        val items = mutableListOf<String>()
        val actions = mutableListOf<() -> Unit>()

        for (d in st.displays) {
            val activeMark = if (d.id == currentDisplay?.id) "✓ " else "   "
            val vTag = if (d.isVirtual) " [Ảo]" else ""
            items.add("$activeMark${d.name} (${d.pixelWidth}x${d.pixelHeight} @ ${d.refreshRate}Hz)$vTag")
            actions.add { switchToDisplay(d) }
        }
        if (st.displayModes && currentDisplay != null) {
            items.add("⇄ Khớp độ phân giải màn hình thiết bị này")
            actions.add { matchDeviceResolution() }
        }
        if (st.virtualDisplays && st.displays.none { it.isVirtual }) {
            items.add("➕ Tạo màn hình ảo mới")
            actions.add { createVirtualDisplayForDevice() }
        }

        AlertDialog.Builder(this)
            .setTitle("Màn hình từ xa")
            .setItems(items.toTypedArray()) { _, i -> actions[i].invoke() }
            .show()
    }

    private fun switchToDisplay(d: RemoteDisplayInfo) {
        if (d.id == currentDisplay?.id) return
        currentDisplay = d
        store.setHostLastDisplay(baseUrl, d.id)
        overlayView.setCursorVisibilityState(d.cursorBaked, false)
        if (sessionId.isNotEmpty()) {
            api.switchDisplay(baseUrl, sessionId, d.id, store.settings.fps, activeMaxBitrateMbps) { ok, _ ->
                if (ok) {
                    rtcBridge.sendControlText("request-keyframe")
                    showToast("Đã chuyển sang ${d.name}", false, 2400)
                } else {
                    beginWebRtcOffer(d, false)
                }
            }
        } else {
            beginWebRtcOffer(d, false)
        }
    }

    private fun matchDeviceResolution() {
        val cur = currentDisplay ?: return
        val w = (overlayView.width.coerceAtLeast(720)) and 1.inv()
        val h = (overlayView.height.coerceAtLeast(480)) and 1.inv()
        val hiDpi = resources.displayMetrics.density >= 2.0f
        api.matchDisplayResolution(baseUrl, cur.id, w, h, hiDpi, sessionId) { ok, updated, err ->
            if (ok && updated != null) {
                currentDisplay = updated
                rtcBridge.sendControlText("request-keyframe")
                showToast("Đã khớp độ phân giải $w×$h", false, 3000)
            } else {
                showToast("Không khớp được độ phân giải: ${err.message}", false, 3200)
            }
        }
    }

    private fun createVirtualDisplayForDevice() {
        val w = (resources.displayMetrics.widthPixels.coerceAtLeast(1280)) and 1.inv()
        val h = (resources.displayMetrics.heightPixels.coerceAtLeast(720)) and 1.inv()
        showToast("Đang tạo màn hình ảo $w×$h...", false, 3000)
        api.createVirtualDisplay(baseUrl, w, h, false) { ok, disp, err ->
            if (!ok || disp == null) {
                showToast("Tạo màn hình ảo thất bại: ${err.message}", false, 3500)
                return@createVirtualDisplay
            }
            store.setHostLastDisplay(baseUrl, disp.id)
            connectAndFetchStatus(false)
        }
    }

    private fun showClipboardAndFileMenu() {
        val items = mutableListOf(
            "📤 Gửi Clipboard điện thoại -> Clipboard PC",
            "⌨ Gõ Clipboard điện thoại vào PC (hữu ích ở ô mật khẩu)",
            "📥 Lấy Clipboard từ PC về điện thoại",
            "📁 Upload File lên thư mục Downloads của PC",
            "📁 Upload File lên Desktop của PC",
        )
        if (pendingRemoteFiles.isNotEmpty()) {
            items.add("⬇ Tải ${pendingRemoteFiles.size} file vừa copy từ PC")
        }

        AlertDialog.Builder(this)
            .setTitle("Clipboard & Truyền File")
            .setItems(items.toTypedArray()) { _, idx ->
                when (idx) {
                    0 -> {
                        val txt = readLocalClipboard()
                        if (txt.isEmpty()) showToast("Clipboard điện thoại đang trống", false, 2400)
                        else {
                            api.setClipboardText(baseUrl, txt)
                            showToast("Đã đồng bộ ${txt.length} ký tự lên Clipboard PC", false, 2600)
                        }
                    }
                    1 -> typeLocalClipboard()
                    2 -> api.getClipboard(baseUrl) { ok, txt ->
                        if (ok && txt.isNotEmpty()) {
                            writeLocalClipboard(txt)
                            showToast("Đã lấy ${txt.length} ký tự từ Clipboard PC", false, 2800)
                        } else {
                            showToast("Không có văn bản trên Clipboard PC", false, 2400)
                        }
                    }
                    3 -> {
                        pendingUploadDestination = "downloads"
                        filePickerLauncher.launch(arrayOf("*/*"))
                    }
                    4 -> {
                        pendingUploadDestination = "desktop"
                        filePickerLauncher.launch(arrayOf("*/*"))
                    }
                    5 -> downloadPendingFiles()
                }
            }
            .show()
    }

    private fun uploadPickedUris(uris: List<Uri>, destination: String) {
        val transferId = UUID.randomUUID().toString().take(8)
        showToast("Đang tải ${uris.size} file lên $destination...", false, 4500)
        val uploadedPaths = mutableListOf<String>()
        var remaining = uris.size
        for (uri in uris) {
            val fileName = resolveFileName(uri)
            api.uploadUriFile(baseUrl, contentResolver, uri, fileName, destination, transferId) { ok, path, err ->
                remaining--
                if (ok && path.isNotEmpty()) uploadedPaths.add(path)
                else if (!ok) showToast("Upload $fileName lỗi: $err", false, 3500)
                if (remaining <= 0 && uploadedPaths.isNotEmpty()) {
                    if (destination == "clipboard") {
                        api.setClipboardFiles(baseUrl, uploadedPaths)
                    }
                    showToast("✅ Đã gửi ${uploadedPaths.size} file lên PC ($destination)", false, 3800)
                }
            }
        }
    }

    private fun resolveFileName(uri: Uri): String {
        contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
            if (c.moveToFirst()) {
                val idx = c.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                if (idx >= 0) {
                    val name = c.getString(idx)
                    if (!name.isNullOrBlank()) return name
                }
            }
        }
        return uri.lastPathSegment?.substringAfterLast('/') ?: "upload.bin"
    }

    private fun downloadPendingFiles() {
        val items = pendingRemoteFiles
        if (items.isEmpty()) return
        toastPill.visibility = View.GONE
        for (f in items) {
            showToast("Đang tải ${f.name}...", false, 3000)
            api.downloadRemoteFile(baseUrl, f.token, f.name) { ok, loc, err ->
                if (ok) showToast("✅ Đã lưu tại $loc", false, 4500)
                else showToast("Tải ${f.name} lỗi: $err", false, 4000)
            }
        }
    }

    private fun readLocalClipboard(): String {
        val cm = getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager ?: return ""
        val item = cm.primaryClip?.getItemAt(0) ?: return ""
        return item.coerceToText(this)?.toString() ?: ""
    }

    private fun writeLocalClipboard(text: String) {
        val cm = getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager ?: return
        cm.setPrimaryClip(ClipData.newPlainText("TailRemote", text))
    }

    private fun typeLocalClipboard() {
        val txt = readLocalClipboard()
        if (txt.isEmpty()) {
            showToast("Clipboard điện thoại đang trống", false, 2400)
            return
        }
        var pos = 0
        while (pos < txt.length) {
            val chunk = txt.substring(pos, minOf(pos + 512, txt.length))
            val pkt = TailRemoteProtocol.encodeText(chunk)
            if (pkt.isNotEmpty()) rtcBridge.sendReliableInputPacket(pkt)
            pos += 512
        }
        showToast("Đã gõ ${txt.length} ký tự sang PC", false, 2400)
    }

    private fun scheduleStageWatchdog(hintMsg: String, delayMs: Long = 8000L) {
        cancelStageWatchdog()
        val gen = generation
        val r = Runnable {
            if (!active || gen != generation || connectingCard.visibility != View.VISIBLE) return@Runnable
            DiagnosticLogger.warn("WATCHDOG", "Connection taking >${delayMs}ms at stage='$currentStageLabel' ($hintMsg)")
            showConnectingCard("Kết nối hơi chậm ($currentStageLabel)…", "$hintMsg\nBạn có thể bấm Copy Log Lỗi để xem chi tiết.", true)
        }
        stageWatchdogRunnable = r
        mainHandler.postDelayed(r, delayMs)
    }

    private fun cancelStageWatchdog() {
        stageWatchdogRunnable?.let { mainHandler.removeCallbacks(it) }
        stageWatchdogRunnable = null
    }

    private fun connectAndFetchStatus(forceSwitch: Boolean) {
        if (!active) return
        val gen = generation
        forceSwitchDirection = forceSwitch
        currentStageLabel = "fetch_status"
        showConnectingCard("Đang kết nối tới $hostName…", baseUrl, false)
        scheduleStageWatchdog("Đang đợi phản hồi /api/status từ $baseUrl", 8000L)

        api.fetchStatus(baseUrl, 6000) { ok, st, err ->
            if (!active || gen != generation) return@fetchStatus
            if (!ok || st == null) {
                cancelStageWatchdog()
                if (err.authRequired) {
                    if (savedToken.isNotEmpty()) {
                        val tok = savedToken
                        savedToken = ""
                        api.authenticate(baseUrl, tok) { authOk, _ ->
                            if (!active || gen != generation) return@authenticate
                            if (authOk) {
                                store.setHostSavedToken(baseUrl, tok)
                                connectAndFetchStatus(forceSwitchDirection)
                            } else {
                                promptAuthToken(true)
                            }
                        }
                        return@fetchStatus
                    }
                    promptAuthToken(false)
                    return@fetchStatus
                }
                showConnectingCard("Không thể kết nối $hostName", err.message, true)
                return@fetchStatus
            }

            hostStatus = st
            DiagnosticLogger.setSessionContext(baseUrl, st.platform, "status_ok")
            DiagnosticLogger.info(
                "SESSION",
                "Host status parsed: name='${st.name}', platform='${st.platform}', displays=${st.displays.size}, codecs=${st.codecs}, locked=${st.sessionLocked}, sameDevice=${st.sameDevice}, virtualDisplays=${st.virtualDisplays}",
            )
            store.updateHostRuntimeStatus(baseUrl, st.name, st.platform, true, true, st.connections)

            if (st.sameDevice) {
                cancelStageWatchdog()
                DiagnosticLogger.warn("SESSION", "Blocked by sameDevice=true")
                showConnectingCard("Không thể tự điều khiển chính thiết bị này", "", true)
                return@fetchStatus
            }
            if (st.sessionLocked) {
                cancelStageWatchdog()
                DiagnosticLogger.info("SESSION", "Host session is locked (canUnlock=${st.canUnlock})")
                if (st.canUnlock) promptUnlockPassword(false)
                else showConnectingCard("Máy chủ đang bị khóa màn hình", "Hãy mở khóa trên PC rồi bấm Thử lại.", true)
                return@fetchStatus
            }
            if (st.displays.isEmpty()) {
                if (st.virtualDisplays) {
                    DiagnosticLogger.info("SESSION", "Host displays empty, requesting virtual display")
                    createVirtualDisplayForDevice()
                    return@fetchStatus
                }
                cancelStageWatchdog()
                DiagnosticLogger.warn("SESSION", "Host returned 0 displays and virtualDisplays=false")
                showConnectingCard("Máy chủ không có màn hình hoạt động", "", true)
                return@fetchStatus
            }

            val chosen = st.displays.firstOrNull { it.id == lastDisplayId }
                ?: st.displays.firstOrNull { it.primary }
                ?: st.displays.first()
            beginWebRtcOffer(chosen, forceSwitchDirection)
        }
    }

    private fun beginWebRtcOffer(display: RemoteDisplayInfo, forceSwitch: Boolean) {
        if (!active) return
        currentDisplay = display
        forceSwitchDirection = forceSwitch
        overlayView.setCursorVisibilityState(display.cursorBaked, false)

        if (sessionId.isNotEmpty()) {
            api.deleteSession(baseUrl, sessionId)
            sessionId = ""
        }

        val s = store.settings
        val effCodec = codecOverride.ifEmpty { s.codec }
        val hostCap = when {
            display.refreshRate >= 110 -> 144
            display.refreshRate >= 82 -> 90
            else -> 60
        }
        val targetFps = minOf(s.fps, maxOf(s.fps, hostCap))

        overlayView.setVideoDimensions(display.pixelWidth, display.pixelHeight)
        currentStageLabel = "creating_offer"
        DiagnosticLogger.info(
            "RTC",
            "Requesting offer -> display='${display.name}' (${display.id}), ${display.pixelWidth}x${display.pixelHeight}@$targetFps, codec=$effCodec, engineReady=${rtcBridge.isEngineReady()}",
        )
        showConnectingCard("Đang thiết lập P2P WebRTC…", "${display.name} (${display.pixelWidth}×${display.pixelHeight})", false)
        scheduleStageWatchdog("Đang tạo WebRTC Offer trên engine", 8000L)

        rtcBridge.requestOffer(
            codecPref = effCodec,
            hdr = s.hdrEnabled && display.hdr,
            audio = s.audioEnabled,
            pixelWidth = display.pixelWidth,
            pixelHeight = display.pixelHeight,
            fps = targetFps,
            hostCodecs = hostStatus?.codecs ?: emptyList(),
        )
    }

    // ---- BridgeListener callbacks ----

    override fun onEngineReady() {
        DiagnosticLogger.info("SESSION", "WebRTC engine bridge ready (stage=$currentStageLabel)")
    }

    override fun onEngineError(context: String, error: String) {
        cancelStageWatchdog()
        showConnectingCard("Lỗi WebRTC ($context)", error, true)
    }

    override fun onOfferCreated(sdp: String, preferredCodec: String, hevcLevel: Int) {
        if (!active) return
        val gen = generation
        val disp = currentDisplay ?: return
        val s = store.settings
        val effCodec = codecOverride.ifEmpty { s.codec }

        currentStageLabel = "sending_offer"
        scheduleStageWatchdog("Đang gửi WebRTC Offer tới $hostName", 10000L)

        val offer = OfferParams(
            sdp = sdp,
            displayId = disp.id,
            clientId = store.clientId,
            fps = s.fps,
            maxBitrateMbps = activeMaxBitrateMbps,
            maxWidth = if (s.bitrateMode == "saver") 1920 else 0,
            maxHeight = if (s.bitrateMode == "saver") 1080 else 0,
            codec = effCodec,
            preferredCodec = preferredCodec,
            hevcLevel = hevcLevel,
            audio = s.audioEnabled,
            hdr = s.hdrEnabled && disp.hdr,
            showCursor = false,
            switchDirection = forceSwitchDirection,
        )

        api.sendOffer(baseUrl, offer) { ok, resp, err ->
            if (!active || gen != generation) return@sendOffer
            if (!ok || resp == null) {
                cancelStageWatchdog()
                when {
                    err.authRequired -> promptAuthToken(false)
                    err.code == "session-locked" -> promptUnlockPassword(false)
                    err.code == "reverse-control" -> promptReverseControl()
                    else -> showConnectingCard("Signaling WebRTC thất bại", err.message, true)
                }
                return@sendOffer
            }
            sessionId = resp.sessionId
            currentStageLabel = "ice_connecting"
            DiagnosticLogger.info("RTC", "Received SDP Answer (sessionId=${resp.sessionId}, len=${resp.answerSdp.length}), applying remote description")
            scheduleStageWatchdog("Đã trao đổi SDP, đang chờ WebRTC ICE & Video frame đầu tiên", 10000L)
            rtcBridge.setRemoteAnswer(resp.answerSdp)
            startHostStatsPolling()
        }
    }

    override fun onConnectionStateChanged(connState: String, iceState: String) {
        if (!active) return
        DiagnosticLogger.setSessionContext(baseUrl, hostStatus?.platform, "conn=$connState,ice=$iceState")
        if (connState == "connected") {
            currentStageLabel = "connected_waiting_frame"
            reconnectAttempt = 0
            reconnectRunnable?.let { mainHandler.removeCallbacks(it) }
            reconnectRunnable = null
        } else if (connState == "failed" || (connState == "disconnected" && iceState == "failed")) {
            cancelStageWatchdog()
            if (reconnectAttempt < 5) {
                val delayMs = 300L * (1 shl reconnectAttempt)
                reconnectAttempt++
                showConnectingCard("Mất kết nối tạm thời — đang tự kết nối lại…", "Lần thử $reconnectAttempt / 5", true)
                val r = Runnable { if (active) connectAndFetchStatus(false) }
                reconnectRunnable?.let { mainHandler.removeCallbacks(it) }
                reconnectRunnable = r
                mainHandler.postDelayed(r, delayMs)
            } else {
                showConnectingCard("Mất kết nối P2P", "WebRTC connection failed ($iceState)", true)
            }
        }
    }

    override fun onFirstFrameRendered(width: Int, height: Int) {
        if (!active) return
        cancelStageWatchdog()
        currentStageLabel = "streaming"
        DiagnosticLogger.setSessionContext(baseUrl, hostStatus?.platform, "streaming_${width}x$height")
        overlayView.setVideoDimensions(width, height)
        connectingCard.visibility = View.GONE
        revealToolbarTemporarily(2800)
        overlayView.tryUpdatePointerCapture(pointerCapturedPref)
    }

    override fun onVideoDimensionsChanged(width: Int, height: Int) {
        overlayView.setVideoDimensions(width, height)
    }

    override fun onHostBinaryMessage(data: ByteArray) {
        if (!active) return
        when (val msg = TailRemoteProtocol.decodeHostBinaryMessage(data)) {
            is TailRemoteProtocol.HostMessage.CursorEmbedded -> {
                overlayView.setCursorVisibilityState(msg.embedded, false)
            }
            is TailRemoteProtocol.HostMessage.CursorShape -> {
                overlayView.setCursorVisibilityState(false, msg.hidden)
            }
            is TailRemoteProtocol.HostMessage.ClipboardText -> {
                if (!store.settings.autoClipboardSync) return
                if (msg.fetchViaHttp) {
                    api.getClipboard(baseUrl) { ok, txt -> if (ok && txt.isNotEmpty()) writeLocalClipboard(txt) }
                } else if (msg.text.isNotEmpty()) {
                    writeLocalClipboard(msg.text)
                }
            }
            is TailRemoteProtocol.HostMessage.ClipboardFiles -> {
                pendingRemoteFiles = msg.files
                val names = msg.files.joinToString(", ") { it.name }
                showToast("PC đã copy ${msg.files.size} file: $names", true, 9000)
            }
            is TailRemoteProtocol.HostMessage.SasResult -> {
                if (!msg.ok) showToast("Bật Remote Unlock trên TailRemote host để gửi Ctrl+Alt+Del", false, 3500)
            }
            else -> {}
        }
    }

    override fun onHostTextMessage(text: String) {
        if (!active) return
        when (text) {
            "session-locked" -> promptUnlockPassword(false)
            "direction-switched", "session-replaced" -> showConnectingCard("Phiên kết nối đã kết thúc từ phía PC", text, true)
            "display-configuration-changed" -> {
                api.fetchStatus(baseUrl, 4000) { ok, st, _ ->
                    if (ok && st != null && active) hostStatus = st
                }
            }
        }
    }

    override fun onRtcStatsUpdated(stats: ClientRtcStats) {
        clientStats = stats
        refreshStatsText()
    }

    override fun onHevcFallbackRequested() {
        if (!active) return
        codecOverride = "H264"
        showToast("Đã chuyển tự động sang H.264 cho ổn định giải mã phần cứng", false, 4500)
        currentDisplay?.let { beginWebRtcOffer(it, false) }
    }

    // ---- RemoteInputOverlayView.InputSink ----

    override fun onReliablePacket(packet: ByteArray) = rtcBridge.sendReliableInputPacket(packet)
    override fun onUnreliableMousePacket(packet: ByteArray) = rtcBridge.sendUnreliableMousePacket(packet)

    override fun onMoonlightAction(action: RemoteInputOverlayView.MoonlightAction) {
        when (action) {
            RemoteInputOverlayView.MoonlightAction.TOGGLE_TOOLBAR -> {
                if (toolbarScroll.visibility == View.VISIBLE) hideToolbar() else revealToolbarTemporarily(4500)
            }
            RemoteInputOverlayView.MoonlightAction.DISCONNECT -> stopAndFinish()
            RemoteInputOverlayView.MoonlightAction.TOGGLE_STATS_HUD -> toggleStatsHud()
            RemoteInputOverlayView.MoonlightAction.TOGGLE_MUTE -> toggleAudioMute()
            RemoteInputOverlayView.MoonlightAction.TOGGLE_GRAB -> {
                pointerCapturedPref = !pointerCapturedPref
                overlayView.tryUpdatePointerCapture(pointerCapturedPref)
                showToast(if (pointerCapturedPref) "Đã bật Pointer Capture chuột ngoài" else "Đã tắt Pointer Capture", false, 2400)
            }
            RemoteInputOverlayView.MoonlightAction.NEXT_DISPLAY -> {
                val list = hostStatus?.displays ?: return
                if (list.size >= 2) {
                    val idx = list.indexOfFirst { it.id == currentDisplay?.id }
                    val next = list[(idx + 1) % list.size]
                    switchToDisplay(next)
                }
            }
            RemoteInputOverlayView.MoonlightAction.TYPE_CLIPBOARD -> typeLocalClipboard()
            RemoteInputOverlayView.MoonlightAction.DOWNLOAD_REMOTE_FILE -> downloadPendingFiles()
            RemoteInputOverlayView.MoonlightAction.TOGGLE_SWAP_CTRL_SUPER -> {
                val nxt = !overlayView.swapCtrlSuper
                overlayView.swapCtrlSuper = nxt
                store.updateSettings(store.settings.copy(swapCtrlSuper = nxt))
                showToast("Đảo Ctrl ↔ Win: ${if (nxt) "BẬT" else "TẮT"}", false, 2200)
            }
            RemoteInputOverlayView.MoonlightAction.REQUEST_KEYFRAME -> rtcBridge.sendControlText("request-keyframe")
            RemoteInputOverlayView.MoonlightAction.SEND_CTRL_ALT_DEL -> rtcBridge.sendControlText("sas")
            RemoteInputOverlayView.MoonlightAction.OPEN_LOGS -> openLogViewer()
        }
    }

    override fun onStickyModifiersChanged(stickyMask: Int) {
        fun styleBtn(btn: Button, held: Boolean) {
            btn.background = GradientDrawable().apply {
                setColor(Color.parseColor(if (held) "#2563EB" else "#1E293B"))
                cornerRadius = dp(8).toFloat()
            }
        }
        styleBtn(ctrlToggleBtn, (stickyMask and TailRemoteProtocol.MOD_CTRL) != 0)
        styleBtn(altToggleBtn, (stickyMask and TailRemoteProtocol.MOD_ALT) != 0)
        styleBtn(shiftToggleBtn, (stickyMask and TailRemoteProtocol.MOD_SHIFT) != 0)
        styleBtn(winToggleBtn, (stickyMask and TailRemoteProtocol.MOD_META) != 0)
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        val code = event.keyCode
        // Allow hardware volume buttons & Android Back button to be processed by OS / OnBackPressedCallback
        if (code == KeyEvent.KEYCODE_VOLUME_UP ||
            code == KeyEvent.KEYCODE_VOLUME_DOWN ||
            code == KeyEvent.KEYCODE_VOLUME_MUTE ||
            code == KeyEvent.KEYCODE_BACK
        ) {
            return super.dispatchKeyEvent(event)
        }
        if (active && connectingCard.visibility != View.VISIBLE && overlayView.hasWindowFocus()) {
            if (overlayView.handleKeyEvent(event)) {
                return true
            }
        }
        return super.dispatchKeyEvent(event)
    }

    private fun startHostStatsPolling() {
        hostStatsRunnable?.let { mainHandler.removeCallbacks(it) }
        val r = object : Runnable {
            override fun run() {
                if (!active || sessionId.isEmpty()) return
                val sid = sessionId
                api.fetchSessionStats(baseUrl, sid) { ok, hStats ->
                    if (ok && hStats != null && active && sid == sessionId) {
                        val dFrames = hStats.framesEncoded - prevHostFrames
                        val dTime = hStats.totalEncodeTime - prevHostEncodeTime
                        if (dFrames > 0 && dTime >= 0) {
                            hostEncodeMsPerFrame = (dTime / dFrames) * 1000.0
                        }
                        prevHostFrames = hStats.framesEncoded
                        prevHostEncodeTime = hStats.totalEncodeTime
                        latestHostStats = hStats
                        refreshStatsText()
                    }
                }
                mainHandler.postDelayed(this, 2000L)
            }
        }
        hostStatsRunnable = r
        mainHandler.postDelayed(r, 2000L)
    }

    private fun refreshStatsText() {
        val s = clientStats
        val hStats = latestHostStats
        val hwStr = if (s.hwDecoder) "HW" else "SW"
        val rttStr = if (s.rttMs >= 0) "${"%.1f".format(s.rttMs)} ms" else "-"
        val hostLine = if (hStats != null && hStats.encoderImplementation.isNotEmpty()) {
            "\nHost : ${hStats.encoderImplementation} (${"%.1f".format(hostEncodeMsPerFrame)} ms/f)"
        } else {
            ""
        }
        statsHud.text = buildString {
            append("Video: ${s.codec.ifEmpty { "..." }} [$hwStr] · ${s.frameWidth}×${s.frameHeight} @ ${"%.1f".format(s.fps)} FPS")
            append("\nNet  : RTT $rttStr · ${"%.2f".format(s.bitrateMbps)} Mbps · Loss ${"%.1f".format(s.lossPct)}%")
            append("\nDrop : ${s.framesDropped} / Dec ${s.framesDecoded}")
            append(hostLine)
        }
    }

    private fun showConnectingCard(title: String, sub: String, showRetry: Boolean) {
        connectingTitle.text = title
        connectingSub.text = sub
        connectingSub.visibility = if (sub.isEmpty()) View.GONE else View.VISIBLE
        retryBtn.visibility = if (showRetry) View.VISIBLE else View.GONE
        copyLogBtn.visibility = if (showRetry) View.VISIBLE else View.GONE
        viewLogBtn.visibility = if (showRetry) View.VISIBLE else View.GONE
        connectingCard.visibility = View.VISIBLE
    }

    private fun showToast(msg: String, actionable: Boolean, durationMs: Long) {
        toastLabel.text = msg
        toastActionBtn.visibility = if (actionable && pendingRemoteFiles.isNotEmpty()) View.VISIBLE else View.GONE
        toastPill.visibility = View.VISIBLE
        hideToastRunnable?.let { mainHandler.removeCallbacks(it) }
        hideToastRunnable = Runnable { toastPill.visibility = View.GONE }.also {
            mainHandler.postDelayed(it, durationMs)
        }
    }

    private fun promptAuthToken(hadError: Boolean) {
        overlayView.releaseAllRemoteInputs()
        val input = EditText(this).apply {
            hint = "Mã truy cập 6 số hoặc Direct Token"
            inputType = InputType.TYPE_CLASS_TEXT
        }
        AlertDialog.Builder(this)
            .setTitle("Xác thực TailRemote")
            .setMessage(if (hadError) "Mã không đúng. Vui lòng nhập lại cho $hostName:" else "Nhập mã truy cập cho $hostName:")
            .setView(input)
            .setCancelable(false)
            .setPositiveButton("Xác thực") { _, _ ->
                val tok = input.text.toString().trim()
                if (tok.isEmpty()) {
                    stopAndFinish()
                } else {
                    val gen = generation
                    api.authenticate(baseUrl, tok) { ok, _ ->
                        if (!active || gen != generation) return@authenticate
                        if (ok) {
                            store.setHostSavedToken(baseUrl, tok)
                            connectAndFetchStatus(forceSwitchDirection)
                        } else {
                            promptAuthToken(true)
                        }
                    }
                }
            }
            .setNegativeButton("Hủy") { _, _ -> stopAndFinish() }
            .show()
    }

    private fun promptUnlockPassword(hadError: Boolean) {
        overlayView.releaseAllRemoteInputs()
        val input = EditText(this).apply {
            hint = "Mật khẩu đăng nhập OS trên PC"
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD
        }
        AlertDialog.Builder(this)
            .setTitle("Mở khóa màn hình PC")
            .setMessage(if (hadError) "Sai mật khẩu. Thử lại cho $hostName:" else "$hostName đang khóa màn hình. Nhập mật khẩu để mở:")
            .setView(input)
            .setPositiveButton("Mở khóa") { _, _ ->
                val pwd = input.text.toString()
                val gen = generation
                api.unlockSession(baseUrl, pwd) { ok, _ ->
                    if (!active || gen != generation) return@unlockSession
                    if (ok) connectAndFetchStatus(forceSwitchDirection)
                    else promptUnlockPassword(true)
                }
            }
            .setNegativeButton("Để sau") { _, _ ->
                showConnectingCard("Máy chủ đang bị khóa", "Mở khóa PC hoặc bấm Thử lại.", true)
            }
            .show()
    }

    private fun promptReverseControl() {
        AlertDialog.Builder(this)
            .setTitle("Đảo chiều điều khiển")
            .setMessage("$hostName hiện đang điều khiển thiết bị này. Ngắt phiên đó để giành quyền điều khiển?")
            .setPositiveButton("Đảo chiều ngay") { _, _ ->
                currentDisplay?.let { beginWebRtcOffer(it, true) }
            }
            .setNegativeButton("Hủy") { _, _ -> stopAndFinish() }
            .show()
    }

    private fun openLogViewer() {
        overlayView.releaseAllRemoteInputs()
        startActivity(Intent(this, LogViewerActivity::class.java))
    }

    private fun stopAndFinish() {
        if (!active && isFinishing) return
        active = false
        generation++
        cancelStageWatchdog()
        hostStatsRunnable?.let { mainHandler.removeCallbacks(it) }
        reconnectRunnable?.let { mainHandler.removeCallbacks(it) }
        cancelAutoHideToolbar()
        hideToastRunnable?.let { mainHandler.removeCallbacks(it) }
        overlayView.releaseAllRemoteInputs()
        overlayView.streamingActive = false
        rtcBridge.closePeerConnection()
        if (sessionId.isNotEmpty()) {
            api.deleteSession(baseUrl, sessionId)
            sessionId = ""
        }
        finish()
    }

    override fun onPause() {
        super.onPause()
        overlayView.releaseAllRemoteInputs()
    }

    override fun onResume() {
        super.onResume()
        hideSystemBars()
    }

    override fun onDestroy() {
        active = false
        generation++
        cancelStageWatchdog()
        hostStatsRunnable?.let { mainHandler.removeCallbacks(it) }
        reconnectRunnable?.let { mainHandler.removeCallbacks(it) }
        cancelAutoHideToolbar()
        hideToastRunnable?.let { mainHandler.removeCallbacks(it) }
        if (sessionId.isNotEmpty()) {
            api.deleteSession(baseUrl, sessionId)
            sessionId = ""
        }
        rtcBridge.detachWebView()
        try {
            (webView.parent as? ViewGroup)?.removeView(webView)
            webView.destroy()
        } catch (_: Throwable) {
        }
        super.onDestroy()
    }
}
