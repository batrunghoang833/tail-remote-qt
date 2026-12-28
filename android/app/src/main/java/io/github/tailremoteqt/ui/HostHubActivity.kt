package io.github.tailremoteqt.ui

import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Build
import android.os.Bundle
import android.text.InputType
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.AdapterView
import android.widget.ArrayAdapter
import android.widget.Button
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.SeekBar
import android.widget.Spinner
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import androidx.appcompat.widget.SwitchCompat
import androidx.core.view.ViewCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import io.github.tailremoteqt.diag.DiagnosticLogger
import io.github.tailremoteqt.net.HostEntry
import io.github.tailremoteqt.net.HostStore
import io.github.tailremoteqt.net.StreamSettings
import io.github.tailremoteqt.net.TailRemoteApi

class HostHubActivity : AppCompatActivity() {

    private lateinit var store: HostStore
    private lateinit var api: TailRemoteApi

    private lateinit var logsBtn: Button
    private lateinit var scanBtn: Button
    private lateinit var urlInput: EditText
    private lateinit var nameInput: EditText
    private lateinit var statusBanner: TextView
    private lateinit var hostsContainer: LinearLayout

    private lateinit var codecSpinner: Spinner
    private lateinit var fpsSpinner: Spinner
    private lateinit var bitrateSpinner: Spinner
    private lateinit var bitrateSliderRow: LinearLayout
    private lateinit var bitrateSlider: SeekBar
    private lateinit var bitrateValueLabel: TextView
    private lateinit var touchModeSpinner: Spinner
    private lateinit var trackpadSensSlider: SeekBar
    private lateinit var trackpadSensLabel: TextView
    private lateinit var scaleSpinner: Spinner
    private lateinit var audioSwitch: SwitchCompat
    private lateinit var hdrSwitch: SwitchCompat
    private lateinit var pointerCaptureSwitch: SwitchCompat
    private lateinit var swapCtrlSuperSwitch: SwitchCompat
    private lateinit var clipboardSyncSwitch: SwitchCompat
    private lateinit var statsHudSwitch: SwitchCompat
    private lateinit var selfSignedTlsSwitch: SwitchCompat

    private var loadingUi = false
    private val logListener: () -> Unit = { updateLogsBadge() }

    private val codecValues = listOf("auto", "H265", "H264")
    private val codecLabels = listOf("Auto (Tự ưu tiên HEVC HW)", "HEVC (H.265)", "H.264 (Ổn định tối đa)")
    private val fpsValues = listOf(30, 60, 90, 120, 144)
    private val bitrateValues = listOf("auto", "saver", "custom")
    private val bitrateLabels = listOf("Auto (Maxxing không giới hạn)", "Data Saver (1080p @ 3 Mbps)", "Tùy chỉnh Mbps")
    private val touchValues = listOf("trackpad", "direct")
    private val touchLabels = listOf("Trackpad mượt (Khuyên dùng)", "Chạm trực tiếp (Direct Touch)")
    private val scaleValues = listOf("fit", "actual", "stretch")
    private val scaleLabels = listOf("Vừa màn hình (Fit)", "1:1 Pixel gốc (Actual)", "Kéo đầy màn hình (Stretch)")

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        WindowCompat.setDecorFitsSystemWindows(window, false)
        DiagnosticLogger.initialize(this)

        store = HostStore(this)
        api = TailRemoteApi(this, store)

        buildUi()
        loadSettingsToUi()
        rebuildHostCards()
        updateLogsBadge()

