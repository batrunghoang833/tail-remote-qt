#include "ui/HostHubWidget.h"
#include "diag/DiagnosticLogger.h"
#include "net/TailRemoteApi.h"
#include "net/TailscaleDiscovery.h"

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMessageBox>

HostHubWidget::HostHubWidget(HostStore *store, TailRemoteApi *api, TailscaleDiscovery *discovery,
                             const QString &inputBackendSummary, QWidget *parent)
    : QWidget(parent)
    , m_store(store)
    , m_api(api)
    , m_discovery(discovery) {
    setObjectName(QStringLiteral("HostHubWidget"));
    setStyleSheet(QStringLiteral(R"(
        #HostHubWidget {
            background-color: #090b10;
            color: #f4f4f5;
        }
        QFrame#CardFrame, QFrame#SidebarFrame, QFrame#AddBarFrame {
            background-color: #111520;
            border: 1px solid #1f2637;
            border-radius: 12px;
        }
        QFrame#CardFrame:hover {
            border-color: #33415c;
        }
        QLabel#AppTitle {
            font-size: 22px;
            font-weight: 800;
            color: #ffffff;
        }
        QLabel#AppSubtitle {
            font-size: 12px;
            color: #94a3b8;
        }
        QLabel#SectionHeader {
            font-size: 13px;
            font-weight: 700;
            color: #cbd5e1;
            letter-spacing: 0.4px;
        }
        QLineEdit, QComboBox {
            background-color: #0b0e16;
            color: #f1f5f9;
            border: 1px solid #263045;
            border-radius: 8px;
            padding: 7px 10px;
            font-size: 13px;
        }
        QLineEdit:focus, QComboBox:focus {
            border-color: #3b82f6;
        }
        QPushButton {
            background-color: #1a2133;
            color: #e2e8f0;
            border: 1px solid #2a3550;
            border-radius: 8px;
            padding: 7px 14px;
            font-size: 13px;
            font-weight: 600;
        }
        QPushButton:hover {
            background-color: #242e47;
        }
        QPushButton#PrimaryBtn {
            background-color: #2563eb;
            border-color: #3b82f6;
            color: #ffffff;
        }
        QPushButton#PrimaryBtn:hover {
            background-color: #1d4ed8;
        }
        QPushButton#DangerBtn {
            background-color: rgba(239, 68, 68, 28);
            border-color: rgba(239, 68, 68, 80);
            color: #fca5a5;
        }
        QPushButton#DangerBtn:hover {
            background-color: rgba(239, 68, 68, 65);
        }
        QCheckBox {
            color: #cbd5e1;
            font-size: 12px;
            spacing: 8px;
        }
        QScrollArea {
            background: transparent;
            border: none;
        }
    )"));

    auto *rootLayout = new QHBoxLayout(this);
    rootLayout->setContentsMargins(22, 20, 22, 20);
    rootLayout->setSpacing(18);

    // ==================== LEFT COLUMN: HOST LAUNCHER ====================
    auto *leftCol = new QVBoxLayout();
    leftCol->setSpacing(14);

    auto *headerRow = new QHBoxLayout();
    auto *titleBox = new QVBoxLayout();
    titleBox->setSpacing(2);
    auto *titleLbl = new QLabel(QStringLiteral("TailRemote Qt"), this);
    titleLbl->setObjectName(QStringLiteral("AppTitle"));
    auto *subLbl = new QLabel(
        QStringLiteral("Native P2P Desktop Client · Moonlight-Style Input Engine · %1").arg(inputBackendSummary), this);
    subLbl->setObjectName(QStringLiteral("AppSubtitle"));
    titleBox->addWidget(titleLbl);
    titleBox->addWidget(subLbl);

    m_logsBtn = new QPushButton(QStringLiteral("📋 Xem Log / Báo Lỗi"), this);
    m_logsBtn->setToolTip(QStringLiteral("Mở nhật ký lỗi & Copy báo cáo gửi Feedback"));
    connect(m_logsBtn, &QPushButton::clicked, this, &HostHubWidget::openLogsRequested);

    m_scanBtn = new QPushButton(QStringLiteral("Scan Tailscale"), this);
    connect(m_scanBtn, &QPushButton::clicked, m_discovery, &TailscaleDiscovery::refreshAll);

    headerRow->addLayout(titleBox, 1);
    headerRow->addWidget(m_logsBtn);
    headerRow->addWidget(m_scanBtn);
    leftCol->addLayout(headerRow);

    // Add Host bar
    auto *addFrame = new QFrame(this);
    addFrame->setObjectName(QStringLiteral("AddBarFrame"));
    auto *addLayout = new QHBoxLayout(addFrame);
    addLayout->setContentsMargins(12, 10, 12, 10);
    addLayout->setSpacing(8);

    m_urlInput = new QLineEdit(addFrame);
    m_urlInput->setPlaceholderText(QStringLiteral("Host URL, Tailscale MagicDNS, or LAN IP (e.g. https://my-pc.ts.net:7443/?token=...)"));
    m_nameInput = new QLineEdit(addFrame);
    m_nameInput->setPlaceholderText(QStringLiteral("Alias (optional)"));
    m_nameInput->setFixedWidth(155);

    auto *addBtn = new QPushButton(QStringLiteral("+ Add & Connect"), addFrame);
    addBtn->setObjectName(QStringLiteral("PrimaryBtn"));

    connect(m_urlInput, &QLineEdit::returnPressed, this, &HostHubWidget::onAddHostSubmitted);
    connect(addBtn, &QPushButton::clicked, this, &HostHubWidget::onAddHostSubmitted);

    addLayout->addWidget(m_urlInput, 1);
    addLayout->addWidget(m_nameInput);
    addLayout->addWidget(addBtn);
    leftCol->addWidget(addFrame);

    m_statusBanner = new QLabel(QStringLiteral("Ready — select a TailRemote host or paste a share link above."), this);
    m_statusBanner->setStyleSheet(QStringLiteral("color: #94a3b8; font-size: 12px; padding-left: 4px;"));
    leftCol->addWidget(m_statusBanner);

    // Scrollable host list
    auto *scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    m_cardsContainer = new QWidget(scrollArea);
    m_cardsContainer->setStyleSheet(QStringLiteral("background: transparent;"));
    m_cardsLayout = new QVBoxLayout(m_cardsContainer);
    m_cardsLayout->setContentsMargins(0, 0, 4, 0);
    m_cardsLayout->setSpacing(10);
    m_cardsLayout->addStretch(1);
    scrollArea->setWidget(m_cardsContainer);
    leftCol->addWidget(scrollArea, 1);

    // ==================== RIGHT COLUMN: MOONLIGHT STREAM SETTINGS ====================
    auto *sidebar = new QFrame(this);
    sidebar->setObjectName(QStringLiteral("SidebarFrame"));
    sidebar->setFixedWidth(345);
    auto *sideLayout = new QVBoxLayout(sidebar);
    sideLayout->setContentsMargins(16, 16, 16, 16);
    sideLayout->setSpacing(10);

    auto *settingsHeader = new QLabel(QStringLiteral("STREAM & INPUT SETTINGS"), sidebar);
    settingsHeader->setObjectName(QStringLiteral("SectionHeader"));
    sideLayout->addWidget(settingsHeader);

    auto *grid = new QGridLayout();
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(8);

    auto makeFieldLbl = [sidebar](const QString &txt) {
        auto *l = new QLabel(txt, sidebar);
        l->setStyleSheet(QStringLiteral("color: #94a3b8; font-size: 12px;"));
        return l;
    };

    m_codecCombo = new QComboBox(sidebar);
    m_codecCombo->addItem(QStringLiteral("Auto (HEVC preferred)"), QStringLiteral("auto"));
    m_codecCombo->addItem(QStringLiteral("HEVC (H.265)"), QStringLiteral("H265"));
    m_codecCombo->addItem(QStringLiteral("H.264 (AVC)"), QStringLiteral("H264"));

    m_fpsCombo = new QComboBox(sidebar);
    for (int fps : {30, 60, 90, 120, 144}) {
        m_fpsCombo->addItem(QStringLiteral("%1 FPS").arg(fps), fps);
    }

    m_bitrateModeCombo = new QComboBox(sidebar);
    m_bitrateModeCombo->addItem(QStringLiteral("Auto (Maxxing)"), QStringLiteral("auto"));
    m_bitrateModeCombo->addItem(QStringLiteral("Data Saver (3 Mbps)"), QStringLiteral("saver"));
    m_bitrateModeCombo->addItem(QStringLiteral("Custom Bitrate"), QStringLiteral("custom"));

    m_customBitrateSlider = new QSlider(Qt::Horizontal, sidebar);
    m_customBitrateSlider->setRange(2, 150);
    m_customBitrateLabel = new QLabel(QStringLiteral("40 Mbps"), sidebar);
    m_customBitrateLabel->setStyleSheet(QStringLiteral("color: #e2e8f0; font-size: 12px; min-width: 62px;"));

    m_windowModeCombo = new QComboBox(sidebar);
    m_windowModeCombo->addItem(QStringLiteral("Fullscreen"), QStringLiteral("fullscreen"));
    m_windowModeCombo->addItem(QStringLiteral("Borderless Maximized"), QStringLiteral("borderless"));
    m_windowModeCombo->addItem(QStringLiteral("Windowed"), QStringLiteral("windowed"));

    m_scaleModeCombo = new QComboBox(sidebar);
    m_scaleModeCombo->addItem(QStringLiteral("Fit (Keep Aspect)"), QStringLiteral("fit"));
    m_scaleModeCombo->addItem(QStringLiteral("1:1 Native Pixels"), QStringLiteral("actual"));
    m_scaleModeCombo->addItem(QStringLiteral("Stretch to Fill"), QStringLiteral("stretch"));

    grid->addWidget(makeFieldLbl(QStringLiteral("Video Codec")), 0, 0);
    grid->addWidget(m_codecCombo, 0, 1);
    grid->addWidget(makeFieldLbl(QStringLiteral("Frame Rate")), 1, 0);
    grid->addWidget(m_fpsCombo, 1, 1);
    grid->addWidget(makeFieldLbl(QStringLiteral("Bitrate Mode")), 2, 0);
    grid->addWidget(m_bitrateModeCombo, 2, 1);

    auto *sliderRow = new QHBoxLayout();
    sliderRow->addWidget(m_customBitrateSlider, 1);
    sliderRow->addWidget(m_customBitrateLabel);
    grid->addWidget(makeFieldLbl(QStringLiteral("Max Bitrate")), 3, 0);
    grid->addLayout(sliderRow, 3, 1);

    grid->addWidget(makeFieldLbl(QStringLiteral("Display Mode")), 4, 0);
    grid->addWidget(m_windowModeCombo, 4, 1);
    grid->addWidget(makeFieldLbl(QStringLiteral("Video Scaling")), 5, 0);
    grid->addWidget(m_scaleModeCombo, 5, 1);
    sideLayout->addLayout(grid);

    m_autoGrabCheck = new QCheckBox(QStringLiteral("Grab OS shortcuts (Alt+Tab, Super, Ctrl+W)"), sidebar);
    m_confineCursorCheck = new QCheckBox(QStringLiteral("Confine mouse cursor inside window"), sidebar);
    m_swapCtrlSuperCheck = new QCheckBox(QStringLiteral("Swap Ctrl ↔ Super/Cmd keys"), sidebar);
    m_clipboardSyncCheck = new QCheckBox(QStringLiteral("Auto-sync clipboard bidirectionally"), sidebar);
    m_audioCheck = new QCheckBox(QStringLiteral("Play remote system audio (Opus Stereo)"), sidebar);
    m_hdrCheck = new QCheckBox(QStringLiteral("Enable 10-bit HDR (HEVC Profile 2)"), sidebar);
    m_statsHudCheck = new QCheckBox(QStringLiteral("Show performance stats HUD on start"), sidebar);
    m_selfSignedTlsCheck = new QCheckBox(QStringLiteral("Allow self-signed TLS certs on LAN/Tailnet"), sidebar);

    sideLayout->addWidget(m_autoGrabCheck);
    sideLayout->addWidget(m_confineCursorCheck);
    sideLayout->addWidget(m_swapCtrlSuperCheck);
    sideLayout->addWidget(m_clipboardSyncCheck);
    sideLayout->addWidget(m_audioCheck);
    sideLayout->addWidget(m_hdrCheck);
    sideLayout->addWidget(m_statsHudCheck);
    sideLayout->addWidget(m_selfSignedTlsCheck);

    sideLayout->addStretch(1);

    auto *hotkeysTitle = new QLabel(QStringLiteral("MOONLIGHT SESSION HOTKEYS"), sidebar);
    hotkeysTitle->setObjectName(QStringLiteral("SectionHeader"));
    sideLayout->addWidget(hotkeysTitle);

    auto *hotkeysCard = new QLabel(
        QStringLiteral(
            "Ctrl+Alt+Shift+Z  Toggle Shortcut Grab\n"
            "Ctrl+Alt+Shift+Q  Disconnect Session\n"
            "Ctrl+Alt+Shift+X  Toggle Fullscreen\n"
            "Ctrl+Alt+Shift+S  Toggle Stats HUD\n"
            "Ctrl+Alt+Shift+D  Next Remote Display\n"
            "Ctrl+Alt+Shift+M  Mute / Unmute Audio\n"
            "Ctrl+Alt+Shift+V  Type Local Clipboard\n"
            "Ctrl+Alt+Shift+L  Lock Cursor in Window\n"
            "Ctrl+Alt+Shift+B  Show/Hide Top Bar\n"
            "Ctrl+Alt+Shift+E  View / Copy Error Logs"),
        sidebar);
    hotkeysCard->setStyleSheet(QStringLiteral(
        "background-color: #0b0e16; border: 1px solid #1e2638; border-radius: 8px; padding: 9px; "
        "color: #93c5fd; font-family: 'JetBrains Mono', monospace; font-size: 11px;"));
    sideLayout->addWidget(hotkeysCard);

    rootLayout->addLayout(leftCol, 1);
    rootLayout->addWidget(sidebar);

    loadSettingsToUi();

    auto connectChange = [this](auto *widget, auto sig) {
        connect(widget, sig, this, &HostHubWidget::saveUiToSettings);
    };
    connectChange(m_codecCombo, &QComboBox::currentIndexChanged);
    connectChange(m_fpsCombo, &QComboBox::currentIndexChanged);
    connectChange(m_bitrateModeCombo, &QComboBox::currentIndexChanged);
    connect(m_customBitrateSlider, &QSlider::valueChanged, this, [this](int val) {
        m_customBitrateLabel->setText(QStringLiteral("%1 Mbps").arg(val));
        saveUiToSettings();
    });
    connectChange(m_windowModeCombo, &QComboBox::currentIndexChanged);
    connectChange(m_scaleModeCombo, &QComboBox::currentIndexChanged);
    connectChange(m_autoGrabCheck, &QCheckBox::toggled);
    connectChange(m_confineCursorCheck, &QCheckBox::toggled);
    connectChange(m_swapCtrlSuperCheck, &QCheckBox::toggled);
    connectChange(m_clipboardSyncCheck, &QCheckBox::toggled);
    connectChange(m_audioCheck, &QCheckBox::toggled);
    connectChange(m_hdrCheck, &QCheckBox::toggled);
    connectChange(m_statsHudCheck, &QCheckBox::toggled);
    connectChange(m_selfSignedTlsCheck, &QCheckBox::toggled);

    connect(m_store, &HostStore::hostsChanged, this, &HostHubWidget::rebuildHostCards);
    connect(m_discovery, &TailscaleDiscovery::scanStateChanged, this, [this](bool scanning) {
        m_scanBtn->setEnabled(!scanning);
        m_scanBtn->setText(scanning ? QStringLiteral("Scanning…") : QStringLiteral("Scan Tailscale"));
    });
    connect(m_discovery, &TailscaleDiscovery::discoverySummary, this, [this](const QString &msg) {
        m_statusBanner->setText(msg);
    });

    connect(&DiagnosticLogger::instance(), &DiagnosticLogger::countsChanged,
            this, &HostHubWidget::updateLogsButtonBadge);
    updateLogsButtonBadge(DiagnosticLogger::instance().errorCount(),
                          DiagnosticLogger::instance().warningCount());

    rebuildHostCards();
}

