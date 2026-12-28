package io.github.tailremoteqt.diag

import android.content.Context
import android.os.Build
import android.os.Handler
import android.os.Looper
import java.io.File
import java.io.FileOutputStream
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

enum class LogSeverity(val tag: String) {
    INFO("INFO "),
    WARN("WARN "),
    ERROR("ERROR"),
}

data class LogEntry(
    val timestampMs: Long,
    val severity: LogSeverity,
    val category: String,
    val message: String,
) {
    fun formattedLine(): String {
        val ts = DiagnosticLogger.formatTimestamp(timestampMs)
        val cat = category.padEnd(8, ' ')
        return "[$ts] [${severity.tag}] [$cat] $message"
    }
}

object DiagnosticLogger {
    private const val MAX_ENTRIES = 2500
    private const val KEEP_SESSION_FILES = 10

    private val lock = Any()
    private val mainHandler: Handler? by lazy {
        try {
            Looper.getMainLooper()?.let { Handler(it) }
        } catch (_: Throwable) {
            null
        }
    }
    private val entries = ArrayList<LogEntry>(512)
    private val listeners = ArrayList<() -> Unit>()

    private var initialized = false
    private var errorCount = 0
    private var warningCount = 0

    private var logDir: File? = null
    private var latestFile: File? = null
    private var sessionFile: File? = null

    private var ctxHostUrl: String = ""
    private var ctxHostPlatform: String = ""
    private var ctxConnState: String = ""
    private var ctxDeviceSummary: String = ""

    private val dateFmt = object : ThreadLocal<SimpleDateFormat>() {
        override fun initialValue(): SimpleDateFormat =
            SimpleDateFormat("yyyy-MM-dd HH:mm:ss.SSS", Locale.US)
    }