        DiagnosticLogger.addListener(logListener)
        probeAllHosts()
    }

    override fun onResume() {
        super.onResume()
        updateLogsBadge()
        rebuildHostCards()
    }

    override fun onDestroy() {
        DiagnosticLogger.removeListener(logListener)
        super.onDestroy()
    }

    private fun dp(v: Int): Int = (v * resources.displayMetrics.density).toInt()

    private fun buildUi() {
        val outer = ScrollView(this).apply {
            setBackgroundColor(Color.parseColor("#0A0D14"))
        }

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(16), dp(16), dp(16), dp(24))
        }
        ViewCompat.setOnApplyWindowInsetsListener(root) { v, insets ->
            val bars = insets.getInsets(WindowInsetsCompat.Type.systemBars())
            v.setPadding(dp(16) + bars.left, dp(14) + bars.top, dp(16) + bars.right, dp(24) + bars.bottom)
            insets
        }

        // Top Header
        val header = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val titleCol = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        titleCol.addView(TextView(this).apply {
            text = "TailRemote Qt"
            textSize = 22f
            setTypeface(null, Typeface.BOLD)
            setTextColor(Color.parseColor("#F8FAFC"))
        })
        titleCol.addView(TextView(this).apply {
            text = "Android Client · Moonlight Trackpad & Hardware Input"
            textSize = 12f
            setTextColor(Color.parseColor("#94A3B8"))
        })
        header.addView(titleCol, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))

        logsBtn = makeButton("📋 Log", "#1E293B") {
            startActivity(Intent(this, LogViewerActivity::class.java))
        }
        scanBtn = makeButton("🔄 Probe", "#2563EB") {
            probeAllHosts()
        }
        header.addView(logsBtn, LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            rightMargin = dp(8)
        })
        header.addView(scanBtn)
        root.addView(header, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            bottomMargin = dp(14)
        })

        // Add / Quick Connect Card
        val addCard = makeCard()
        addCard.addView(makeSectionTitle("Thêm hoặc Kết nối nhanh tới Host"))
        urlInput = makeEditText("IP Tailscale (100.x.y.z), MagicDNS (pc.ts.net), hoặc URL đầy đủ")
        nameInput = makeEditText("Tên gợi nhớ (tuỳ chọn, ví dụ: PC Nhà / Laptop)")
        addCard.addView(urlInput, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            topMargin = dp(8)
        })
        addCard.addView(nameInput, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            topMargin = dp(8)
        })

        val addBtnRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.END
        }
        val addOnlyBtn = makeButton("+ Lưu Host", "#1E293B") { onAddHost(connectAfter = false) }
        val connectNowBtn = makeButton("⚡ Kết nối ngay", "#2563EB") { onAddHost(connectAfter = true) }
        addBtnRow.addView(addOnlyBtn, LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            rightMargin = dp(8)
        })
        addBtnRow.addView(connectNowBtn)
        addCard.addView(addBtnRow, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            topMargin = dp(10)
        })
        root.addView(addCard, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            bottomMargin = dp(12)
        })

        statusBanner = TextView(this).apply {
            textSize = 12f
            setTextColor(Color.parseColor("#94A3B8"))
            text = "Mẹo: Bật Tailscale VPN trên Android trước khi kết nối IP 100.x.y.z hoặc MagicDNS."
        }
        root.addView(statusBanner, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            bottomMargin = dp(10)
        })

        // Saved Hosts Card
        val hostsCard = makeCard()
        hostsCard.addView(makeSectionTitle("Danh sách Host đã lưu"))
        hostsContainer = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
        }
        hostsCard.addView(hostsContainer, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            topMargin = dp(8)
        })
        root.addView(hostsCard, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            bottomMargin = dp(12)
        })

        // Settings Card
        val cfgCard = makeCard()
        cfgCard.addView(makeSectionTitle("Cấu hình Stream & Điều khiển"))

        codecSpinner = addSpinnerRow(cfgCard, "Video Codec", codecLabels)
        fpsSpinner = addSpinnerRow(cfgCard, "Tần số quét (FPS)", fpsValues.map { "$it FPS" })
        bitrateSpinner = addSpinnerRow(cfgCard, "Bitrate", bitrateLabels)

        bitrateSliderRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            visibility = View.GONE
        }
        bitrateValueLabel = TextView(this).apply {
            textSize = 13f
            setTextColor(Color.parseColor("#93C5FD"))
            setTypeface(null, Typeface.BOLD)
            setPadding(dp(8), 0, 0, 0)
        }
        bitrateSlider = SeekBar(this).apply {
            max = 149 // 1..150
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, p: Int, fromUser: Boolean) {
                    bitrateValueLabel.text = "${p + 1} Mbps"
                    if (fromUser && !loadingUi) saveUiToSettings()
                }
                override fun onStartTrackingTouch(sb: SeekBar?) {}
                override fun onStopTrackingTouch(sb: SeekBar?) {}
            })
        }
        bitrateSliderRow.addView(bitrateSlider, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        bitrateSliderRow.addView(bitrateValueLabel)
        cfgCard.addView(bitrateSliderRow, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            topMargin = dp(6)
        })

        touchModeSpinner = addSpinnerRow(cfgCard, "Chế độ chạm màn hình", touchLabels)

        val sensRow = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
        }
        val sensHeader = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        sensHeader.addView(TextView(this).apply {
            text = "Độ nhạy Trackpad"
            textSize = 13f
            setTextColor(Color.parseColor("#CBD5E1"))
        }, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
        trackpadSensLabel = TextView(this).apply {
            textSize = 13f
            setTextColor(Color.parseColor("#93C5FD"))
            setTypeface(null, Typeface.BOLD)
        }
        sensHeader.addView(trackpadSensLabel)
        trackpadSensSlider = SeekBar(this).apply {
            max = 26 // 0.40 .. 3.00 step 0.10
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, p: Int, fromUser: Boolean) {
                    val v = 0.4 + p * 0.1
                    trackpadSensLabel.text = "${"%.1f".format(v)}x"
                    if (fromUser && !loadingUi) saveUiToSettings()
                }
                override fun onStartTrackingTouch(sb: SeekBar?) {}
                override fun onStopTrackingTouch(sb: SeekBar?) {}
            })
        }
        sensRow.addView(sensHeader)
        sensRow.addView(trackpadSensSlider)
        cfgCard.addView(sensRow, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            topMargin = dp(10)
        })

        scaleSpinner = addSpinnerRow(cfgCard, "Tỷ lệ hiển thị video", scaleLabels)

        audioSwitch = addSwitchRow(cfgCard, "Âm thanh từ xa (Opus Stereo)")
        hdrSwitch = addSwitchRow(cfgCard, "Ưu tiên HDR 10-bit (nếu máy chủ hỗ trợ)")
        pointerCaptureSwitch = addSwitchRow(cfgCard, "Bắt chuột ngoài (USB/Bluetooth Pointer Capture)")
        swapCtrlSuperSwitch = addSwitchRow(cfgCard, "Đảo phím Ctrl ↔ Win/Super")
        clipboardSyncSwitch = addSwitchRow(cfgCard, "Đồng bộ Clipboard & thông báo File từ PC")
        statsHudSwitch = addSwitchRow(cfgCard, "Tự động mở Stats HUD khi kết nối")
        selfSignedTlsSwitch = addSwitchRow(cfgCard, "Cho phép chứng chỉ HTTPS tự ký (Tailscale/LAN)")

        root.addView(cfgCard)
        outer.addView(root)
        setContentView(outer)
    }

    private fun makeCard(): LinearLayout = LinearLayout(this).apply {
        orientation = LinearLayout.VERTICAL
        setPadding(dp(14), dp(14), dp(14), dp(14))
        background = GradientDrawable().apply {
            setColor(Color.parseColor("#121826"))
            setStroke(dp(1), Color.parseColor("#25324B"))
            cornerRadius = dp(14).toFloat()
        }
    }

    private fun makeSectionTitle(title: String): TextView = TextView(this).apply {
        text = title
        textSize = 15f
        setTypeface(null, Typeface.BOLD)
        setTextColor(Color.parseColor("#F8FAFC"))
    }

    private fun makeEditText(hintStr: String): EditText = EditText(this).apply {
        hint = hintStr
        setHintTextColor(Color.parseColor("#64748B"))
        setTextColor(Color.parseColor("#F8FAFC"))
        textSize = 14f
        isSingleLine = true
        setPadding(dp(12), dp(10), dp(12), dp(10))
        background = GradientDrawable().apply {
            setColor(Color.parseColor("#0F141E"))
            setStroke(dp(1), Color.parseColor("#2E3B55"))
            cornerRadius = dp(10).toFloat()
        }
    }

    private fun makeButton(label: String, bgHex: String, onClick: () -> Unit): Button = Button(this).apply {
        text = label
        isAllCaps = false
        textSize = 13f
        setTextColor(Color.parseColor("#F8FAFC"))
        setPadding(dp(14), dp(8), dp(14), dp(8))
        minHeight = 0
        minimumHeight = 0
        background = GradientDrawable().apply {
            setColor(Color.parseColor(bgHex))
            cornerRadius = dp(10).toFloat()
        }
        setOnClickListener { onClick() }
    }

    private fun addSpinnerRow(parent: LinearLayout, label: String, options: List<String>): Spinner {
        val labelView = TextView(this).apply {
            text = label
            textSize = 13f
            setTextColor(Color.parseColor("#CBD5E1"))
        }
        val spinner = Spinner(this).apply {
            val adapter = object : ArrayAdapter<String>(this@HostHubActivity, android.R.layout.simple_spinner_item, options) {
                override fun getView(position: Int, convertView: View?, parentView: ViewGroup): View {
                    val v = super.getView(position, convertView, parentView) as TextView
                    v.setTextColor(Color.parseColor("#F8FAFC"))
                    v.textSize = 14f
                    v.setPadding(dp(4), dp(4), dp(4), dp(4))
                    return v
                }
                override fun getDropDownView(position: Int, convertView: View?, parentView: ViewGroup): View {
                    val v = super.getDropDownView(position, convertView, parentView) as TextView
                    v.setTextColor(Color.parseColor("#F8FAFC"))
                    v.setBackgroundColor(Color.parseColor("#182032"))
                    v.textSize = 14f
                    v.setPadding(dp(14), dp(12), dp(14), dp(12))
                    return v
                }
            }
            adapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item)
            this.adapter = adapter
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#0F141E"))
                setStroke(dp(1), Color.parseColor("#2E3B55"))
                cornerRadius = dp(10).toFloat()
            }
            setPadding(dp(8), dp(6), dp(8), dp(6))
            onItemSelectedListener = object : AdapterView.OnItemSelectedListener {
                override fun onItemSelected(p0: AdapterView<*>?, p1: View?, p2: Int, p3: Long) {
                    if (!loadingUi) saveUiToSettings()
                }
                override fun onNothingSelected(p0: AdapterView<*>?) {}
            }
        }
        parent.addView(labelView, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            topMargin = dp(10)
            bottomMargin = dp(4)
        })
        parent.addView(spinner, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT))
        return spinner
    }

    private fun addSwitchRow(parent: LinearLayout, label: String): SwitchCompat {
        val sw = SwitchCompat(this).apply {
            text = label
            textSize = 13.5f
            setTextColor(Color.parseColor("#E2E8F0"))
            setOnCheckedChangeListener { _, _ ->
                if (!loadingUi) saveUiToSettings()
            }
        }
        parent.addView(sw, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            topMargin = dp(8)
        })
        return sw
    }

    private fun loadSettingsToUi() {
        loadingUi = true
        val s = store.settings
        codecSpinner.setSelection(codecValues.indexOf(s.codec).coerceAtLeast(0))
        fpsSpinner.setSelection(fpsValues.indexOf(s.fps).let { if (it >= 0) it else 1 })
        bitrateSpinner.setSelection(bitrateValues.indexOf(s.bitrateMode).coerceAtLeast(0))
        bitrateSlider.progress = (s.customBitrateMbps - 1).coerceIn(0, 149)
        bitrateValueLabel.text = "${s.customBitrateMbps} Mbps"
        bitrateSliderRow.visibility = if (s.bitrateMode == "custom") View.VISIBLE else View.GONE
        touchModeSpinner.setSelection(touchValues.indexOf(s.touchMode).coerceAtLeast(0))
        val sensProg = ((s.trackpadSensitivity - 0.4) / 0.1).toInt().coerceIn(0, 26)
        trackpadSensSlider.progress = sensProg
        trackpadSensLabel.text = "${"%.1f".format(0.4 + sensProg * 0.1)}x"
        scaleSpinner.setSelection(scaleValues.indexOf(s.scaleMode).coerceAtLeast(0))

        audioSwitch.isChecked = s.audioEnabled
        hdrSwitch.isChecked = s.hdrEnabled
        pointerCaptureSwitch.isChecked = s.captureExternalPointer
        swapCtrlSuperSwitch.isChecked = s.swapCtrlSuper
        clipboardSyncSwitch.isChecked = s.autoClipboardSync
        statsHudSwitch.isChecked = s.showStatsHud
        selfSignedTlsSwitch.isChecked = s.allowSelfSignedTls
        loadingUi = false
    }

    private fun saveUiToSettings() {
        val brMode = bitrateValues.getOrElse(bitrateSpinner.selectedItemPosition) { "auto" }
        bitrateSliderRow.visibility = if (brMode == "custom") View.VISIBLE else View.GONE

        val updated = StreamSettings(
            codec = codecValues.getOrElse(codecSpinner.selectedItemPosition) { "auto" },
            fps = fpsValues.getOrElse(fpsSpinner.selectedItemPosition) { 60 },
            bitrateMode = brMode,
            customBitrateMbps = bitrateSlider.progress + 1,
            scaleMode = scaleValues.getOrElse(scaleSpinner.selectedItemPosition) { "fit" },
            touchMode = touchValues.getOrElse(touchModeSpinner.selectedItemPosition) { "trackpad" },
            trackpadSensitivity = 0.4 + trackpadSensSlider.progress * 0.1,
            audioEnabled = audioSwitch.isChecked,
            hdrEnabled = hdrSwitch.isChecked,
            captureExternalPointer = pointerCaptureSwitch.isChecked,
            swapCtrlSuper = swapCtrlSuperSwitch.isChecked,
            autoClipboardSync = clipboardSyncSwitch.isChecked,
            showStatsHud = statsHudSwitch.isChecked,
            allowSelfSignedTls = selfSignedTlsSwitch.isChecked,
        )
        store.updateSettings(updated)
    }

    private fun onAddHost(connectAfter: Boolean) {
        val raw = urlInput.text.toString().trim()
        val name = nameInput.text.toString().trim()
        val entry = store.upsertManualHost(raw, name)
        if (entry == null) {
            Toast.makeText(this, "Vui lòng nhập IP, MagicDNS hoặc URL hợp lệ.", Toast.LENGTH_SHORT).show()
            return
        }
        urlInput.setText("")
        nameInput.setText("")
        rebuildHostCards()
        probeSingleHost(entry)
        if (connectAfter) {
            launchStream(entry)
        }
    }

    private fun probeAllHosts() {
        val hosts = store.hostsSnapshot()
        if (hosts.isEmpty()) {
            statusBanner.text = "Chưa có host nào. Nhập IP Tailscale (100.x.y.z) hoặc hostname.ts.net để bắt đầu."
            return
        }
        statusBanner.text = "Đang kiểm tra trạng thái ${hosts.size} host..."
        for (h in hosts) {
            probeSingleHost(h)
        }
    }

    private fun probeSingleHost(host: HostEntry) {
        api.fetchStatus(host.baseUrl, 2400) { ok, status, err ->
            if (ok && status != null) {
                val peerMac = status.wakeablePeers.firstOrNull { it.name.equals(status.name, ignoreCase = true) }
                store.updateHostRuntimeStatus(
                    baseUrl = host.baseUrl,
                    name = status.name,
                    platform = status.platform,
                    online = true,
                    ready = true,
                    connections = status.connections,
                    macHint = peerMac?.mac ?: "",
                    broadcastHint = peerMac?.broadcast ?: "",
                )
            } else {
                val reachableAuth = err.authRequired
                store.updateHostRuntimeStatus(
                    baseUrl = host.baseUrl,
                    name = "",
                    platform = "",
                    online = reachableAuth,
                    ready = false,
                    connections = 0,
                )
            }
            rebuildHostCards()
        }
    }

    private fun rebuildHostCards() {
        hostsContainer.removeAllViews()
        val hosts = store.hostsSnapshot()
        if (hosts.isEmpty()) {
            hostsContainer.addView(TextView(this).apply {
                text = "Danh sách host trống. Thêm host ở khung phía trên để lưu nhanh."
                textSize = 13f
                setTextColor(Color.parseColor("#64748B"))
                setPadding(0, dp(6), 0, dp(6))
            })
            return
        }

        for (h in hosts) {
            val card = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
                setPadding(dp(12), dp(10), dp(12), dp(10))
                background = GradientDrawable().apply {
                    setColor(Color.parseColor("#0F141E"))
                    setStroke(dp(1), Color.parseColor(if (h.online) "#1D4ED8" else "#25324B"))
                    cornerRadius = dp(10).toFloat()
                }
            }

            val topRow = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
            }
            val statusDot = if (h.online) (if (h.ready) "🟢" else "🟡") else "⚫"
            val plat = h.platform.ifBlank { "Host" }
            val title = TextView(this).apply {
                text = "$statusDot ${h.name.ifBlank { h.baseUrl }}  ($plat)"
                textSize = 14.5f
                setTypeface(null, Typeface.BOLD)
                setTextColor(Color.parseColor("#F8FAFC"))
            }
            topRow.addView(title, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
            card.addView(topRow)

            card.addView(TextView(this).apply {
                val subState = when {
                    h.ready -> "Sẵn sàng · ${h.activeConnections} phiên đang mở"
                    h.online -> "Cần nhập mã truy cập (PIN/Token)"
                    else -> "Offline / Chưa phản hồi"
                }
                text = "${h.baseUrl}\n$subState"
                textSize = 12f
                setTextColor(Color.parseColor("#94A3B8"))
                setPadding(0, dp(4), 0, dp(8))
            })

            val btnRow = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.END
            }
            val connectBtn = makeButton("▶ Kết nối", "#2563EB") { launchStream(h) }
            val editBtn = makeButton("✏ Sửa", "#1E293B") { showEditHostDialog(h) }
            val delBtn = makeButton("🗑", "#334155") {
                store.removeHost(h.id)
                rebuildHostCards()
            }

            if (h.macAddress.isNotEmpty()) {
                val wolBtn = makeButton("⏰ WoL", "#0F766E") {
                    api.sendWakeOnLan(h.macAddress, h.broadcastIp, "") { ok, detail ->
                        Toast.makeText(this, if (ok) "WoL: $detail" else "WoL lỗi: $detail", Toast.LENGTH_SHORT).show()
                    }
                }
                btnRow.addView(wolBtn, LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                    rightMargin = dp(6)
                })
            }

            btnRow.addView(connectBtn, LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                rightMargin = dp(6)
            })
            btnRow.addView(editBtn, LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                rightMargin = dp(6)
            })
            btnRow.addView(delBtn)
            card.addView(btnRow)

            hostsContainer.addView(card, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
                bottomMargin = dp(8)
            })
        }
    }

    private fun showEditHostDialog(host: HostEntry) {
        val box = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(18), dp(10), dp(18), dp(4))
        }
        val nameEd = EditText(this).apply { hint = "Tên hiển thị"; setText(host.name) }
        val macEd = EditText(this).apply { hint = "MAC Wake-on-LAN (vd: AA:BB:CC:DD:EE:FF)"; setText(host.macAddress) }
        val bcEd = EditText(this).apply { hint = "Broadcast IP (tuỳ chọn)"; setText(host.broadcastIp) }
        val tokEd = EditText(this).apply {
            hint = "Token đăng nhập (để trống nếu giữ cũ)"
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD
        }
        listOf(nameEd, macEd, bcEd, tokEd).forEach { box.addView(it) }

        AlertDialog.Builder(this)
            .setTitle("Chỉnh sửa ${host.name}")
            .setView(box)
            .setPositiveButton("Lưu") { _, _ ->
                store.updateHostWol(host.id, macEd.text.toString(), bcEd.text.toString(), nameEd.text.toString())
                val newTok = tokEd.text.toString().trim()
                if (newTok.isNotEmpty()) {
                    store.setHostSavedToken(host.baseUrl, newTok)
                }
                rebuildHostCards()
            }
            .setNegativeButton("Hủy", null)
            .show()
    }

    private fun updateLogsBadge() {
        val errs = DiagnosticLogger.errorCount()
        val warns = DiagnosticLogger.warningCount()
        when {
            errs > 0 -> {
                logsBtn.text = "📋 Log ($errs!)"
                logsBtn.background = GradientDrawable().apply {
                    setColor(Color.parseColor("#B91C1C"))
                    cornerRadius = dp(10).toFloat()
                }
            }
            warns > 0 -> {
                logsBtn.text = "📋 Log ($warns)"
                logsBtn.background = GradientDrawable().apply {
                    setColor(Color.parseColor("#B45309"))
                    cornerRadius = dp(10).toFloat()
                }
            }
            else -> {
                logsBtn.text = "📋 Log"
                logsBtn.background = GradientDrawable().apply {
                    setColor(Color.parseColor("#1E293B"))
                    cornerRadius = dp(10).toFloat()
                }
            }
        }
    }

    private fun launchStream(host: HostEntry) {
        val intent = Intent(this, StreamActivity::class.java).apply {
            putExtra(StreamActivity.EXTRA_HOST_URL, host.baseUrl)
            putExtra(StreamActivity.EXTRA_HOST_NAME, host.name)
            putExtra(StreamActivity.EXTRA_HOST_TOKEN, host.savedToken)
            putExtra(StreamActivity.EXTRA_LAST_DISPLAY, host.lastDisplayId)
        }
        startActivity(intent)
    }
}
