package io.github.tailremoteqt.ui

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.text.SpannableStringBuilder
import android.text.Spanned
import android.text.style.ForegroundColorSpan
import android.view.Gravity
import android.view.ViewGroup
import android.widget.Button
import android.widget.HorizontalScrollView
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.app.AppCompatActivity
import io.github.tailremoteqt.diag.DiagnosticLogger
import io.github.tailremoteqt.diag.LogSeverity

class LogViewerActivity : AppCompatActivity() {

    private lateinit var summaryView: TextView
    private lateinit var logTextView: TextView
    private lateinit var scrollView: ScrollView
    private var minLevel = 0 // 0=All, 1=Warn+Error, 2=Error

    private val listener: () -> Unit = { renderLogs() }
    private val mainHandler = Handler(Looper.getMainLooper())

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        val dp = resources.displayMetrics.density
        fun px(v: Int) = (v * dp).toInt()

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.parseColor("#0A0D14"))
            setPadding(px(14), px(14), px(14), px(14))
        }

        // Top bar
        val header = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val backBtn = makePillButton("← Đóng", "#1E293B") { finish() }
        val titleView = TextView(this).apply {
            text = "Nhật ký chẩn đoán & Báo lỗi"
            textSize = 17f
            setTypeface(null, Typeface.BOLD)
            setTextColor(Color.parseColor("#F8FAFC"))
            setPadding(px(10), 0, 0, 0)
        }
        header.addView(backBtn)
        header.addView(titleView, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        root.addView(header)

        summaryView = TextView(this).apply {
            textSize = 13f
            setTextColor(Color.parseColor("#94A3B8"))
            setPadding(0, px(8), 0, px(8))
        }
        root.addView(summaryView)

        // Filter & Action buttons
        val actionsScroll = HorizontalScrollView(this).apply {
            isHorizontalScrollBarEnabled = false
        }
        val actionsRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }

        val copyBtn = makePillButton("📋 Copy Báo Cáo Lỗi (Feedback)", "#2563EB") {
            copyFeedbackReport(this)
            Toast.makeText(this, "Đã copy toàn bộ báo cáo lỗi (đã ẩn token/mật khẩu)!", Toast.LENGTH_LONG).show()
        }
        val allBtn = makePillButton("Tất cả", "#1E293B") {
            minLevel = 0; renderLogs()
        }
        val warnErrBtn = makePillButton("Lỗi & Cảnh báo", "#1E293B") {
            minLevel = 1; renderLogs()
        }
        val errOnlyBtn = makePillButton("Chỉ Lỗi", "#1E293B") {
            minLevel = 2; renderLogs()
        }
        val clearBtn = makePillButton("Xóa bộ đếm", "#334155") {
            DiagnosticLogger.clearMemoryCounters()
            renderLogs()
        }

        val gap = px(8)
        listOf(copyBtn, allBtn, warnErrBtn, errOnlyBtn, clearBtn).forEachIndexed { idx, btn ->
            val lp = LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT)
            if (idx > 0) lp.leftMargin = gap
            actionsRow.addView(btn, lp)
        }
        actionsScroll.addView(actionsRow)
        root.addView(actionsScroll, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            bottomMargin = px(10)
        })

        logTextView = TextView(this).apply {
            typeface = Typeface.MONOSPACE
            textSize = 11.5f
            setTextIsSelectable(true)
            setPadding(px(12), px(12), px(12), px(12))
            setTextColor(Color.parseColor("#CBD5E1"))
        }

        scrollView = ScrollView(this).apply {
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#0F141E"))
                setStroke(px(1), Color.parseColor("#25324B"))
                cornerRadius = px(12).toFloat()
            }
            addView(logTextView)
        }
        root.addView(scrollView, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f))

        setContentView(root)
        DiagnosticLogger.addListener(listener)
        renderLogs()
    }

    override fun onDestroy() {
        DiagnosticLogger.removeListener(listener)
        super.onDestroy()
    }

    private fun renderLogs() {
        val snap = DiagnosticLogger.snapshot()
        val errs = DiagnosticLogger.errorCount()
        val warns = DiagnosticLogger.warningCount()
        summaryView.text = "${snap.size} dòng · $errs lỗi · $warns cảnh báo · Tự động ẩn token/mật khẩu"

        val ssb = SpannableStringBuilder()
        var visible = 0
        val startIdx = maxOf(0, snap.size - 500)
        for (i in startIdx until snap.size) {
            val e = snap[i]
            val pass = when (minLevel) {
                2 -> e.severity == LogSeverity.ERROR
                1 -> e.severity == LogSeverity.ERROR || e.severity == LogSeverity.WARN
                else -> true
            }
            if (!pass) continue
            visible++
            val line = e.formattedLine() + "\n"
            val s = ssb.length
            ssb.append(line)
            val color = when (e.severity) {
                LogSeverity.ERROR -> Color.parseColor("#F87171")
                LogSeverity.WARN -> Color.parseColor("#FBBF24")
                LogSeverity.INFO -> Color.parseColor("#CBD5E1")
            }
            ssb.setSpan(ForegroundColorSpan(color), s, ssb.length, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE)
        }

        if (visible == 0) {
            ssb.append("Chưa có log nào phù hợp với bộ lọc hiện tại.")
        }
        logTextView.text = ssb
        mainHandler.post { scrollView.fullScroll(ScrollView.FOCUS_DOWN) }
    }

    private fun makePillButton(label: String, bgHex: String, onClick: () -> Unit): Button {
        val dp = resources.displayMetrics.density
        return Button(this).apply {
            text = label
            isAllCaps = false
            textSize = 13f
            setTextColor(Color.parseColor("#F8FAFC"))
            background = GradientDrawable().apply {
                setColor(Color.parseColor(bgHex))
                cornerRadius = 10f * dp
            }
            setPadding((14 * dp).toInt(), (8 * dp).toInt(), (14 * dp).toInt(), (8 * dp).toInt())
            minHeight = 0
            minimumHeight = 0
            setOnClickListener { onClick() }
        }
    }

    companion object {
        fun copyFeedbackReport(context: Context) {
            val report = DiagnosticLogger.buildFeedbackReport()
            val cm = context.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
            cm?.setPrimaryClip(ClipData.newPlainText("TailRemote Qt Diagnostic Report", report))
        }
    }
}
