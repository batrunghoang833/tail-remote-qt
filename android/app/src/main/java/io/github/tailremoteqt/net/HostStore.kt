package io.github.tailremoteqt.net

import android.content.Context
import android.content.SharedPreferences
import org.json.JSONArray
import org.json.JSONObject
import java.net.URI
import java.net.URLDecoder
import java.util.UUID

data class StreamSettings(
    val codec: String = "auto",             // "auto", "H265", "H264"
    val fps: Int = 60,                      // 30, 60, 90, 120, 144
    val bitrateMode: String = "auto",       // "auto", "saver", "custom"
    val customBitrateMbps: Int = 40,        // 1..150
    val scaleMode: String = "fit",          // "fit", "actual", "stretch"
    val touchMode: String = "trackpad",     // "trackpad", "direct"
    val trackpadSensitivity: Double = 1.35, // 0.5..3.0
    val audioEnabled: Boolean = true,
    val hdrEnabled: Boolean = false,
    val captureExternalPointer: Boolean = true,
    val swapCtrlSuper: Boolean = false,
    val autoClipboardSync: Boolean = true,
    val showStatsHud: Boolean = false,
    val allowSelfSignedTls: Boolean = true,
) {
    fun effectiveMaxBitrateMbps(): Int = when (bitrateMode) {
        "saver" -> 3
        "custom" -> customBitrateMbps.coerceIn(1, 150)
        else -> 0
    }

    fun toJson(): JSONObject = JSONObject().apply {
        put("codec", codec)
        put("fps", fps)
        put("bitrateMode", bitrateMode)
        put("customBitrateMbps", customBitrateMbps)
        put("scaleMode", scaleMode)
        put("touchMode", touchMode)
        put("trackpadSensitivity", trackpadSensitivity)
        put("audioEnabled", audioEnabled)
        put("hdrEnabled", hdrEnabled)
        put("captureExternalPointer", captureExternalPointer)
        put("swapCtrlSuper", swapCtrlSuper)
        put("autoClipboardSync", autoClipboardSync)
        put("showStatsHud", showStatsHud)
        put("allowSelfSignedTls", allowSelfSignedTls)
    }

    companion object {
        fun fromJson(obj: JSONObject?): StreamSettings {
            if (obj == null) return StreamSettings()
            return StreamSettings(
                codec = obj.optString("codec", "auto"),
                fps = obj.optInt("fps", 60).coerceIn(15, 240),
                bitrateMode = obj.optString("bitrateMode", "auto"),
                customBitrateMbps = obj.optInt("customBitrateMbps", 40).coerceIn(1, 150),
                scaleMode = obj.optString("scaleMode", "fit"),
                touchMode = obj.optString("touchMode", "trackpad"),
                trackpadSensitivity = obj.optDouble("trackpadSensitivity", 1.35).coerceIn(0.4, 3.5),
                audioEnabled = obj.optBoolean("audioEnabled", true),
                hdrEnabled = obj.optBoolean("hdrEnabled", false),
                captureExternalPointer = obj.optBoolean("captureExternalPointer", true),
                swapCtrlSuper = obj.optBoolean("swapCtrlSuper", false),
                autoClipboardSync = obj.optBoolean("autoClipboardSync", true),
                showStatsHud = obj.optBoolean("showStatsHud", false),
                allowSelfSignedTls = obj.optBoolean("allowSelfSignedTls", true),
            )
        }
    }
}

data class HostEntry(
    val id: String = UUID.randomUUID().toString(),
    val name: String = "",
    val baseUrl: String = "",
    val platform: String = "",
    val macAddress: String = "",
    val broadcastIp: String = "",
    val savedToken: String = "",
    val lastDisplayId: String = "",
    val online: Boolean = false,
    val ready: Boolean = false,
    val activeConnections: Int = 0,
) {
    fun toJson(): JSONObject = JSONObject().apply {
        put("id", id)
        put("name", name)
        put("baseUrl", baseUrl)
        put("platform", platform)
        put("macAddress", macAddress)
        put("broadcastIp", broadcastIp)
        put("savedToken", savedToken)
        put("lastDisplayId", lastDisplayId)
    }

    companion object {
        fun fromJson(obj: JSONObject): HostEntry = HostEntry(
            id = obj.optString("id", UUID.randomUUID().toString()),
            name = obj.optString("name", ""),
            baseUrl = obj.optString("baseUrl", ""),
            platform = obj.optString("platform", ""),
            macAddress = obj.optString("macAddress", ""),
            broadcastIp = obj.optString("broadcastIp", ""),
            savedToken = obj.optString("savedToken", ""),
            lastDisplayId = obj.optString("lastDisplayId", ""),
        )
    }
}