void HostHubWidget::updateLogsButtonBadge(int errorCount, int warningCount) {
    if (!m_logsBtn) return;
    if (errorCount > 0) {
        m_logsBtn->setText(QStringLiteral("📋 Xem Log (%1 lỗi)").arg(errorCount));
        m_logsBtn->setStyleSheet(QStringLiteral(
            "background-color: rgba(239, 68, 68, 45); border: 1px solid rgba(248, 113, 113, 140); color: #fecaca;"));
    } else if (warningCount > 0) {
        m_logsBtn->setText(QStringLiteral("📋 Xem Log (%1 cảnh báo)").arg(warningCount));
        m_logsBtn->setStyleSheet(QStringLiteral(
            "background-color: rgba(245, 158, 11, 35); border: 1px solid rgba(251, 191, 36, 120); color: #fde68a;"));
    } else {
        m_logsBtn->setText(QStringLiteral("📋 Xem Log / Báo Lỗi"));
        m_logsBtn->setStyleSheet(QString());
    }
}

void HostHubWidget::loadSettingsToUi() {
    m_loadingSettings = true;
    const StreamSettings &s = m_store->settings();

    auto setComboData = [](QComboBox *cb, const QVariant &val) {
        for (int i = 0; i < cb->count(); ++i) {
            if (cb->itemData(i) == val) {
                cb->setCurrentIndex(i);
                return;
            }
        }
    };

    setComboData(m_codecCombo, s.codec);
    setComboData(m_fpsCombo, s.fps);
    setComboData(m_bitrateModeCombo, s.bitrateMode);
    m_customBitrateSlider->setValue(s.customBitrateMbps);
    m_customBitrateLabel->setText(QStringLiteral("%1 Mbps").arg(s.customBitrateMbps));
    m_customBitrateSlider->setEnabled(s.bitrateMode == QLatin1String("custom"));
    setComboData(m_windowModeCombo, s.windowMode);
    setComboData(m_scaleModeCombo, s.scaleMode);

    m_autoGrabCheck->setChecked(s.autoGrabKeyboard);
    m_confineCursorCheck->setChecked(s.confineCursor);
    m_swapCtrlSuperCheck->setChecked(s.swapCtrlSuper);
    m_clipboardSyncCheck->setChecked(s.autoClipboardSync);
    m_audioCheck->setChecked(s.audioEnabled);
    m_hdrCheck->setChecked(s.hdrEnabled);
    m_statsHudCheck->setChecked(s.showStatsHud);
    m_selfSignedTlsCheck->setChecked(s.allowSelfSignedTls);
    m_api->setAllowSelfSignedTls(s.allowSelfSignedTls);
    m_loadingSettings = false;
}

