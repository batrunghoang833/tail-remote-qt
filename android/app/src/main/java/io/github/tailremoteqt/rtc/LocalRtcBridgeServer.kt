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

            val htmlBytes = ENGINE_HTML.toByteArray(Charsets.UTF_8)
            val headers = "HTTP/1.1 200 OK\r\n" +
                "Content-Type: text/html; charset=utf-8\r\n" +
                "Cache-Control: no-store\r\n" +
                "Content-Length: ${htmlBytes.size}\r\n" +
                "Connection: close\r\n\r\n"
            out.write(headers.toByteArray(Charsets.US_ASCII))
            out.write(htmlBytes)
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

        private const val ENGINE_HTML = """<!doctype html>
<html>
<head>
<meta charset="utf-8"/>
<meta name="viewport" content="width=device-width, initial-scale=1.0, user-scalable=no"/>
<style>
  * { box-sizing: border-box; margin: 0; padding: 0; user-select: none; -webkit-user-select: none; }
  html, body {
    width: 100%; height: 100%; overflow: hidden;
    background: #07080b;
    display: flex; align-items: center; justify-content: center;
  }
  video#screen {
    width: 100%; height: 100%;
    object-fit: contain;
    background: #07080b;
    pointer-events: none;
  }
  body.scale-stretch video#screen { object-fit: fill; }
  body.scale-actual video#screen { object-fit: none; width: auto; height: auto; }
</style>
</head>
<body>
<video id="screen" autoplay playsinline></video>
<script>
(() => {
  const params = new URLSearchParams(location.search);
  const token = params.get("token") || "";
  const wsPort = params.get("ws") || "";
  const video = document.getElementById("screen");

  let ws = null;
  let pc = null;
  let inputCh = null;
  let mouseCh = null;
  let mediaStream = null;
  let videoReceiver = null;
  let firstFrameSent = false;
  let mutedPref = false;
  let scaleMode = "fit";
  let statsTimer = null;
  let prevStats = null;
  let activeCodecPref = "auto";
  let hostSupportsH264 = true;
  let zeroDecodeStreak = 0;

  const H264_LEVELS = [
    [31, 3600, 108000], [32, 5120, 216000], [40, 8192, 245760],
    [42, 8704, 522240], [50, 22080, 589824], [51, 36864, 983040], [52, 36864, 2073600]
  ];
  const HEVC_LEVELS = [
    [60, 122880, 3686400], [63, 245760, 7372800], [90, 552960, 16588800],
    [93, 983040, 33177600], [120, 2228224, 66846720], [123, 2228224, 133693440],
    [150, 8912896, 267386880], [153, 8912896, 534773760], [156, 8912896, 1069547520],
    [180, 35651584, 1069547520]
  ];

  function sendEvent(obj) {
    if (ws && ws.readyState === WebSocket.OPEN) {
      ws.send(JSON.stringify(obj));
    }
  }

  window.addEventListener("error", (ev) => {
    sendEvent({ event: "diagLog", level: "error", msg: `Uncaught JS error: ${ev.message} (${ev.filename}:${ev.lineno})` });
  });
  window.addEventListener("unhandledrejection", (ev) => {
    sendEvent({ event: "diagLog", level: "error", msg: `Unhandled promise rejection: ${String(ev.reason?.message || ev.reason)}` });
  });

  async function collectIceSummary(peer) {
    if (!peer) return "";
    try {
      const stats = await peer.getStats();
      const locals = new Set();
      const remotes = new Set();
      let rxBytes = 0, decFrames = 0;
      for (const s of stats.values()) {
        if (s.type === "local-candidate") locals.add(`${s.candidateType || "?"}/${s.protocol || "?"}`);
        else if (s.type === "remote-candidate") remotes.add(`${s.candidateType || "?"}/${s.protocol || "?"}`);
        else if (s.type === "inbound-rtp" && (s.kind === "video" || s.mediaType === "video")) {
          rxBytes = s.bytesReceived || 0;
          decFrames = s.framesDecoded || 0;
        }
      }
      return `rxBytes=${rxBytes}, decFrames=${decFrames}, local=[${[...locals].join("+")}], remote=[${[...remotes].join("+")}]`;
    } catch {
      return "";
    }
  }

  function applyActualSizing() {
    if (scaleMode === "actual" && video.videoWidth > 0 && video.videoHeight > 0) {
      const dpr = window.devicePixelRatio || 1;
      video.style.width = (video.videoWidth / dpr) + "px";
      video.style.height = (video.videoHeight / dpr) + "px";
    } else {
      video.style.width = "";
      video.style.height = "";
    }
  }

  function setScale(mode) {
    scaleMode = mode || "fit";
    document.body.classList.toggle("scale-stretch", scaleMode === "stretch");
    document.body.classList.toggle("scale-actual", scaleMode === "actual");
    applyActualSizing();
  }
  window.addEventListener("resize", applyActualSizing);

  function enhanceOpusStereo(sdp) {
    const lines = sdp.split("\r\n");
    const out = [];
    for (let i = 0; i < lines.length;) {
      if (!lines[i].startsWith("m=audio ")) { out.push(lines[i++]); continue; }
      let end = i + 1;
      while (end < lines.length && !lines[end].startsWith("m=")) end++;
      const sec = lines.slice(i, end);
      const opusPts = new Set();
      const fmtpPts = new Set();
      for (const l of sec) {
        const m = /^a=rtpmap:(\d+)\s+opus\/48000\/2\b/i.exec(l);
        if (m) opusPts.add(m[1]);
      }
      for (const l of sec) {
        const m = /^a=fmtp:(\d+)\s+/i.exec(l);
        if (m && opusPts.has(m[1])) fmtpPts.add(m[1]);
      }
      for (const l of sec) {
        const m = /^a=fmtp:(\d+)\s+(.*)$/i.exec(l);
        if (m && opusPts.has(m[1])) {
          const rest = m[2].trim();
          if (/(?:^|;)\s*stereo=/i.test(rest)) out.push(l);
          else out.push(`a=fmtp:${m[1]} ${rest}${rest.endsWith(";") || !rest ? "" : ";"}stereo=1`);
          continue;
        }
        out.push(l);
        const rm = /^a=rtpmap:(\d+)\s+opus\/48000\/2\b/i.exec(l);
        if (rm && !fmtpPts.has(rm[1])) out.push(`a=fmtp:${rm[1]} stereo=1`);
      }
      i = end;
    }
    return out.join("\r\n");
  }

  function upgradeVideoSdpLevels(sdp, pixelWidth, pixelHeight, fps) {
    const mbW = Math.ceil(pixelWidth / 16);
    const mbH = Math.ceil(pixelHeight / 16);
    const mbs = mbW * mbH;
    let h264Level = 52;
    for (const [lvl, maxFs, maxMbPs] of H264_LEVELS) {
      if (mbs <= maxFs && mbs * fps <= maxMbPs) { h264Level = lvl; break; }
    }
    const h264Hex = h264Level.toString(16).padStart(2, "0");

    const px = pixelWidth * pixelHeight;
    let hevcLevel = 153;
    for (const [lvl, maxLuma, maxLumaPs] of HEVC_LEVELS) {
      if (px <= maxLuma && px * fps <= maxLumaPs) { hevcLevel = lvl; break; }
    }

    let modified = sdp.split("\r\n").map(line => {
      if (line.startsWith("a=fmtp:") && line.includes("packetization-mode=1")) {
        return line.replace(/profile-level-id=((?:42e0|4d00|4d40|640c|6400))([0-9a-f]{2})\b/i,
          (full, prefix, curHex) => parseInt(curHex, 16) < h264Level ? `profile-level-id=${prefix}${h264Hex}` : full);
      }
      return line;
    }).join("\r\n");

    const hevcPts = new Set([...modified.matchAll(/^a=rtpmap:(\d+)\s+(?:H265|HEVC)\/90000\b/gim)].map(m => m[1]));
    if (hevcPts.size > 0 && hevcLevel > 93) {
      const lines = modified.split("\r\n");
      const hasFmtp = new Set();
      for (const l of lines) {
        const m = /^a=fmtp:(\d+)\s+/.exec(l);
        if (m && hevcPts.has(m[1])) hasFmtp.add(m[1]);
      }
      const out = [];
      for (const l of lines) {
        const fm = /^a=fmtp:(\d+)\s+(.*)$/.exec(l);
        if (fm && hevcPts.has(fm[1])) {
          if (/\blevel-id=\d+\b/i.test(l)) {
            out.push(l.replace(/\blevel-id=(\d+)\b/i, (m, cur) => Number(cur) < hevcLevel ? `level-id=${hevcLevel}` : m));
          } else {
            out.push(`${l};level-id=${hevcLevel}`);
          }
          continue;
        }
        out.push(l);
        const rm = /^a=rtpmap:(\d+)\s+(?:H265|HEVC)\/90000\b/i.exec(l);
        if (rm && hevcPts.has(rm[1]) && !hasFmtp.has(rm[1])) {
          out.push(`a=fmtp:${rm[1]} level-id=${hevcLevel};tx-mode=SRST`);
        }
      }
      modified = out.join("\r\n");
    }

    return { sdp: enhanceOpusStereo(modified), hevcLevel: hevcPts.size > 0 ? hevcLevel : 0 };
  }

  async function hasHardwareOrSmoothHevc(w, h, fps) {
    const caps = RTCRtpReceiver.getCapabilities?.("video")?.codecs || [];
    const hasHevcCap = caps.some(c => c.mimeType.toLowerCase() === "video/h265");
    if (!hasHevcCap) return false;
    if (!navigator.mediaCapabilities?.decodingInfo) return true;
    try {
      const info = await navigator.mediaCapabilities.decodingInfo({
        type: "webrtc",
        video: {
          contentType: "video/H265;profile-id=1;tx-mode=SRST;level-id=123",
          width: Math.min(w, 1920),
          height: Math.min(h, 1080),
          framerate: Math.min(fps, 60),
          bitrate: 15000000
        }
      });
      return !!(info && info.supported && info.smooth);
    } catch {
      return false;
    }
  }

  function applyPlayoutDelay(delayMs) {
    if (!videoReceiver) return;
    if ("playoutDelayHint" in videoReceiver) {
      videoReceiver.playoutDelayHint = delayMs === null ? null : delayMs / 1000;
    }
    if ("jitterBufferTarget" in videoReceiver) {
      videoReceiver.jitterBufferTarget = delayMs;
    }
  }

  function notifyFirstFrameIfReady() {
    if (firstFrameSent) return;
    if (video.videoWidth > 0 && video.readyState >= 2) {
      firstFrameSent = true;
      applyActualSizing();
      const sendReady = () => {
        if (inputCh && inputCh.readyState === "open") inputCh.send("video-ready");
      };
      if (inputCh && inputCh.readyState === "open") sendReady();
      else if (inputCh) inputCh.addEventListener("open", sendReady, { once: true });
      sendEvent({ event: "firstFrame", width: video.videoWidth, height: video.videoHeight });
    }
  }

  video.addEventListener("loadeddata", notifyFirstFrameIfReady);
  video.addEventListener("playing", notifyFirstFrameIfReady);
  video.addEventListener("resize", () => {
    applyActualSizing();
    if (video.videoWidth > 0 && video.videoHeight > 0) {
      notifyFirstFrameIfReady();
      sendEvent({ event: "videoResize", width: video.videoWidth, height: video.videoHeight });
    }
  });

  function cleanupSession() {
    clearInterval(statsTimer); statsTimer = null;
    prevStats = null;
    videoReceiver = null;
    firstFrameSent = false;
    zeroDecodeStreak = 0;
    if (inputCh) { try { inputCh.onclose = null; inputCh.close(); } catch {} inputCh = null; }
    if (mouseCh) { try { mouseCh.onclose = null; mouseCh.close(); } catch {} mouseCh = null; }
    if (pc) { try { pc.onconnectionstatechange = null; pc.close(); } catch {} pc = null; }
    video.srcObject = null;
    mediaStream = null;
  }

  function startTelemetryAndJitterTuning() {
    clearInterval(statsTimer);
    statsTimer = setInterval(async () => {
      if (!pc) return;
      try {
        const report = await pc.getStats();
        let inbound = null;
        let pair = null;
        for (const s of report.values()) {
          if (s.type === "inbound-rtp" && (s.kind === "video" || s.mediaType === "video")) inbound = s;
          if (s.type === "candidate-pair" && (s.selected || (s.nominated && s.state === "succeeded"))) pair = s;
        }
        const rttMs = Number.isFinite(pair?.currentRoundTripTime) ? pair.currentRoundTripTime * 1000 : -1;
        if (rttMs >= 0) {
          if (rttMs < 3.5) applyPlayoutDelay(0);
          else if (rttMs < 15) applyPlayoutDelay(null);
          else if (rttMs < 80) applyPlayoutDelay(25);
          else applyPlayoutDelay(45);
        }

        if (!inbound) return;
        const codecMime = inbound.codecId ? (report.get(inbound.codecId)?.mimeType || "") : "";
        const codecShort = codecMime.includes("/") ? codecMime.split("/")[1].toUpperCase() : codecMime.toUpperCase();
        const now = inbound.timestamp || performance.now();
        const bytes = inbound.bytesReceived || 0;
        const recv = inbound.packetsReceived || 0;
        const lost = inbound.packetsLost || 0;

        let bitrateMbps = 0;
        let lossPct = 0;
        if (prevStats && now > prevStats.now) {
          const dt = (now - prevStats.now) / 1000;
          bitrateMbps = (8 * Math.max(0, bytes - prevStats.bytes)) / (1e6 * dt);
          const dRecv = Math.max(0, recv - prevStats.recv);
          const dLost = Math.max(0, lost - prevStats.lost);
          lossPct = (dRecv + dLost) > 0 ? (100 * dLost / (dRecv + dLost)) : 0;
        }
        prevStats = { now, bytes, recv, lost };

        const decoded = inbound.framesDecoded || 0;
        if (!firstFrameSent && recv > 25 && decoded === 0) {
          zeroDecodeStreak++;
          if (zeroDecodeStreak === 2 && inputCh && inputCh.readyState === "open") {
            inputCh.send("request-keyframe");
          } else if (zeroDecodeStreak >= 4 && /H265|HEVC/i.test(codecShort) && hostSupportsH264 && activeCodecPref === "auto") {
            zeroDecodeStreak = 0;
            sendEvent({ event: "hevcFallback" });
          }
        } else {
          zeroDecodeStreak = 0;
        }

        sendEvent({
          event: "rtcStats",
          codec: codecShort,
          decoder: inbound.decoderImplementation || "",
          hw: !!inbound.powerEfficientDecoder,
          width: inbound.frameWidth || video.videoWidth || 0,
          height: inbound.frameHeight || video.videoHeight || 0,
          fps: Number.isFinite(inbound.framesPerSecond) ? inbound.framesPerSecond : 0,
          rttMs: rttMs,
          bitrateMbps: bitrateMbps,
          lossPct: lossPct,
          framesDecoded: decoded,
          framesDropped: inbound.framesDropped || 0,
          ice: pc.iceConnectionState || "",
          conn: pc.connectionState || ""
        });
      } catch {}
    }, 1000);
  }

  async function handleCreateOffer(msg) {
    cleanupSession();

    const w = Math.max(2, 2 * Math.floor((msg.pixelWidth || 1920) / 2));
    const h = Math.max(2, 2 * Math.floor((msg.pixelHeight || 1080) / 2));
    const fps = msg.fps || 60;
    const hostCodecs = Array.isArray(msg.hostCodecs) ? msg.hostCodecs : [];
    hostSupportsH264 = hostCodecs.length === 0 || hostCodecs.includes("H264");
    activeCodecPref = msg.codec || "auto";

    pc = new RTCPeerConnection({ iceServers: [] });
    inputCh = pc.createDataChannel("input");
    inputCh.binaryType = "arraybuffer";
    mouseCh = pc.createDataChannel("mouse", { ordered: false, maxRetransmits: 0 });
    mouseCh.binaryType = "arraybuffer";

    inputCh.onmessage = (ev) => {
      if (ev.data instanceof ArrayBuffer) {
        if (ws && ws.readyState === WebSocket.OPEN) ws.send(ev.data);
      } else if (typeof ev.data === "string") {
        sendEvent({ event: "hostText", text: ev.data });
      }
    };

    mediaStream = new MediaStream();
    pc.ontrack = ({ track, receiver }) => {
      mediaStream.addTrack(track);
      if (track.kind === "video") {
        videoReceiver = receiver;
        applyPlayoutDelay(0);
        video.srcObject = mediaStream;
        video.muted = mutedPref;
        video.play().catch(() => {
          video.muted = true;
          video.play().catch(() => {});
        });
      }
    };

    pc.onconnectionstatechange = async () => {
      if (!pc) return;
      const st = pc.connectionState || "";
      const ice = pc.iceConnectionState || "";
      const diag = (st === "failed" || st === "disconnected" || ice === "failed") ? await collectIceSummary(pc) : "";
      sendEvent({ event: "connState", conn: st, ice: ice, diag: diag });
      if (st === "connected") {
        startTelemetryAndJitterTuning();
      }
    };
    pc.oniceconnectionstatechange = async () => {
      if (!pc) return;
      const st = pc.connectionState || "";
      const ice = pc.iceConnectionState || "";
      const diag = (ice === "failed" || ice === "disconnected") ? await collectIceSummary(pc) : "";
      sendEvent({ event: "connState", conn: st, ice: ice, diag: diag });
    };

    const videoTransceiver = pc.addTransceiver("video", { direction: "recvonly" });
    const caps = RTCRtpReceiver.getCapabilities?.("video")?.codecs || [];
    const hostHasHevc = hostCodecs.includes("H265");
    let targetCodec = "H264";
    if (activeCodecPref.toUpperCase() === "H265" && hostHasHevc) {
      targetCodec = "H265";
    } else if (activeCodecPref.toUpperCase() === "AUTO" && hostHasHevc) {
      if (await hasHardwareOrSmoothHevc(w, h, fps)) targetCodec = "H265";
    }

    if (caps.length && videoTransceiver.setCodecPreferences) {
      const wantHdr = !!msg.hdr && targetCodec === "H265";
      const rank = (c) => {
        const mime = c.mimeType.replace(/^video\//i, "").toUpperCase();
        const fmtp = (c.sdpFmtpLine || "").toLowerCase();
        if (mime !== targetCodec) return mime === "H264" ? 2 : 3;
        if (targetCodec === "H265" && wantHdr) return /(?:^|;)\s*profile-id=2(?:$|;)/.test(fmtp) ? 0 : 1;
        if (targetCodec === "H264") return (fmtp.includes("profile-level-id=6400") && fmtp.includes("packetization-mode=1")) ? 0 : 1;
        return 0;
      };
      videoTransceiver.setCodecPreferences([...caps].sort((a, b) => rank(a) - rank(b)));
    }

    if (msg.audio) {
      pc.addTransceiver("audio", { direction: "recvonly" });
    }

    const rawOffer = await pc.createOffer();
    const upgraded = upgradeVideoSdpLevels(rawOffer.sdp, w, h, fps);
    try {
      await pc.setLocalDescription({ type: "offer", sdp: upgraded.sdp });
    } catch {
      await pc.setLocalDescription(rawOffer);
    }

    sendEvent({
      event: "offerCreated",
      sdp: pc.localDescription.sdp,
      preferredCodec: targetCodec,
      hevcLevel: upgraded.hevcLevel || 0
    });
  }

  function connectBridge() {
    ws = new WebSocket(`ws://127.0.0.1:${wsPort}/?token=${encodeURIComponent(token)}`);
    ws.binaryType = "arraybuffer";

    ws.onmessage = async (ev) => {
      if (ev.data instanceof ArrayBuffer) {
        if (ev.data.byteLength < 2) return;
        const view = new Uint8Array(ev.data);
        const chan = view[0];
        const payload = ev.data.slice(1);
        if (chan === 0 && mouseCh && mouseCh.readyState === "open") {
          if ((mouseCh.bufferedAmount || 0) <= 64) {
            mouseCh.send(payload);
          }
        } else if (inputCh && inputCh.readyState === "open") {
          inputCh.send(payload);
        }
        return;
      }

      try {
        const msg = JSON.parse(ev.data);
        if (msg.cmd === "createOffer") {
          await handleCreateOffer(msg);
        } else if (msg.cmd === "setAnswer" && pc) {
          await pc.setRemoteDescription({ type: "answer", sdp: msg.sdp });
        } else if (msg.cmd === "sendControlText") {
          if (inputCh && inputCh.readyState === "open") inputCh.send(msg.text);
        } else if (msg.cmd === "setMuted") {
          mutedPref = !!msg.muted;
          video.muted = mutedPref;
          if (!mutedPref && video.paused && video.srcObject) video.play().catch(() => {});
        } else if (msg.cmd === "setScaleMode") {
          setScale(msg.mode);
        } else if (msg.cmd === "closeSession") {
          cleanupSession();
        }
      } catch (err) {
        sendEvent({ event: "error", context: "WebRTC Engine", error: String(err?.message || err) });
      }
    };

    ws.onclose = () => {
      setTimeout(connectBridge, 300);
    };
  }

  connectBridge();
})();
</script>
</body>
</html>
"""
    }
}