class HostStore(context: Context) {
    private val prefs: SharedPreferences =
        context.applicationContext.getSharedPreferences("tailremote_qt_prefs", Context.MODE_PRIVATE)

    private val lock = Any()
    var clientId: String
        private set
    var settings: StreamSettings
        private set
    private val hostsList = mutableListOf<HostEntry>()
    private val cookiesByOrigin = mutableMapOf<String, MutableMap<String, String>>()

    init {
        clientId = prefs.getString("clientId", "") ?: ""
        if (clientId.isEmpty()) {
            clientId = UUID.randomUUID().toString()
        }
        val settingsStr = prefs.getString("settings", null)
        settings = try {
            StreamSettings.fromJson(if (settingsStr.isNullOrEmpty()) null else JSONObject(settingsStr))
        } catch (_: Throwable) {
            StreamSettings()
        }
        val hostsStr = prefs.getString("hosts", null)
        if (!hostsStr.isNullOrEmpty()) {
            try {
                val arr = JSONArray(hostsStr)
                for (i in 0 until arr.length()) {
                    val h = HostEntry.fromJson(arr.getJSONObject(i))
                    if (h.baseUrl.isNotEmpty()) hostsList.add(h)
                }
            } catch (_: Throwable) {
            }
        }
        val cookiesStr = prefs.getString("cookies", null)
        if (!cookiesStr.isNullOrEmpty()) {
            try {
                val root = JSONObject(cookiesStr)
                for (origin in root.keys()) {
                    val map = mutableMapOf<String, String>()
                    val inner = root.getJSONObject(origin)
                    for (k in inner.keys()) {
                        map[k] = inner.getString(k)
                    }
                    cookiesByOrigin[origin] = map
                }
            } catch (_: Throwable) {
            }
        }
        save()
    }

    fun hostsSnapshot(): List<HostEntry> = synchronized(lock) { hostsList.toList() }

    fun updateSettings(newSettings: StreamSettings) {
        synchronized(lock) {
            settings = newSettings
            saveLocked()
        }
    }

    fun upsertManualHost(rawUrlOrHost: String, customName: String = ""): HostEntry? {
        val (cleanUrl, extractedTok) = normalizeHostUrl(rawUrlOrHost)
        if (cleanUrl.isEmpty()) return null
        synchronized(lock) {
            val idx = hostsList.indexOfFirst { it.baseUrl.equals(cleanUrl, ignoreCase = true) }
            if (idx >= 0) {
                var existing = hostsList[idx]
                if (customName.isNotBlank()) existing = existing.copy(name = customName.trim())
                if (extractedTok.isNotEmpty()) existing = existing.copy(savedToken = extractedTok)
                hostsList[idx] = existing
                saveLocked()
                return existing
            }
            val uri = URI.create(cleanUrl)
            val fallbackName = uri.host ?: cleanUrl
            val entry = HostEntry(
                name = customName.trim().ifEmpty { fallbackName },
                baseUrl = cleanUrl,
                savedToken = extractedTok,
            )
            hostsList.add(0, entry)
            saveLocked()
            return entry
        }
    }

    fun updateHostRuntimeStatus(
        baseUrl: String,
        name: String,
        platform: String,
        online: Boolean,
        ready: Boolean,
        connections: Int,
        macHint: String = "",
        broadcastHint: String = "",
    ) {
        synchronized(lock) {
            val idx = hostsList.indexOfFirst { it.baseUrl.equals(baseUrl, ignoreCase = true) }
            if (idx < 0) return
            var cur = hostsList[idx]
            cur = cur.copy(
                name = if (name.isNotBlank() && (cur.name.isBlank() || cur.name == URI.create(cur.baseUrl).host)) name else cur.name,
                platform = platform.ifBlank { cur.platform },
                online = online,
                ready = ready,
                activeConnections = connections,
                macAddress = cur.macAddress.ifBlank { macHint },
                broadcastIp = cur.broadcastIp.ifBlank { broadcastHint },
            )
            hostsList[idx] = cur
            saveLocked()
        }
    }

    fun setHostSavedToken(baseUrl: String, token: String) {
        synchronized(lock) {
            val idx = hostsList.indexOfFirst { it.baseUrl.equals(baseUrl, ignoreCase = true) }
            if (idx >= 0) {
                hostsList[idx] = hostsList[idx].copy(savedToken = token)
                saveLocked()
            }
        }
    }

    fun setHostLastDisplay(baseUrl: String, displayId: String) {
        synchronized(lock) {
            val idx = hostsList.indexOfFirst { it.baseUrl.equals(baseUrl, ignoreCase = true) }
            if (idx >= 0) {
                hostsList[idx] = hostsList[idx].copy(lastDisplayId = displayId)
                saveLocked()
            }
        }
    }