void HostHubWidget::saveUiToSettings() {
    if (m_loadingSettings) {
        return;
    }
    StreamSettings s = m_store->settings();
    s.codec = m_codecCombo->currentData().toString();
    s.fps = m_fpsCombo->currentData().toInt();
    s.bitrateMode = m_bitrateModeCombo->currentData().toString();
    s.customBitrateMbps = m_customBitrateSlider->value();
    m_customBitrateSlider->setEnabled(s.bitrateMode == QLatin1String("custom"));
    s.windowMode = m_windowModeCombo->currentData().toString();
    s.scaleMode = m_scaleModeCombo->currentData().toString();

    s.autoGrabKeyboard = m_autoGrabCheck->isChecked();
    s.confineCursor = m_confineCursorCheck->isChecked();
    s.swapCtrlSuper = m_swapCtrlSuperCheck->isChecked();
    s.autoClipboardSync = m_clipboardSyncCheck->isChecked();
    s.audioEnabled = m_audioCheck->isChecked();
    s.hdrEnabled = m_hdrCheck->isChecked();
    s.showStatsHud = m_statsHudCheck->isChecked();
    s.allowSelfSignedTls = m_selfSignedTlsCheck->isChecked();

    m_api->setAllowSelfSignedTls(s.allowSelfSignedTls);
    m_store->setSettings(s);
}

