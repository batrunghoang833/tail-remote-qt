package io.github.tailremoteqt.rtc

import android.content.Context
import android.os.Handler
import android.os.Looper
import android.util.Base64
import android.webkit.JavascriptInterface
import android.webkit.WebView
import androidx.webkit.WebViewAssetLoader
import io.github.tailremoteqt.diag.DiagnosticLogger
import org.json.JSONArray
import org.json.JSONObject
import java.util.concurrent.CopyOnWriteArrayList

data class ClientRtcStats(
    val codec: String = "",
    val decoderImplementation: String = "",
    val hwDecoder: Boolean = false,
    val frameWidth: Int = 0,
    val frameHeight: Int = 0,
    val fps: Double = 0.0,
    val rttMs: Double = -1.0,
    val bitrateMbps: Double = 0.0,
    val lossPct: Double = 0.0,
    val framesDecoded: Long = 0,
    val framesDropped: Long = 0,
    val iceState: String = "",
    val connState: String = "",
)

/**
 * In-process bridge between Android Kotlin and WebRTC JS running inside Chromium System WebView.
 * Serves engine.html via androidx.webkit.WebViewAssetLoader (https://appassets.androidplatform.net)
 * so WebRTC ALWAYS runs inside a verified HTTPS Secure Context with zero 127.0.0.1 TCP/WS sockets
 * or Xiaomi/VPN cleartext localhost interference.
 */
