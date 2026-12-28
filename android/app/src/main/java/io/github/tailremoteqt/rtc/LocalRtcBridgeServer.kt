package io.github.tailremoteqt.rtc

import android.os.Handler
import android.os.Looper
import io.github.tailremoteqt.diag.DiagnosticLogger
import org.json.JSONArray
import org.json.JSONObject
import java.io.BufferedInputStream
import java.io.ByteArrayOutputStream
import java.io.EOFException
import java.io.InputStream
import java.io.OutputStream
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.security.MessageDigest
import java.util.Base64
import java.util.UUID
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.atomic.AtomicBoolean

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
 * Embedded loopback HTTP + RFC6455 binary WebSocket server bound strictly to 127.0.0.1.
 * Mirrors Desktop LocalRtcBridge so Android Chromium System WebView executes WebRTC
 * cleanly inside a trustworthy 127.0.0.1 origin with zero external network overhead.
 */
class LocalRtcBridgeServer(
    private val engineHtmlBytes: ByteArray,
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
    }

    private val secret: String = UUID.randomUUID().toString().replace("-", "")
    private val mainHandler = Handler(Looper.getMainLooper())
    private val running = AtomicBoolean(false)
    private val writeLock = Any()
    private val pendingCommands = CopyOnWriteArrayList<JSONObject>()

    private var httpServer: ServerSocket? = null
    private var wsServer: ServerSocket? = null
    @Volatile
    private var wsOutput: OutputStream? = null
    @Volatile
    private var wsClientSocket: Socket? = null

    fun start(): Boolean {
        if (running.get()) return true
        return try {
            val loopback = InetAddress.getByName("127.0.0.1")
            httpServer = ServerSocket(0, 16, loopback)
            wsServer = ServerSocket(0, 16, loopback)
            running.set(true)

            Thread({ acceptHttpLoop() }, "TailRemoteHttpBridge").apply { isDaemon = true }.start()
            Thread({ acceptWsLoop() }, "TailRemoteWsBridge").apply { isDaemon = true }.start()
            true
        } catch (t: Throwable) {
            DiagnosticLogger.error("RTC", "Failed starting LocalRtcBridgeServer: ${t.message}")
            stop()
            false
        }
    }

    fun stop() {
        running.set(false)
        closeActiveWsClient()
        try { httpServer?.close() } catch (_: Throwable) {}
        try { wsServer?.close() } catch (_: Throwable) {}
        httpServer = null
        wsServer = null
    }

    fun enginePageUrl(): String {
        val hp = httpServer?.localPort ?: 0
        val wp = wsServer?.localPort ?: 0
        return "http://127.0.0.1:$hp/engine.html?token=$secret&ws=$wp"
    }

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
        sendJsonCommand(JSONObject().apply {
            put("cmd", "setAnswer")
            put("sdp", answerSdp)
        })
    }

    fun sendControlText(text: String) {
        sendJsonCommand(JSONObject().apply {
            put("cmd", "sendControlText")
            put("text", text)
        })
    }

    fun setAudioMuted(muted: Boolean) {
        sendJsonCommand(JSONObject().apply {
            put("cmd", "setMuted")
            put("muted", muted)
        })
    }

    fun setScaleMode(mode: String) {
        sendJsonCommand(JSONObject().apply {
            put("cmd", "setScaleMode")
            put("mode", mode)
        })
    }

    fun closePeerConnection() {
        sendJsonCommand(JSONObject().apply { put("cmd", "closeSession") })
    }

    fun sendReliableInputPacket(packet: ByteArray) {
        if (packet.isEmpty()) return
        val frame = ByteArray(1 + packet.size)
        frame[0] = 1
        System.arraycopy(packet, 0, frame, 1, packet.size)
        sendWsFrame(opcode = 0x2, payload = frame)
    }

    fun sendUnreliableMousePacket(packet: ByteArray) {
        if (packet.isEmpty()) return
        val frame = ByteArray(1 + packet.size)
        frame[0] = 0
        System.arraycopy(packet, 0, frame, 1, packet.size)
        sendWsFrame(opcode = 0x2, payload = frame)
    }

    private fun sendJsonCommand(cmd: JSONObject) {
        if (wsOutput == null) {
            pendingCommands.add(cmd)
            return
        }
        sendWsFrame(opcode = 0x1, payload = cmd.toString().toByteArray(Charsets.UTF_8))
    }

    private fun closeActiveWsClient() {
        synchronized(writeLock) {
            try { wsOutput?.close() } catch (_: Throwable) {}
            try { wsClientSocket?.close() } catch (_: Throwable) {}
            wsOutput = null
            wsClientSocket = null
        }
    }

    private fun sendWsFrame(opcode: Int, payload: ByteArray) {
        synchronized(writeLock) {
            val out = wsOutput ?: return
            try {
                writeUnmaskedWsFrame(out, opcode, payload)
                out.flush()
            } catch (_: Throwable) {
                closeActiveWsClient()
            }
        }
    }

    private fun acceptHttpLoop() {
        val srv = httpServer ?: return
        while (running.get() && !srv.isClosed) {
            try {
                val sock = srv.accept()
                Thread({ handleHttpClient(sock) }, "TailRemoteHttpClient").apply { isDaemon = true }.start()
            } catch (_: Throwable) {
                if (!running.get()) break
            }
        }
    }

    private fun handleHttpClient(sock: Socket) {
        sock.use { s ->
            s.soTimeout = 5000
            s.tcpNoDelay = true
            val reader = BufferedInputStream(s.getInputStream())
            val firstLine = readHttpRequestFirstLine(reader)
            val out = s.getOutputStream()

            if (firstLine.contains("favicon")) {
                out.write("HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n".toByteArray())
                out.flush()
                return
            }
            if (!firstLine.contains(secret)) {
                out.write("HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n".toByteArray())
                out.flush()
                return
            }

            val headers = "HTTP/1.1 200 OK\r\n" +
                "Content-Type: text/html; charset=utf-8\r\n" +
                "Cache-Control: no-store\r\n" +
                "Content-Length: ${engineHtmlBytes.size}\r\n" +
                "Connection: close\r\n\r\n"
            out.write(headers.toByteArray(Charsets.US_ASCII))
            out.write(engineHtmlBytes)
            out.flush()
        }
    }

    private fun acceptWsLoop() {
        val srv = wsServer ?: return
        while (running.get() && !srv.isClosed) {
            try {
                val sock = srv.accept()
                Thread({ handleWsClient(sock) }, "TailRemoteWsClient").apply { isDaemon = true }.start()
            } catch (_: Throwable) {
                if (!running.get()) break
            }
        }
    }

    private fun handleWsClient(sock: Socket) {
        try {
            sock.tcpNoDelay = true
            val input = BufferedInputStream(sock.getInputStream(), 16384)
            val out = sock.getOutputStream()

            val headerLines = readHttpHeaders(input)
            val requestLine = headerLines.firstOrNull() ?: ""
            if (!requestLine.contains(secret)) {
                out.write("HTTP/1.1 403 Forbidden\r\nConnection: close\r\n\r\n".toByteArray())
                out.flush()
                sock.close()
                return
            }

            var wsKey = ""
            for (line in headerLines) {
                val colon = line.indexOf(':')
                if (colon > 0 && line.substring(0, colon).trim().equals("Sec-WebSocket-Key", ignoreCase = true)) {
                    wsKey = line.substring(colon + 1).trim()
                }
            }
            if (wsKey.isEmpty()) {
                sock.close()
                return
            }

            val accept = computeWsAccept(wsKey)
            val response = "HTTP/1.1 101 Switching Protocols\r\n" +
                "Upgrade: websocket\r\n" +
                "Connection: Upgrade\r\n" +
                "Sec-WebSocket-Accept: $accept\r\n\r\n"
            out.write(response.toByteArray(Charsets.US_ASCII))
            out.flush()

            closeActiveWsClient()
            synchronized(writeLock) {
                wsClientSocket = sock
                wsOutput = out
                val queued = pendingCommands.toList()
                pendingCommands.clear()
                for (cmd in queued) {
                    writeUnmaskedWsFrame(out, 0x1, cmd.toString().toByteArray(Charsets.UTF_8))
                }
                out.flush()
            }

            mainHandler.post { listener.onEngineReady() }

            readWsFramesLoop(input)
        } catch (_: Throwable) {
        } finally {
            if (wsClientSocket == sock) {
                closeActiveWsClient()
            } else {
                try { sock.close() } catch (_: Throwable) {}
            }
        }
    }

    private fun readWsFramesLoop(input: InputStream) {
        var fragOpcode = -1
        val fragBuffer = ByteArrayOutputStream()

        while (running.get()) {
            val frame = readNextWsFrame(input) ?: break
            when (frame.opcode) {
                0x8 -> { // Close
                    sendWsFrame(0x8, ByteArray(0))
                    break
                }
                0x9 -> { // Ping -> Pong
                    sendWsFrame(0xA, frame.payload)
                }
                0xA -> { // Pong -> ignore
                }
                0x0 -> { // Continuation
                    fragBuffer.write(frame.payload)
                    if (frame.fin) {
                        val full = fragBuffer.toByteArray()
                        fragBuffer.reset()
                        dispatchWsPayload(fragOpcode, full)
                        fragOpcode = -1
                    }
                }
                0x1, 0x2 -> {
                    if (frame.fin) {
                        dispatchWsPayload(frame.opcode, frame.payload)
                    } else {
                        fragOpcode = frame.opcode
                        fragBuffer.reset()
                        fragBuffer.write(frame.payload)
                    }
                }
            }
        }
    }

    private fun dispatchWsPayload(opcode: Int, payload: ByteArray) {
        if (opcode == 0x2) {
            if (payload.isNotEmpty()) {
                mainHandler.post { listener.onHostBinaryMessage(payload) }
            }
            return
        }
        if (opcode == 0x1) {
            val msgStr = String(payload, Charsets.UTF_8)
            handleJsonEvent(msgStr)
        }
    }

    private fun handleJsonEvent(message: String) {
        val obj = try { JSONObject(message) } catch (_: Throwable) { return }
        when (obj.optString("event")) {
            "offerCreated" -> {
                val sdp = obj.optString("sdp")
                val prefCodec = obj.optString("preferredCodec")
                val hevcLvl = obj.optInt("hevcLevel", 0)
                DiagnosticLogger.info("RTC", "WebRTC Offer generated (preferredCodec=$prefCodec, hevcLevel=$hevcLvl)")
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
                        DiagnosticLogger.info("RTC", "State -> conn=$conn, ice=$ice")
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
            }
        }
    }

    companion object {
        data class WsFrame(val fin: Boolean, val opcode: Int, val payload: ByteArray)

        fun computeWsAccept(clientKey: String): String {
            val sha1 = MessageDigest.getInstance("SHA-1")
                .digest((clientKey.trim() + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").toByteArray(Charsets.US_ASCII))
            return Base64.getEncoder().encodeToString(sha1)
        }

        fun writeUnmaskedWsFrame(out: OutputStream, opcode: Int, payload: ByteArray) {
            out.write(0x80 or (opcode and 0x0F))
            val len = payload.size
            when {
                len <= 125 -> out.write(len)
                len <= 65535 -> {
                    out.write(126)
                    out.write((len ushr 8) and 0xFF)
                    out.write(len and 0xFF)
                }
                else -> {
                    out.write(127)
                    val lenLong = len.toLong()
                    for (shift in 56 downTo 0 step 8) {
                        out.write(((lenLong ushr shift) and 0xFF).toInt())
                    }
                }
            }
            if (len > 0) {
                out.write(payload)
            }
        }

        fun readNextWsFrame(input: InputStream): WsFrame? {
            val b0 = input.read()
            if (b0 < 0) return null
            val b1 = input.read()
            if (b1 < 0) return null

            val fin = (b0 and 0x80) != 0
            val opcode = b0 and 0x0F
            val masked = (b1 and 0x80) != 0
            var len = (b1 and 0x7F).toLong()

            if (len == 126L) {
                val h = readExactByte(input)
                val l = readExactByte(input)
                len = ((h shl 8) or l).toLong()
            } else if (len == 127L) {
                len = 0L
                for (i in 0 until 8) {
                    len = (len shl 8) or readExactByte(input).toLong()
                }
            }
            if (len < 0 || len > 32L * 1024L * 1024L) {
                throw IllegalStateException("Oversized WS frame: $len")
            }

            val mask = if (masked) ByteArray(4).also { readFully(input, it) } else null
            val payload = ByteArray(len.toInt())
            readFully(input, payload)
            if (mask != null) {
                for (i in payload.indices) {
                    payload[i] = (payload[i].toInt() xor mask[i % 4].toInt()).toByte()
                }
            }
            return WsFrame(fin, opcode, payload)
        }

        private fun readExactByte(input: InputStream): Int {
            val v = input.read()
            if (v < 0) throw EOFException("Unexpected EOF reading WS frame")
            return v and 0xFF
        }

        private fun readFully(input: InputStream, buf: ByteArray) {
            var off = 0
            while (off < buf.size) {
                val n = input.read(buf, off, buf.size - off)
                if (n < 0) throw EOFException("Unexpected EOF reading WS payload")
                off += n
            }
        }

        private fun readHttpRequestFirstLine(input: InputStream): String {
            val headers = readHttpHeaders(input)
            return headers.firstOrNull() ?: ""
        }

        private fun readHttpHeaders(input: InputStream): List<String> {
            val lines = mutableListOf<String>()
            val cur = ByteArrayOutputStream()
            while (true) {
                val b = input.read()
                if (b < 0) break
                if (b == '\n'.code) {
                    val line = cur.toString("ISO-8859-1").trimEnd('\r')
                    cur.reset()
                    if (line.isEmpty()) break
                    lines.add(line)
                    if (lines.size > 64) break
                } else {
                    cur.write(b)
                    if (cur.size() > 8192) break
                }
            }
            return lines
        }
    }
}