void HostHubWidget::onAddHostSubmitted() {
    const QString raw = m_urlInput->text().trimmed();
    if (raw.isEmpty()) {
        return;
    }
    const HostEntry entry = m_store->upsertManualHost(raw, m_nameInput->text().trimmed());
    if (entry.baseUrl.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Invalid Host URL"),
                             QStringLiteral("Could not parse host address. Try e.g. https://my-pc.ts.net:7443 or 192.168.1.50:7442"));
        return;
    }
    m_urlInput->clear();
    m_nameInput->clear();
    emit connectToHostRequested(entry);
}

void HostHubWidget::rebuildHostCards() {
    while (QLayoutItem *item = m_cardsLayout->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->deleteLater();
        }
        delete item;
    }

    const QList<HostEntry> &hosts = m_store->hosts();
    if (hosts.isEmpty()) {
        auto *emptyLbl = new QLabel(
            QStringLiteral("No TailRemote hosts saved yet.\n\n"
                           "• Click \"Scan Tailscale\" to automatically discover peers running TailRemote on your Tailnet\n"
                           "• Or paste a TailRemote share URL / LAN IP (port 7442 or 7443) above to connect immediately."),
            m_cardsContainer);
        emptyLbl->setStyleSheet(QStringLiteral(
            "color: #64748b; font-size: 13px; padding: 28px; border: 1px dashed #1f293d; border-radius: 12px;"));
        emptyLbl->setWordWrap(true);
        m_cardsLayout->addWidget(emptyLbl);
        m_cardsLayout->addStretch(1);
        return;
    }

    for (const HostEntry &h : hosts) {
        auto *card = new QFrame(m_cardsContainer);
        card->setObjectName(QStringLiteral("CardFrame"));
        auto *row = new QHBoxLayout(card);
        row->setContentsMargins(16, 13, 16, 13);
        row->setSpacing(12);

        auto *infoCol = new QVBoxLayout();
        infoCol->setSpacing(3);

        const QString statusDot = h.tailRemoteReady ? QStringLiteral("🟢")
                                  : (h.online ? QStringLiteral("🟡") : QStringLiteral("⚫"));
        const QString platTag = h.platform.isEmpty() ? QString() : QStringLiteral(" · %1").arg(h.platform.toUpper());
        const QString viewersTag = h.activeConnections > 0
                                       ? QStringLiteral(" · %1 active viewer(s)").arg(h.activeConnections)
                                       : QString();

        auto *nameLbl = new QLabel(QStringLiteral("%1  %2%3%4").arg(statusDot, h.name, platTag, viewersTag), card);
        nameLbl->setStyleSheet(QStringLiteral("font-size: 15px; font-weight: 700; color: #f8fafc;"));

        auto *urlLbl = new QLabel(h.baseUrl + (h.tailscaleIp.isEmpty() ? QString() : QStringLiteral("  (%1)").arg(h.tailscaleIp)), card);
        urlLbl->setStyleSheet(QStringLiteral("font-size: 12px; color: #64748b; font-family: 'JetBrains Mono', monospace;"));

        infoCol->addWidget(nameLbl);
        infoCol->addWidget(urlLbl);
        row->addLayout(infoCol, 1);

        auto *wolBtn = new QPushButton(QStringLiteral("Wake"), card);
        wolBtn->setToolTip(QStringLiteral("Send Wake-on-LAN Magic Packet"));
        connect(wolBtn, &QPushButton::clicked, this, [this, h]() {
            QString mac = h.macAddress;
            if (mac.isEmpty()) {
                bool ok = false;
                mac = QInputDialog::getText(this, QStringLiteral("Wake-on-LAN"),
                                            QStringLiteral("Enter MAC address for %1 (e.g. AA:BB:CC:DD:EE:FF):").arg(h.name),
                                            QLineEdit::Normal, QString(), &ok).trimmed();
                if (!ok || mac.isEmpty()) return;
                if (HostEntry *mutableHost = m_store->findHostById(h.id)) {
                    mutableHost->macAddress = mac;
                    m_store->save();
                }
            }
            // Find any online ready host to act as remote LAN WoL relay too
            QString relayUrl;
            for (const HostEntry &peer : m_store->hosts()) {
                if (peer.tailRemoteReady && peer.id != h.id) {
                    relayUrl = peer.baseUrl;
                    break;
                }
            }
            m_api->sendWakeOnLan(mac, h.broadcastIp, relayUrl, [this](bool, const QString &detail) {
                m_statusBanner->setText(detail);
            });
        });
        row->addWidget(wolBtn);

        if (h.isManual) {
            auto *delBtn = new QPushButton(QStringLiteral("Remove"), card);
            delBtn->setObjectName(QStringLiteral("DangerBtn"));
            connect(delBtn, &QPushButton::clicked, this, [this, id = h.id]() {
                m_store->removeHost(id);
            });
            row->addWidget(delBtn);
        }

        auto *connBtn = new QPushButton(QStringLiteral("Connect"), card);
        connBtn->setObjectName(QStringLiteral("PrimaryBtn"));
        connect(connBtn, &QPushButton::clicked, this, [this, h]() {
            emit connectToHostRequested(h);
        });
        row->addWidget(connBtn);

        m_cardsLayout->addWidget(card);
    }

    m_cardsLayout->addStretch(1);
}