class WebRtcBridge(
    context: Context,
    private val listener: BridgeListener,
) {
    interface BridgeListener {
        fun onEngineReady()
        fun onOfferCreated(sdp: String, preferredCodec: String, hevcLevel: Int)
        fun onConnectionStateChanged(connState: String, iceState: String)
        fun onFirstFrameRendered(width: Int, height: Int)
        fun onVideoDimensionsChanged(width: Int, height: Int)
        fun onHostBinaryMessage(data: ByteArray)
        fun onHostTextMessage(text: String)
        fun onRtcStatsUpdated(stats: ClientRtcStats)
        fun onHevcFallbackRequested()
        fun onEngineError(context: String, error: String)
    }

    companion object {
        const val ENGINE_URL = "https://appassets.androidplatform.net/assets/engine.html"
    }

    val assetLoader: WebViewAssetLoader = WebViewAssetLoader.Builder()
        .addPathHandler("/assets/", WebViewAssetLoader.AssetsPathHandler(context.applicationContext))
        .build()

    private val mainHandler = Handler(Looper.getMainLooper())
    private val pendingCommands = CopyOnWriteArrayList<JSONObject>()
    @Volatile
    private var webView: WebView? = null
    @Volatile
    private var engineReady = false

    fun attachWebView(wv: WebView) {
        webView = wv
        wv.addJavascriptInterface(JsBridgeObject(), "AndroidRtcBridge")
    }

    fun detachWebView() {
        engineReady = false
        pendingCommands.clear()
        webView = null
    }

    fun isEngineReady(): Boolean = engineReady

    fun requestOffer(
        codecPref: String,
        hdr: Boolean,
        audio: Boolean,
        pixelWidth: Int,
        pixelHeight: Int,
        fps: Int,
        hostCodecs: List<String>,
    ) {
        val arr = JSONArray()
        hostCodecs.forEach { arr.put(it) }
        sendJsonCommand(
            JSONObject().apply {
                put("cmd", "createOffer")
                put("codec", codecPref)
                put("hdr", hdr)
                put("audio", audio)
                put("pixelWidth", pixelWidth)
                put("pixelHeight", pixelHeight)
                put("fps", fps)
                put("hostCodecs", arr)
            },
        )
    }

    fun setRemoteAnswer(answerSdp: String) {
        sendJsonCommand(
            JSONObject().apply {
                put("cmd", "setAnswer")
                put("sdp", answerSdp)
            },
        )
    }

    fun sendControlText(text: String) {
        sendJsonCommand(
            JSONObject().apply {
                put("cmd", "sendControlText")
                put("text", text)
            },
        )
    }

    fun setAudioMuted(muted: Boolean) {
        sendJsonCommand(
            JSONObject().apply {
                put("cmd", "setMuted")
                put("muted", muted)
            },
        )
    }

    fun setScaleMode(mode: String) {
        sendJsonCommand(
            JSONObject().apply {
                put("cmd", "setScaleMode")
                put("mode", mode)
            },
        )
    }

    fun closePeerConnection() {
        sendJsonCommand(JSONObject().apply { put("cmd", "closeSession") })
    }

    fun sendReliableInputPacket(packet: ByteArray) {
        sendBinaryChannelPacket(1, packet)
    }

    fun sendUnreliableMousePacket(packet: ByteArray) {
        sendBinaryChannelPacket(0, packet)
    }

    private fun sendBinaryChannelPacket(channel: Int, packet: ByteArray) {
        val wv = webView ?: return
        if (!engineReady || packet.isEmpty()) return
        val b64 = Base64.encodeToString(packet, Base64.NO_WRAP)
        val js = "window.__trBin && window.__trBin($channel,'$b64');"
        if (Looper.myLooper() == Looper.getMainLooper()) {
            wv.evaluateJavascript(js, null)
        } else {
            mainHandler.post { webView?.evaluateJavascript(js, null) }
        }
    }

    private fun sendJsonCommand(cmd: JSONObject) {
        if (!engineReady || webView == null) {
            pendingCommands.add(cmd)
            DiagnosticLogger.info("RTC", "Queued command '${cmd.optString("cmd")}' waiting for WebView engineReady")
            return
        }
        dispatchCommandToJs(cmd)
    }

    private fun dispatchCommandToJs(cmd: JSONObject) {
        val wv = webView ?: return
        val quoted = JSONObject.quote(cmd.toString())
        val js = "window.__trCmd && window.__trCmd($quoted);"
        if (Looper.myLooper() == Looper.getMainLooper()) {
            wv.evaluateJavascript(js, null)
        } else {
            mainHandler.post { webView?.evaluateJavascript(js, null) }
        }
    }

    private fun flushPendingCommands() {
        val queued = pendingCommands.toList()
        pendingCommands.clear()
        for (cmd in queued) {
            dispatchCommandToJs(cmd)
        }
    }

    private inner class JsBridgeObject {
        @JavascriptInterface
        fun onJsEngineReady() {
            mainHandler.post {
                if (!engineReady) {
                    engineReady = true
                    DiagnosticLogger.info("RTC", "WebView WebRTC engine ready")
                    flushPendingCommands()
                    listener.onEngineReady()
                }
            }
        }

        @JavascriptInterface
        fun postEventJson(message: String) {
            handleJsonEvent(message)
        }

        @JavascriptInterface
        fun postHostBinaryBase64(b64: String) {
            try {
                val bytes = Base64.decode(b64, Base64.DEFAULT)
                if (bytes.isNotEmpty()) {
                    mainHandler.post { listener.onHostBinaryMessage(bytes) }
                }
            } catch (t: Throwable) {
                DiagnosticLogger.warn("RTC", "Invalid host binary base64: ${t.message}")
            }
        }
    }

    private fun handleJsonEvent(message: String) {
        val obj = try {
            JSONObject(message)
        } catch (_: Throwable) {
            return
        }
        when (obj.optString("event")) {
            "offerCreated" -> {
                val sdp = obj.optString("sdp")
                val prefCodec = obj.optString("preferredCodec")
                val hevcLvl = obj.optInt("hevcLevel", 0)
                DiagnosticLogger.info("RTC", "WebRTC Offer generated (preferredCodec=$prefCodec, hevcLevel=$hevcLvl, sdpLen=${sdp.length})")
                mainHandler.post { listener.onOfferCreated(sdp, prefCodec, hevcLvl) }
            }
            "connState" -> {
                val conn = obj.optString("conn")
                val ice = obj.optString("ice")
                val diag = obj.optString("diag")
                when {
                    conn == "failed" || ice == "failed" ->
                        DiagnosticLogger.error("RTC", "PeerConnection FAILED (conn=$conn, ice=$ice${if (diag.isNotEmpty()) ", $diag" else ""})")
                    conn == "disconnected" ->
                        DiagnosticLogger.warn("RTC", "PeerConnection disconnected (conn=$conn, ice=$ice${if (diag.isNotEmpty()) ", $diag" else ""})")
                    else ->
                        DiagnosticLogger.info("RTC", "State -> conn=$conn, ice=$ice${if (diag.isNotEmpty()) " ($diag)" else ""}")
                }
                mainHandler.post { listener.onConnectionStateChanged(conn, ice) }
            }
            "firstFrame" -> {
                val w = obj.optInt("width", 1920)
                val h = obj.optInt("height", 1080)
                DiagnosticLogger.info("RTC", "First video frame decoded & rendered (${w}x$h)")
                mainHandler.post { listener.onFirstFrameRendered(w, h) }
            }
            "videoResize" -> {
                val w = obj.optInt("width", 1920)
                val h = obj.optInt("height", 1080)
                mainHandler.post { listener.onVideoDimensionsChanged(w, h) }
            }
            "hostText" -> {
                val txt = obj.optString("text")
                DiagnosticLogger.info("HOST", "Host control message: $txt")
                mainHandler.post { listener.onHostTextMessage(txt) }
            }
            "rtcStats" -> {
                val st = ClientRtcStats(
                    codec = obj.optString("codec"),
                    decoderImplementation = obj.optString("decoder"),
                    hwDecoder = obj.optBoolean("hw", false),
                    frameWidth = obj.optInt("width", 0),
                    frameHeight = obj.optInt("height", 0),
                    fps = obj.optDouble("fps", 0.0),
                    rttMs = obj.optDouble("rttMs", -1.0),
                    bitrateMbps = obj.optDouble("bitrateMbps", 0.0),
                    lossPct = obj.optDouble("lossPct", 0.0),
                    framesDecoded = obj.optLong("framesDecoded", 0),
                    framesDropped = obj.optLong("framesDropped", 0),
                    iceState = obj.optString("ice"),
                    connState = obj.optString("conn"),
                )
                if (st.lossPct >= 5.0) {
                    DiagnosticLogger.warn("RTC", "High packet loss detected: ${"%.1f".format(st.lossPct)}% (RTT ${"%.1f".format(st.rttMs)} ms)")
                }
                mainHandler.post { listener.onRtcStatsUpdated(st) }
            }
            "hevcFallback" -> {
                DiagnosticLogger.warn("RTC", "HEVC packets received with 0 decoded frames — triggering H.264 fallback")
                mainHandler.post { listener.onHevcFallbackRequested() }
            }
            "diagLog" -> {
                val lvl = obj.optString("level")
                val msg = obj.optString("msg")
                when (lvl) {
                    "error" -> DiagnosticLogger.error("RTC-JS", msg)
                    "warn" -> DiagnosticLogger.warn("RTC-JS", msg)
                    else -> DiagnosticLogger.info("RTC-JS", msg)
                }
            }
            "error" -> {
                val ctx = obj.optString("context")
                val err = obj.optString("error")
                DiagnosticLogger.error("RTC", "$ctx: $err")
                mainHandler.post { listener.onEngineError(ctx, err) }
            }
        }
    }
}