    private val fileStampFmt = SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US)
    private val isoFmt = SimpleDateFormat("yyyy-MM-dd'T'HH:mm:ssZ", Locale.US)

    private val urlTokenRegex = Regex("""([?&](?:token|access_token|auth)=)([^&\s"'<>]+)""", RegexOption.IGNORE_CASE)
    private val jsonSecretRegex = Regex("""("(?:token|password|secret|tr_auth)"\s*:\s*")([^"]*)(")""", RegexOption.IGNORE_CASE)
    private val headerSecretRegex = Regex("""(tr_auth=|X-TailRemote-Local:\s*|Cookie:\s*|Set-Cookie:\s*)([^;\s"']+)""", RegexOption.IGNORE_CASE)

    fun formatTimestamp(tsMs: Long): String = synchronized(lock) {
        dateFmt.get()!!.format(Date(tsMs))
    }

    fun redactSensitive(input: String): String {
        if (input.isEmpty()) return input
        var out = urlTokenRegex.replace(input) { "${it.groupValues[1]}<REDACTED>" }
        out = jsonSecretRegex.replace(out) { "${it.groupValues[1]}<REDACTED>${it.groupValues[3]}" }
        out = headerSecretRegex.replace(out) { "${it.groupValues[1]}<REDACTED>" }
        return out
    }

    fun initialize(context: Context) {
        val appCtx = context.applicationContext
        synchronized(lock) {
            if (initialized) return
            initialized = true

            val dir = File(appCtx.filesDir, "logs")
            if (!dir.exists()) dir.mkdirs()
            logDir = dir
            rotateOldLogs(dir, KEEP_SESSION_FILES)

            val stamp = synchronized(fileStampFmt) { fileStampFmt.format(Date()) }
            sessionFile = File(dir, "session-$stamp.log")
            latestFile = File(dir, "tailremote-qt-latest.log")
            latestFile?.writeText("")
            sessionFile?.writeText("")

            val dm = appCtx.resources.displayMetrics
            ctxDeviceSummary = "Android ${Build.VERSION.RELEASE} (API ${Build.VERSION.SDK_INT}) | " +
                "${Build.MANUFACTURER} ${Build.MODEL} | ABIs=${Build.SUPPORTED_ABIS.joinToString(",")} | " +
                "Screen=${dm.widthPixels}x${dm.heightPixels} (density=${"%.2f".format(Locale.US, dm.density)})"
        }

        installCrashHandler()
        info("BOOT", "TailRemote Qt Android starting | $ctxDeviceSummary")
        info("BOOT", "Log file: ${latestFile?.absolutePath ?: "memory-only"}")
    }

    private fun rotateOldLogs(dir: File, keepMax: Int) {
        val files = dir.listFiles { _, name -> name.startsWith("session-") && name.endsWith(".log") }
            ?.sortedByDescending { it.lastModified() }
            ?: return
        for (i in keepMax until files.size) {
            files[i].delete()
        }
    }

    private fun installCrashHandler() {
        val prev = Thread.getDefaultUncaughtExceptionHandler()
        Thread.setDefaultUncaughtExceptionHandler { thread, throwable ->
            val stack = android.util.Log.getStackTraceString(throwable)
            val crashBanner = "\n================ UNCAUGHT EXCEPTION (${thread.name}) ================\n$stack\n=====================================================================\n"
            synchronized(lock) {
                appendToFile(latestFile, crashBanner)
                appendToFile(sessionFile, crashBanner)
            }
            prev?.uncaughtException(thread, throwable)
        }
    }

    private fun appendToFile(file: File?, text: String) {
        if (file == null) return
        try {
            FileOutputStream(file, true).use { it.write(text.toByteArray(Charsets.UTF_8)) }
        } catch (_: Throwable) {
        }
    }

    fun setSessionContext(hostUrl: String? = null, hostPlatform: String? = null, connState: String? = null) {
        synchronized(lock) {
            if (!hostUrl.isNullOrEmpty()) ctxHostUrl = redactSensitive(hostUrl)
            if (!hostPlatform.isNullOrEmpty()) ctxHostPlatform = hostPlatform
            if (!connState.isNullOrEmpty()) ctxConnState = connState
        }
    }

    fun log(severity: LogSeverity, category: String, message: String) {
        val entry = LogEntry(
            timestampMs = System.currentTimeMillis(),
            severity = severity,
            category = category.trim().uppercase(Locale.US),
            message = redactSensitive(message.trim()),
        )
        val line = entry.formattedLine() + "\n"
        val currentListeners: List<() -> Unit>
        synchronized(lock) {
            entries.add(entry)
            if (entries.size > MAX_ENTRIES) {
                entries.removeAt(0)
            }
            if (severity == LogSeverity.ERROR) errorCount++
            else if (severity == LogSeverity.WARN) warningCount++

            appendToFile(latestFile, line)
            appendToFile(sessionFile, line)
            currentListeners = listeners.toList()
        }

        try {
            mainHandler?.post { currentListeners.forEach { it() } }
        } catch (_: Throwable) {
        }
    }

    fun info(category: String, message: String) = log(LogSeverity.INFO, category, message)
    fun warn(category: String, message: String) = log(LogSeverity.WARN, category, message)
    fun error(category: String, message: String) = log(LogSeverity.ERROR, category, message)

    fun snapshot(): List<LogEntry> = synchronized(lock) { entries.toList() }
    fun errorCount(): Int = synchronized(lock) { errorCount }
    fun warningCount(): Int = synchronized(lock) { warningCount }

    fun clearMemoryCounters() {
        val currentListeners: List<() -> Unit>
        synchronized(lock) {
            entries.clear()
            errorCount = 0
            warningCount = 0
            currentListeners = listeners.toList()
        }
        try {
            mainHandler?.post { currentListeners.forEach { it() } }
        } catch (_: Throwable) {
        }
    }

    fun addListener(listener: () -> Unit) {
        synchronized(lock) { listeners.add(listener) }
    }

    fun removeListener(listener: () -> Unit) {
        synchronized(lock) { listeners.remove(listener) }
    }

    fun buildFeedbackReport(maxTailLines: Int = 160): String {
        val snap: List<LogEntry>
        val hostUrl: String
        val hostPlat: String
        val connState: String
        val devSummary: String
        val filePath: String
        val errCnt: Int
        val warnCnt: Int
        synchronized(lock) {
            snap = entries.toList()
            hostUrl = ctxHostUrl
            hostPlat = ctxHostPlatform
            connState = ctxConnState
            devSummary = ctxDeviceSummary
            filePath = latestFile?.absolutePath ?: ""
            errCnt = errorCount
            warnCnt = warningCount
        }

        val sb = StringBuilder()
        val tsNow = synchronized(isoFmt) { isoFmt.format(Date()) }
        sb.appendLine("### TailRemote Qt (Android APK) — Diagnostic Feedback Report")
        sb.appendLine("- **Timestamp**: $tsNow")
        if (devSummary.isNotEmpty()) {
            sb.appendLine("- **Device**: `$devSummary`")
        }
        if (hostUrl.isNotEmpty()) {
            sb.appendLine("- **Target Host**: `$hostUrl` (Platform: `${hostPlat.ifEmpty { "unknown" }}`, State: `${connState.ifEmpty { "unknown" }}`)")
        }
        sb.appendLine("- **Counters**: `$errCnt` error(s), `$warnCnt` warning(s)")
        if (filePath.isNotEmpty()) {
            sb.appendLine("- **Log File**: `$filePath`")
        }
        sb.appendLine()

        val issues = snap.filter { it.severity == LogSeverity.ERROR || it.severity == LogSeverity.WARN }
        if (issues.isNotEmpty()) {
            sb.appendLine("#### Warnings & Errors (${issues.size})")
            sb.appendLine("```text")
            val startErr = maxOf(0, issues.size - 40)
            for (i in startErr until issues.size) {
                sb.appendLine(issues[i].formattedLine())
            }
            sb.appendLine("```")
            sb.appendLine()
        }

        val tailCount = minOf(maxTailLines, snap.size)
        sb.appendLine("#### Recent Session Log (Last $tailCount entries)")
        sb.appendLine("```text")
        val startIdx = maxOf(0, snap.size - maxTailLines)
        for (i in startIdx until snap.size) {
            sb.appendLine(snap[i].formattedLine())
        }
        sb.appendLine("```")
        return sb.toString()
    }
}
