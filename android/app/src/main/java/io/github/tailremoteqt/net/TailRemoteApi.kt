package io.github.tailremoteqt.net

import android.content.ContentResolver
import android.content.ContentValues
import android.content.Context
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.os.Handler
import android.os.Looper
import android.provider.MediaStore
import io.github.tailremoteqt.diag.DiagnosticLogger
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.FileOutputStream
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.HttpURLConnection
import java.net.InetAddress
import java.net.URL
import java.net.URLEncoder
import java.security.SecureRandom
import java.security.cert.X509Certificate
import java.util.concurrent.Executors
import javax.net.ssl.HostnameVerifier
import javax.net.ssl.HttpsURLConnection
import javax.net.ssl.SSLContext
import javax.net.ssl.SSLSocketFactory
import javax.net.ssl.TrustManager
import javax.net.ssl.X509TrustManager

data class RemoteDisplayInfo(
    val id: String,
    val name: String,
    val width: Int,
    val height: Int,
    val pixelWidth: Int,
    val pixelHeight: Int,
    val refreshRate: Int,
    val primary: Boolean,
    val isVirtual: Boolean,
    val canRestore: Boolean,
    val hdr: Boolean,
    val cursorBaked: Boolean,
) {
    companion object {
        fun fromJson(obj: JSONObject): RemoteDisplayInfo {
            val w = obj.optInt("width", 1920)
            val h = obj.optInt("height", 1080)
            return RemoteDisplayInfo(
                id = obj.opt("id")?.toString() ?: "",
                name = obj.optString("name", "Display"),
                width = w,
                height = h,
                pixelWidth = obj.optInt("pixelWidth", w),
                pixelHeight = obj.optInt("pixelHeight", h),
                refreshRate = obj.optInt("refreshRate", 60),
                primary = obj.optBoolean("primary", false),
                isVirtual = obj.optBoolean("isVirtual", false),
                canRestore = obj.optBoolean("canRestore", false),
                hdr = obj.optBoolean("hdr", false),
                cursorBaked = obj.optBoolean("cursorBaked", false),
            )
        }
    }
}

data class WakeablePeerInfo(
    val name: String,
    val mac: String,
    val broadcast: String,
)

data class HostStatusInfo(
    val name: String,
    val platform: String,
    val version: String,
    val codecs: List<String>,
    val displays: List<RemoteDisplayInfo>,
    val wakeablePeers: List<WakeablePeerInfo>,
    val sessionLocked: Boolean,
    val canUnlock: Boolean,
    val sameDevice: Boolean,
    val screenRecording: Boolean,
    val virtualDisplays: Boolean,
    val displayModes: Boolean,
    val connections: Int,
) {
    companion object {
        fun fromJson(obj: JSONObject): HostStatusInfo {
            val codecs = mutableListOf<String>()
            obj.optJSONArray("codecs")?.let { arr ->
                for (i in 0 until arr.length()) codecs.add(arr.optString(i))
            }
            val displays = mutableListOf<RemoteDisplayInfo>()
            obj.optJSONArray("displays")?.let { arr ->
                for (i in 0 until arr.length()) {
                    arr.optJSONObject(i)?.let { displays.add(RemoteDisplayInfo.fromJson(it)) }
                }
            }
            val peers = mutableListOf<WakeablePeerInfo>()
            obj.optJSONArray("wakeablePeers")?.let { arr ->
                for (i in 0 until arr.length()) {
                    val wo = arr.optJSONObject(i) ?: continue
                    val mac = wo.optString("mac", "")
                    if (mac.isNotEmpty()) {
                        peers.add(
                            WakeablePeerInfo(
                                name = wo.optString("name", ""),
                                mac = mac,
                                broadcast = wo.optString("broadcast", ""),
                            ),
                        )
                    }
                }
            }
            var version = obj.optString("version", "")
            if (version.isEmpty()) {
                version = obj.optJSONObject("update")?.optString("current", "") ?: ""
            }
            return HostStatusInfo(
                name = obj.optString("name", ""),
                platform = obj.optString("platform", ""),
                version = version,
                codecs = codecs,
                displays = displays,
                wakeablePeers = peers,
                sessionLocked = obj.optBoolean("sessionLocked", false),
                canUnlock = obj.optBoolean("canUnlock", false),
                sameDevice = obj.optBoolean("sameDevice", false),
                screenRecording = obj.optBoolean("screenRecording", true),
                virtualDisplays = obj.optBoolean("virtualDisplays", true),
                displayModes = obj.optBoolean("displayModes", true),
                connections = obj.optInt("connections", 0),
            )
        }
    }
}