    fun updateHostWol(id: String, mac: String, broadcast: String, name: String) {
        synchronized(lock) {
            val idx = hostsList.indexOfFirst { it.id == id }
            if (idx >= 0) {
                hostsList[idx] = hostsList[idx].copy(
                    macAddress = mac.trim(),
                    broadcastIp = broadcast.trim(),
                    name = name.trim().ifEmpty { hostsList[idx].name },
                )
                saveLocked()
            }
        }
    }

    fun removeHost(id: String) {
        synchronized(lock) {
            hostsList.removeAll { it.id == id }
            saveLocked()
        }
    }

    fun getCookieHeader(baseUrl: String): String {
        val origin = originKey(baseUrl)
        synchronized(lock) {
            val map = cookiesByOrigin[origin] ?: return ""
            return map.entries.joinToString("; ") { "${it.key}=${it.value}" }
        }
    }

    fun storeCookies(baseUrl: String, setCookieHeaders: List<String>) {
        if (setCookieHeaders.isEmpty()) return
        val origin = originKey(baseUrl)
        synchronized(lock) {
            val map = cookiesByOrigin.getOrPut(origin) { mutableMapOf() }
            for (raw in setCookieHeaders) {
                val firstPart = raw.substringBefore(';').trim()
                val eqIdx = firstPart.indexOf('=')
                if (eqIdx > 0) {
                    val name = firstPart.substring(0, eqIdx).trim()
                    val value = firstPart.substring(eqIdx + 1).trim()
                    if (value.isEmpty()) {
                        map.remove(name)
                    } else {
                        map[name] = value
                    }
                }
            }
            saveLocked()
        }
    }

    fun save() = synchronized(lock) { saveLocked() }

    private fun saveLocked() {
        val arr = JSONArray()
        for (h in hostsList) arr.put(h.toJson())

        val cookiesJson = JSONObject()
        for ((origin, map) in cookiesByOrigin) {
            val inner = JSONObject()
            for ((k, v) in map) inner.put(k, v)
            cookiesJson.put(origin, inner)
        }

        prefs.edit()
            .putString("clientId", clientId)
            .putString("settings", settings.toJson().toString())
            .putString("hosts", arr.toString())
            .putString("cookies", cookiesJson.toString())
            .apply()
    }

    companion object {
        private val ipv4OrLocalRegex = Regex(
            """^(localhost|127\.\d+\.\d+\.\d+|\d+\.\d+\.\d+\.\d+)(:\d+)?(/.*)?$""",
            RegexOption.IGNORE_CASE,
        )

        fun originKey(baseUrl: String): String = try {
            val u = URI(baseUrl)
            "${u.scheme.lowercase()}://${u.host.lowercase()}${if (u.port > 0) ":${u.port}" else ""}"
        } catch (_: Throwable) {
            baseUrl.lowercase()
        }

        /**
         * Normalizes user-entered IPv4, MagicDNS, or URL into (cleanBaseUrl, extractedToken).
         */
        fun normalizeHostUrl(rawInput: String): Pair<String, String> {
            var s = rawInput.trim()
            if (s.isEmpty()) return "" to ""

            if (!s.startsWith("http://", ignoreCase = true) &&
                !s.startsWith("https://", ignoreCase = true)
            ) {
                val m = ipv4OrLocalRegex.matchEntire(s)
                if (m != null) {
                    val hasPort = m.groupValues[2].isNotEmpty()
                    s = "http://" + if (hasPort) s else "${m.groupValues[1]}:7442${m.groupValues[3]}"
                } else {
                    val slashIdx = s.indexOf('/')
                    val hostPart = if (slashIdx >= 0) s.substring(0, slashIdx) else s
                    val pathPart = if (slashIdx >= 0) s.substring(slashIdx) else ""
                    val hasPort = hostPart.contains(':')
                    s = "https://$hostPart${if (hasPort) "" else ":7443"}$pathPart"
                }
            }

            return try {
                val uri = URI(s)
                val host = uri.host?.lowercase() ?: return "" to ""
                val scheme = (uri.scheme ?: "https").lowercase()
                var token = ""
                val query = uri.rawQuery
                if (!query.isNullOrEmpty()) {
                    for (pair in query.split('&')) {
                        val parts = pair.split('=', limit = 2)
                        if (parts.size == 2 && parts[0].equals("token", ignoreCase = true)) {
                            token = URLDecoder.decode(parts[1], "UTF-8").trim()
                        }
                    }
                }
                val portStr = if (uri.port > 0) ":${uri.port}" else ""
                "$scheme://$host$portStr" to token
            } catch (_: Throwable) {
                "" to ""
            }
        }
    }
}