data class ApiError(
    val httpStatus: Int = 0,
    val code: String = "",
    val message: String = "",
    val authRequired: Boolean = false,
)

data class OfferParams(
    val sdp: String,
    val displayId: String,
    val clientId: String,
    val fps: Int = 60,
    val maxBitrateMbps: Int = 0,
    val maxWidth: Int = 0,
    val maxHeight: Int = 0,
    val codec: String = "auto",
    val preferredCodec: String = "",
    val hevcLevel: Int = 0,
    val audio: Boolean = true,
    val hdr: Boolean = false,
    val showCursor: Boolean = false,
    val switchDirection: Boolean = false,
)

data class OfferResponse(
    val sessionId: String,
    val answerSdp: String,
)

data class HostEncoderStats(
    val encoderImplementation: String = "",
    val powerEfficient: Boolean = false,
    val frameWidth: Int = 0,
    val frameHeight: Int = 0,
    val framesPerSecond: Double = 0.0,
    val totalEncodeTime: Double = 0.0,
    val framesEncoded: Long = 0L,
    val networkPath: String = "",
)

class TailRemoteApi(
    private val context: Context,
    private val store: HostStore,
) {
    private val executor = Executors.newCachedThreadPool()
    private val mainHandler = Handler(Looper.getMainLooper())

    private val trustAllSocketFactory: SSLSocketFactory by lazy {
        val trustAll = arrayOf<TrustManager>(
            object : X509TrustManager {
                override fun getAcceptedIssuers(): Array<X509Certificate> = emptyArray()
                override fun checkClientTrusted(chain: Array<X509Certificate>, authType: String) {}
                override fun checkServerTrusted(chain: Array<X509Certificate>, authType: String) {}
            },
        )
        SSLContext.getInstance("TLS").apply {
            init(null, trustAll, SecureRandom())
        }.socketFactory
    }

    private val trustAllHostnameVerifier = HostnameVerifier { _, _ -> true }

    private fun openConnection(baseUrl: String, path: String, method: String, timeoutMs: Int): HttpURLConnection {
        val conn = (URL(baseUrl + path).openConnection() as HttpURLConnection)
        if (conn is HttpsURLConnection && store.settings.allowSelfSignedTls) {
            conn.sslSocketFactory = trustAllSocketFactory
            conn.hostnameVerifier = trustAllHostnameVerifier
        }
        conn.requestMethod = method
        conn.connectTimeout = timeoutMs
        conn.readTimeout = timeoutMs
        conn.instanceFollowRedirects = true
        conn.setRequestProperty("User-Agent", "TailRemote-Qt-Android/1.0")
        conn.setRequestProperty("Cache-Control", "no-store")
        val cookie = store.getCookieHeader(baseUrl)
        if (cookie.isNotEmpty()) {
            conn.setRequestProperty("Cookie", cookie)
        }
        return conn
    }

    private fun requestJson(
        method: String,
        baseUrl: String,
        path: String,
        body: JSONObject?,
        timeoutMs: Int,
        cb: ((ok: Boolean, json: JSONObject, err: ApiError) -> Unit)?,
    ) {
        executor.execute {
            val start = System.currentTimeMillis()
            var conn: HttpURLConnection? = null
            try {
                conn = openConnection(baseUrl, path, method, timeoutMs)
                if (body != null) {
                    val bytes = body.toString().toByteArray(Charsets.UTF_8)
                    conn.doOutput = true
                    conn.setRequestProperty("Content-Type", "application/json; charset=utf-8")
                    conn.setFixedLengthStreamingMode(bytes.size)
                    conn.outputStream.use { it.write(bytes) }
                }

                val status = conn.responseCode
                val setCookies = conn.headerFields.entries
                    .firstOrNull { it.key.equals("Set-Cookie", ignoreCase = true) }
                    ?.value ?: emptyList()
                if (setCookies.isNotEmpty()) {
                    store.storeCookies(baseUrl, setCookies)
                }

                val stream = if (status in 200..299) conn.inputStream else (conn.errorStream ?: conn.inputStream)
                val raw = stream?.bufferedReader(Charsets.UTF_8)?.use { it.readText() } ?: ""
                val trimmedRaw = raw.trim()
                val obj = try {
                    if (trimmedRaw.startsWith("{")) JSONObject(trimmedRaw) else JSONObject()
                } catch (parseErr: Throwable) {
                    DiagnosticLogger.error("NET", "Malformed JSON from $method $baseUrl$path (HTTP $status): ${parseErr.message}")
                    JSONObject()
                }

                val elapsed = System.currentTimeMillis() - start
                if (status in 200..299) {
                    if (!trimmedRaw.startsWith("{")) {
                        val ct = conn.contentType ?: "unknown"
                        DiagnosticLogger.warn("NET", "$method $baseUrl$path returned HTTP $status non-JSON (Content-Type=$ct): ${trimmedRaw.take(120)}")
                    } else if (!path.endsWith("/stats")) {
                        DiagnosticLogger.info("NET", "$method $baseUrl$path -> HTTP $status ($elapsed ms)")
                    }
                    mainHandler.post { cb?.invoke(true, obj, ApiError()) }
                    return@execute
                }

                val code = obj.optString("code", "")
                val authReq = (status == 401) || obj.optBoolean("authRequired", false)
                val errMsg = obj.optString("error", "").ifBlank { conn.responseMessage ?: "HTTP $status" }
                val isProbe = (path == "/api/status" && timeoutMs <= 2800)
                val summary = "$method $baseUrl$path FAILED -> HTTP $status | code=${code.ifEmpty { "-" }} | err=$errMsg ($elapsed ms)"
                when {
                    authReq -> DiagnosticLogger.warn("AUTH", summary)
                    isProbe -> DiagnosticLogger.info("PROBE", summary)
                    else -> DiagnosticLogger.error("NET", summary)
                }
                val err = ApiError(status, code, errMsg, authReq)
                mainHandler.post { cb?.invoke(false, obj, err) }
            } catch (t: Throwable) {
                val elapsed = System.currentTimeMillis() - start
                val isProbe = (path == "/api/status" && timeoutMs <= 2800)
                val msg = t.message ?: t.javaClass.simpleName
                val summary = "$method $baseUrl$path EXCEPTION -> $msg ($elapsed ms)"
                if (isProbe) DiagnosticLogger.info("PROBE", summary) else DiagnosticLogger.error("NET", summary)
                val err = ApiError(0, "", msg, false)
                mainHandler.post { cb?.invoke(false, JSONObject(), err) }
            } finally {
                conn?.disconnect()
            }
        }
    }

    fun fetchStatus(baseUrl: String, timeoutMs: Int, cb: (Boolean, HostStatusInfo?, ApiError) -> Unit) {
        requestJson("GET", baseUrl, "/api/status", null, timeoutMs) { ok, json, err ->
            if (!ok) cb(false, null, err) else cb(true, HostStatusInfo.fromJson(json), err)
        }
    }

    fun authenticate(baseUrl: String, token: String, cb: (Boolean, ApiError) -> Unit) {
        val body = JSONObject().put("token", token.trim())
        requestJson("POST", baseUrl, "/api/auth", body, 8000) { ok, _, err -> cb(ok, err) }
    }

    fun unlockSession(baseUrl: String, password: String, cb: (Boolean, ApiError) -> Unit) {
        val body = JSONObject().put("password", password)
        requestJson("POST", baseUrl, "/api/unlock", body, 10000) { ok, _, err -> cb(ok, err) }
    }

    fun sendOffer(baseUrl: String, params: OfferParams, cb: (Boolean, OfferResponse?, ApiError) -> Unit) {
        val body = JSONObject().apply {
            put("sdp", params.sdp)
            put("displayID", params.displayId)
            put("fps", params.fps)
            put("audio", params.audio)
            put("showCursor", params.showCursor)
            put("clientId", params.clientId)
            if (params.maxBitrateMbps > 0) put("maxBitrateMbps", params.maxBitrateMbps)
            if (params.maxWidth >= 320 && params.maxHeight >= 320) {
                put("maxWidth", params.maxWidth)
                put("maxHeight", params.maxHeight)
            }
            if (params.codec.isNotEmpty() && !params.codec.equals("auto", ignoreCase = true)) {
                put("codec", params.codec.uppercase())
            }
            if (params.preferredCodec.isNotEmpty()) {
                put("preferredCodec", params.preferredCodec.uppercase())
            }
            if (params.hdr) put("hdr", true)
            if (params.hevcLevel > 0) put("hevcLevel", params.hevcLevel)
            if (params.switchDirection) put("switchDirection", true)
        }
        requestJson("POST", baseUrl, "/api/offer", body, 14000) { ok, json, err ->
            if (!ok) cb(false, null, err)
            else cb(true, OfferResponse(json.optString("sessionID"), json.optString("sdp")), err)
        }
    }

    fun deleteSession(baseUrl: String, sessionId: String) {
        if (baseUrl.isEmpty() || sessionId.isEmpty()) return
        val enc = URLEncoder.encode(sessionId, "UTF-8").replace("+", "%20")
        requestJson("DELETE", baseUrl, "/api/sessions/$enc", null, 3000, null)
    }

    fun updateStream(baseUrl: String, sessionId: String, fps: Int, maxBitrateMbps: Int) {
        val enc = URLEncoder.encode(sessionId, "UTF-8").replace("+", "%20")
        val body = JSONObject().apply {
            put("fps", fps)
            put("updateBitrate", true)
            put("maxBitrateMbps", if (maxBitrateMbps > 0) maxBitrateMbps else JSONObject.NULL)
        }
        requestJson("POST", baseUrl, "/api/sessions/$enc/stream", body, 6000, null)
    }

    fun switchDisplay(baseUrl: String, sessionId: String, displayId: String, fps: Int, maxBitrateMbps: Int, cb: (Boolean, ApiError) -> Unit) {
        val enc = URLEncoder.encode(sessionId, "UTF-8").replace("+", "%20")
        val body = JSONObject().apply {
            put("displayId", displayId)
            put("fps", fps)
            put("updateBitrate", true)
            put("maxBitrateMbps", if (maxBitrateMbps > 0) maxBitrateMbps else JSONObject.NULL)
            put("showCursor", false)
        }
        requestJson("POST", baseUrl, "/api/sessions/$enc/display", body, 6000) { ok, _, err -> cb(ok, err) }
    }

    fun fetchSessionStats(baseUrl: String, sessionId: String, cb: (Boolean, HostEncoderStats?) -> Unit) {
        val enc = URLEncoder.encode(sessionId, "UTF-8").replace("+", "%20")
        requestJson("GET", baseUrl, "/api/sessions/$enc/stats", null, 4000) { ok, json, _ ->
            if (!ok) {
                cb(false, null)
                return@requestJson
            }
            cb(
                true,
                HostEncoderStats(
                    encoderImplementation = json.optString("encoderImplementation", ""),
                    powerEfficient = json.optBoolean("powerEfficientEncoder", false),
                    frameWidth = json.optInt("frameWidth", 0),
                    frameHeight = json.optInt("frameHeight", 0),
                    framesPerSecond = json.optDouble("framesPerSecond", 0.0),
                    totalEncodeTime = json.optDouble("totalEncodeTime", 0.0),
                    framesEncoded = json.optLong("framesEncoded", 0L),
                    networkPath = json.optString("networkPath", ""),
                ),
            )
        }
    }

    fun createVirtualDisplay(baseUrl: String, width: Int, height: Int, hiDpi: Boolean, cb: (Boolean, RemoteDisplayInfo?, ApiError) -> Unit) {
        val body = JSONObject().apply {
            put("width", width and 1.inv())
            put("height", height and 1.inv())
            put("hiDPI", hiDpi)
        }
        requestJson("POST", baseUrl, "/api/displays", body, 15000) { ok, json, err ->
            cb(ok, if (ok) RemoteDisplayInfo.fromJson(json) else null, err)
        }
    }

    fun matchDisplayResolution(baseUrl: String, displayId: String, width: Int, height: Int, hiDpi: Boolean, sessionId: String, cb: (Boolean, RemoteDisplayInfo?, ApiError) -> Unit) {
        val enc = URLEncoder.encode(displayId, "UTF-8").replace("+", "%20")
        val body = JSONObject().apply {
            put("width", width and 1.inv())
            put("height", height and 1.inv())
            put("hiDPI", hiDpi)
            if (sessionId.isNotEmpty()) put("sessionID", sessionId)
        }
        requestJson("POST", baseUrl, "/api/displays/$enc/mode", body, 10000) { ok, json, err ->
            cb(ok, if (ok) RemoteDisplayInfo.fromJson(json) else null, err)
        }
    }

    fun getClipboard(baseUrl: String, cb: (Boolean, String) -> Unit) {
        requestJson("GET", baseUrl, "/api/clipboard", null, 8000) { ok, json, _ ->
            cb(ok, json.optString("text", ""))
        }
    }

    fun setClipboardText(baseUrl: String, text: String) {
        val body = JSONObject().put("text", text)
        requestJson("POST", baseUrl, "/api/clipboard", body, 6000, null)
    }

    fun setClipboardFiles(baseUrl: String, remotePaths: List<String>, cb: ((Boolean) -> Unit)? = null) {
        val arr = JSONArray()
        remotePaths.forEach { arr.put(it) }
        val body = JSONObject().put("files", arr)
        requestJson("POST", baseUrl, "/api/clipboard", body, 6000) { ok, _, _ -> cb?.invoke(ok) }
    }

    fun uploadUriFile(
        baseUrl: String,
        resolver: ContentResolver,
        uri: Uri,
        fileName: String,
        destination: String,
        transferId: String,
        cb: (ok: Boolean, remotePath: String, errorMsg: String) -> Unit,
    ) {
        executor.execute {
            var conn: HttpURLConnection? = null
            try {
                val input = resolver.openInputStream(uri)
                if (input == null) {
                    mainHandler.post { cb(false, "", "Cannot open selected file") }
                    return@execute
                }
                conn = openConnection(baseUrl, "/api/files/upload", "POST", 120000)
                conn.doOutput = true
                conn.setChunkedStreamingMode(65536)
                conn.setRequestProperty("Content-Type", "application/octet-stream")
                conn.setRequestProperty("X-Filename", URLEncoder.encode(fileName, "UTF-8").replace("+", "%20"))
                conn.setRequestProperty("X-Destination", destination)
                if (transferId.isNotEmpty()) conn.setRequestProperty("X-Transfer-Id", transferId)

                input.use { src ->
                    conn.outputStream.use { dst -> src.copyTo(dst, 65536) }
                }

                val status = conn.responseCode
                val raw = (if (status in 200..299) conn.inputStream else conn.errorStream)
                    ?.bufferedReader(Charsets.UTF_8)?.use { it.readText() } ?: "{}"
                val obj = try { JSONObject(raw) } catch (_: Throwable) { JSONObject() }
                if (status in 200..299) {
                    var path = obj.optString("path", "")
                    if (path.isEmpty()) {
                        val name = obj.optString("name", fileName)
                        path = if (transferId.isEmpty()) name else "$transferId/$name"
                    }
                    DiagnosticLogger.info("FILE", "Uploaded $fileName -> $path")
                    mainHandler.post { cb(true, path, "") }
                } else {
                    val err = obj.optString("error", conn.responseMessage ?: "HTTP $status")
                    DiagnosticLogger.error("FILE", "Upload failed ($status): $err")
                    mainHandler.post { cb(false, "", err) }
                }
            } catch (t: Throwable) {
                val err = t.message ?: t.javaClass.simpleName
                DiagnosticLogger.error("FILE", "Upload exception: $err")
                mainHandler.post { cb(false, "", err) }
            } finally {
                conn?.disconnect()
            }
        }
    }

    fun downloadRemoteFile(
        baseUrl: String,
        fileToken: String,
        fileName: String,
        cb: (ok: Boolean, locationDesc: String, errorMsg: String) -> Unit,
    ) {
        executor.execute {
            var conn: HttpURLConnection? = null
            try {
                val encTok = URLEncoder.encode(fileToken, "UTF-8").replace("+", "%20")
                conn = openConnection(baseUrl, "/api/files/download?token=$encTok", "GET", 120000)
                val status = conn.responseCode
                if (status !in 200..299) {
                    val msg = "HTTP $status ${conn.responseMessage ?: ""}"
                    DiagnosticLogger.error("FILE", "Download $fileName failed: $msg")
                    mainHandler.post { cb(false, "", msg) }
                    return@execute
                }

                val savedDesc: String
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                    val cv = ContentValues().apply {
                        put(MediaStore.Downloads.DISPLAY_NAME, fileName)
                        put(MediaStore.Downloads.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS + "/TailRemote")
                    }
                    val resolver = context.contentResolver
                    val outUri = resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, cv)
                        ?: throw IllegalStateException("MediaStore Downloads insert returned null")
                    conn.inputStream.use { src ->
                        resolver.openOutputStream(outUri)?.use { dst -> src.copyTo(dst, 65536) }
                            ?: throw IllegalStateException("Cannot open output stream for $outUri")
                    }
                    savedDesc = "Downloads/TailRemote/$fileName"
                } else {
                    val baseDir = context.getExternalFilesDir(Environment.DIRECTORY_DOWNLOADS) ?: context.filesDir
                    val dir = File(baseDir, "TailRemote").apply { mkdirs() }
                    val outFile = File(dir, fileName)
                    conn.inputStream.use { src ->
                        FileOutputStream(outFile).use { dst -> src.copyTo(dst, 65536) }
                    }
                    savedDesc = outFile.absolutePath
                }

                DiagnosticLogger.info("FILE", "Downloaded remote file -> $savedDesc")
                mainHandler.post { cb(true, savedDesc, "") }
            } catch (t: Throwable) {
                val err = t.message ?: t.javaClass.simpleName
                DiagnosticLogger.error("FILE", "Download exception: $err")
                mainHandler.post { cb(false, "", err) }
            } finally {
                conn?.disconnect()
            }
        }
    }

    fun sendWakeOnLan(macAddress: String, broadcastIp: String, relayBaseUrl: String, cb: (Boolean, String) -> Unit) {
        executor.execute {
            val pktBytes = buildMagicPacket(macAddress)
            var sentLocal = false
            if (pktBytes.isNotEmpty()) {
                try {
                    val target = InetAddress.getByName(broadcastIp.ifBlank { "255.255.255.255" })
                    DatagramSocket().use { sock ->
                        sock.broadcast = true
                        sock.send(DatagramPacket(pktBytes, pktBytes.size, target, 9))
                        sentLocal = true
                    }
                } catch (_: Throwable) {
                }
            }

            if (relayBaseUrl.isNotEmpty()) {
                val body = JSONObject().put("mac", macAddress)
                if (broadcastIp.isNotEmpty()) body.put("broadcast", broadcastIp)
                requestJson("POST", relayBaseUrl, "/api/wake", body, 5000) { ok, json, err ->
                    if (ok) {
                        val via = json.optString("via", "remote peer")
                        cb(true, "Wake packet sent via $via")
                    } else if (sentLocal) {
                        cb(true, "Local UDP Wake-on-LAN packet sent")
                    } else {
                        cb(false, err.message)
                    }
                }
                return@execute
            }

            mainHandler.post {
                if (sentLocal) cb(true, "Local UDP Wake-on-LAN broadcast sent (port 9)")
                else cb(false, "Invalid MAC or UDP broadcast blocked")
            }
        }
    }

    companion object {
        fun buildMagicPacket(macAddress: String): ByteArray {
            val clean = macAddress.replace(Regex("[^0-9A-Fa-f]"), "")
            if (clean.length != 12) return ByteArray(0)
            val mac = ByteArray(6) { i -> clean.substring(i * 2, i * 2 + 2).toInt(16).toByte() }
            val pkt = ByteArray(6 + 16 * 6)
            for (i in 0 until 6) pkt[i] = 0xFF.toByte()
            for (i in 0 until 16) {
                System.arraycopy(mac, 0, pkt, 6 + i * 6, 6)
            }
            return pkt
        }
    }
}
