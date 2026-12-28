#include "ui/StreamSessionWidget.h"
#include "diag/DiagnosticLogger.h"
#include "input/EvdevKeyMap.h"
#include "input/TailRemoteProtocol.h"
#include "net/ClipboardFileSync.h"
#include "platform/NativeInputGrabber.h"
#include "rtc/LocalRtcBridge.h"
#include "ui/FloatingToolbar.h"
#include "ui/LogViewerDialog.h"
#include "ui/StatsOverlayWidget.h"

#include <QApplication>
#include <QClipboard>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMessageBox>
#include <QMimeData>
#include <QResizeEvent>
#include <QScreen>
#include <QVBoxLayout>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineSettings>
#include <algorithm>

namespace {

class LoggingWebEnginePage : public QWebEnginePage {
public:
    explicit LoggingWebEnginePage(QObject *parent = nullptr)
        : QWebEnginePage(parent) {}

protected:
    void javaScriptConsoleMessage(JavaScriptConsoleMessageLevel level, const QString &message,
                                  int lineNumber, const QString &sourceID) override {
        Q_UNUSED(sourceID);
        const QString formatted = QStringLiteral("JS(line %1): %2").arg(lineNumber).arg(message);
        if (level == ErrorMessageLevel) {
            TR_LOG_ERROR(QStringLiteral("WEBENGINE"), formatted);
        } else if (level == WarningMessageLevel) {
            TR_LOG_WARN(QStringLiteral("WEBENGINE"), formatted);
        } else {
            TR_LOG_INFO(QStringLiteral("WEBENGINE"), formatted);
        }
    }
};

} // namespace

StreamSessionWidget::StreamSessionWidget(HostStore *store,
                                         TailRemoteApi *api,
                                         ClipboardFileSync *clipboardSync,
                                         NativeInputGrabber *nativeGrabber,
                                         StreamInputFilter *inputFilter,
                                         QWidget *parent)
    : QWidget(parent)
    , m_store(store)
    , m_api(api)
    , m_clipboardSync(clipboardSync)
    , m_nativeGrabber(nativeGrabber)
    , m_inputFilter(inputFilter)
    , m_rtcBridge(new LocalRtcBridge(this))
    , m_toastTimer(new QTimer(this))
    , m_hostStatsTimer(new QTimer(this))
    , m_reconnectTimer(new QTimer(this)) {
    setObjectName(QStringLiteral("StreamSessionWidget"));
    setAcceptDrops(true);
    setMouseTracking(true);
    setStyleSheet(QStringLiteral("#StreamSessionWidget { background-color: #07080b; }"));

    m_rtcBridge->start();

    // Underlying zero-UI WebRTC video surface
    m_webView = new QWebEngineView(this);
    auto *loggingPage = new LoggingWebEnginePage(m_webView);
    loggingPage->setBackgroundColor(QColor(7, 8, 11));
    m_webView->setPage(loggingPage);
    m_webView->setContextMenuPolicy(Qt::NoContextMenu);
    m_webView->setMouseTracking(true);
    m_webView->installEventFilter(this);
    m_webView->settings()->setAttribute(QWebEngineSettings::PlaybackRequiresUserGesture, false);
    m_webView->settings()->setAttribute(QWebEngineSettings::WebRTCPublicInterfacesOnly, false);
    m_webView->settings()->setAttribute(QWebEngineSettings::Accelerated2dCanvasEnabled, true);
    m_webView->settings()->setAttribute(QWebEngineSettings::WebGLEnabled, true);
    m_webView->settings()->setAttribute(QWebEngineSettings::ScrollAnimatorEnabled, false);
    m_webView->setUrl(m_rtcBridge->enginePageUrl());

    connect(m_webView, &QWebEngineView::renderProcessTerminated, this,
            [](QWebEnginePage::RenderProcessTerminationStatus status, int exitCode) {
                TR_LOG_ERROR(QStringLiteral("WEBENGINE"),
                             QStringLiteral("WebEngine render process terminated (status=%1, exitCode=%2)")
                                 .arg(static_cast<int>(status))
                                 .arg(exitCode));
            });

    connect(m_webView, &QWebEngineView::loadFinished, this, [this](bool) {
        enableChildMouseTracking();
    });

    // Performance Stats HUD (top-left, transparent to mouse clicks)
    m_statsHud = new StatsOverlayWidget(this);
    m_statsHud->hide();

    // Collapsible Floating Top Pill Toolbar
    m_toolbar = new FloatingToolbar(this);
    m_toolbar->hide();

    // Connecting / Reconnecting Card Overlay
    m_connectingOverlay = new QWidget(this);
    m_connectingOverlay->setObjectName(QStringLiteral("ConnectingOverlay"));
    m_connectingOverlay->setStyleSheet(QStringLiteral(R"(
        #ConnectingOverlay {
            background-color: rgba(8, 10, 15, 224);
            border: 1px solid rgba(255, 255, 255, 28);
            border-radius: 14px;
        }
        QLabel#ConnTitle { color: #f8fafc; font-size: 16px; font-weight: 700; }
        QLabel#ConnSub { color: #94a3b8; font-size: 12px; }
        QPushButton {
            background-color: #1e293b; color: #f1f5f9; border: 1px solid #334155;
            border-radius: 8px; padding: 7px 16px; font-weight: 600;
        }
        QPushButton:hover { background-color: #2563eb; border-color: #3b82f6; }
    )"));
    auto *connLayout = new QVBoxLayout(m_connectingOverlay);
    connLayout->setContentsMargins(26, 22, 26, 22);
    connLayout->setSpacing(10);
    m_connectingTitle = new QLabel(QStringLiteral("Connecting…"), m_connectingOverlay);
    m_connectingTitle->setObjectName(QStringLiteral("ConnTitle"));
    m_connectingTitle->setAlignment(Qt::AlignCenter);
    m_connectingSub = new QLabel(QString(), m_connectingOverlay);
    m_connectingSub->setObjectName(QStringLiteral("ConnSub"));
    m_connectingSub->setAlignment(Qt::AlignCenter);
    m_connectingSub->setWordWrap(true);

    auto *connBtns = new QHBoxLayout();
    m_retryBtn = new QPushButton(QStringLiteral("Reconnect"), m_connectingOverlay);
    m_copyLogBtn = new QPushButton(QStringLiteral("📋 Copy Log Lỗi"), m_connectingOverlay);
    m_viewLogBtn = new QPushButton(QStringLiteral("Xem Log"), m_connectingOverlay);
    m_backHubBtn = new QPushButton(QStringLiteral("Back to Hosts"), m_connectingOverlay);
    connBtns->addStretch(1);
    connBtns->addWidget(m_retryBtn);
    connBtns->addWidget(m_copyLogBtn);
    connBtns->addWidget(m_viewLogBtn);
    connBtns->addWidget(m_backHubBtn);
    connBtns->addStretch(1);
    connLayout->addWidget(m_connectingTitle);
    connLayout->addWidget(m_connectingSub);
    connLayout->addLayout(connBtns);
    m_connectingOverlay->hide();

    connect(m_retryBtn, &QPushButton::clicked, this, [this]() {
        m_reconnectAttempt = 0;
        connectAndFetchStatus(false);
    });
    connect(m_copyLogBtn, &QPushButton::clicked, this, [this]() {
        LogViewerDialog::copyFeedbackReportToClipboard();
        m_copyLogBtn->setText(QStringLiteral("✅ Đã Copy Log!"));
        QTimer::singleShot(2500, this, [this]() {
            m_copyLogBtn->setText(QStringLiteral("📋 Copy Log Lỗi"));
        });
    });
    connect(m_viewLogBtn, &QPushButton::clicked, this, &StreamSessionWidget::requestOpenLogViewer);
    connect(m_backHubBtn, &QPushButton::clicked, this, [this]() {
        stopSession(true);
    });

    // Toast notification pill (bottom-right)
    m_toastWidget = new QWidget(this);
    m_toastWidget->setObjectName(QStringLiteral("ToastWidget"));
    m_toastWidget->setFocusPolicy(Qt::NoFocus);
    m_toastWidget->setStyleSheet(QStringLiteral(R"(
        #ToastWidget {
            background-color: rgba(15, 19, 30, 235);
            border: 1px solid rgba(96, 165, 250, 90);
            border-radius: 10px;
        }
        QLabel { color: #f1f5f9; font-size: 12px; font-weight: 600; }
        QPushButton {
            background-color: #2563eb; color: #ffffff; border: none;
            border-radius: 6px; padding: 4px 10px; font-size: 12px; font-weight: 700;
        }
    )"));
    auto *toastLayout = new QHBoxLayout(m_toastWidget);
    toastLayout->setContentsMargins(14, 8, 14, 8);
    toastLayout->setSpacing(10);
    m_toastLabel = new QLabel(m_toastWidget);
    m_toastActionBtn = new QPushButton(QStringLiteral("Download"), m_toastWidget);
    m_toastActionBtn->setFocusPolicy(Qt::NoFocus);
    toastLayout->addWidget(m_toastLabel);
    toastLayout->addWidget(m_toastActionBtn);
    m_toastWidget->hide();

    m_toastTimer->setSingleShot(true);
    connect(m_toastTimer, &QTimer::timeout, m_toastWidget, &QWidget::hide);
    connect(m_toastActionBtn, &QPushButton::clicked, m_clipboardSync, &ClipboardFileSync::downloadPendingRemoteFiles);

    // Wire Input Filter targets (exclude FloatingToolbar and ConnectingOverlay so their buttons work normally!)
    m_inputFilter->setTargetViewport(m_webView, m_toolbar, m_connectingOverlay);

    connect(m_inputFilter, &StreamInputFilter::sendReliablePacket,
            m_rtcBridge, &LocalRtcBridge::sendReliableInputPacket);
    connect(m_inputFilter, &StreamInputFilter::sendUnreliableMousePacket,
            m_rtcBridge, &LocalRtcBridge::sendUnreliableMousePacket);
    connect(m_inputFilter, &StreamInputFilter::moonlightActionTriggered,
            this, &StreamSessionWidget::onMoonlightAction);
    connect(m_inputFilter, &StreamInputFilter::topEdgeRevealed, this, [this]() {
        if (m_active && m_connectingOverlay->isHidden()) {
            m_toolbar->revealTemporarily(2600);
            layoutOverlays();
        }
    });

    // Wire WebRTC Bridge signals
    connect(m_rtcBridge, &LocalRtcBridge::offerCreated, this, &StreamSessionWidget::onOfferCreated);
    connect(m_rtcBridge, &LocalRtcBridge::connectionStateChanged, this, &StreamSessionWidget::onRtcConnStateChanged);
    connect(m_rtcBridge, &LocalRtcBridge::firstFrameRendered, this, &StreamSessionWidget::onFirstFrame);
    connect(m_rtcBridge, &LocalRtcBridge::videoDimensionsChanged, this, [this](int w, int h) {
        m_inputFilter->setVideoFrameSize(w, h);
    });
    connect(m_rtcBridge, &LocalRtcBridge::hostBinaryMessageReceived, this, &StreamSessionWidget::onHostBinaryMessage);
    connect(m_rtcBridge, &LocalRtcBridge::hostTextMessageReceived, this, &StreamSessionWidget::onHostTextMessage);
    connect(m_rtcBridge, &LocalRtcBridge::rtcStatsUpdated, m_statsHud, &StatsOverlayWidget::updateClientStats);
    connect(m_rtcBridge, &LocalRtcBridge::rtcStatsUpdated, this, [this](const ClientRtcStats &) {
        if (!m_statsHud->isHidden()) {
            layoutOverlays();
        }
    });
    connect(m_rtcBridge, &LocalRtcBridge::hevcFallbackRequested, this, [this]() {
        if (!m_active) return;
        m_codecOverride = QStringLiteral("H264");
        showToast(QStringLiteral("Switched to H.264 for hardware decode stability"), false, 4500);
        beginWebRtcOffer(m_currentDisplay, false);
    });

    // Wire Clipboard/File notifications
    connect(m_clipboardSync, &ClipboardFileSync::toastNotification, this, [this](const QString &msg, bool actionable) {
        if (m_active) {
            showToast(msg, actionable, actionable ? 9000 : 4000);
        }
    });

    // Wire Native Grabber state to HUD & Toolbar
    connect(m_nativeGrabber, &NativeInputGrabber::grabStateChanged, this, [this](bool kbActive, bool confined) {
        m_statsHud->updateInputStatus(kbActive || m_captureEnabled, confined, m_nativeGrabber->backendSummary());
        m_toolbar->setGrabState(m_captureEnabled);
    });
    connect(m_nativeGrabber, &NativeInputGrabber::interceptedShellKey, this,
            [this](quint32 scanCode, bool extended, quint32 vkCode, bool isPress) {
                const QByteArray domCode = EvdevKeyMap::winScanCodeToDomCode(scanCode, extended, vkCode);
                if (!domCode.isEmpty()) {
                    m_inputFilter->injectRawDomKey(domCode, isPress);
                }
            });

    // Wire Floating Toolbar controls
    connect(m_toolbar, &FloatingToolbar::toggleGrabClicked, this, [this]() {
        setCaptureEnabled(!m_captureEnabled);
    });
    connect(m_toolbar, &FloatingToolbar::displaySelected, this, [this](const QString &dispId) {
        for (const RemoteDisplayInfo &d : std::as_const(m_hostStatus.displays)) {
            if (d.id == dispId && d.id != m_currentDisplay.id) {
                m_currentDisplay = d;
                m_cursorEmbedded = d.cursorBaked;
                updateViewportCursor();
                m_store->setHostLastDisplay(m_currentHost.baseUrl, d.id);
                if (!m_sessionId.isEmpty()) {
                    m_api->switchDisplay(m_currentHost.baseUrl, m_sessionId, d.id,
                                         m_store->settings().fps, m_activeMaxBitrateMbps,
                                         [this, d](bool ok, const ApiError &) {
                                             if (ok) {
                                                 m_rtcBridge->sendControlText(QStringLiteral("request-keyframe"));
                                                 showToast(QStringLiteral("Switched to %1").arg(d.name));
                                             } else {
                                                 beginWebRtcOffer(d, false);
                                             }
                                         });
                } else {
                    beginWebRtcOffer(d, false);
                }
                break;
            }
        }
        m_webView->setFocus();
    });
    connect(m_toolbar, &FloatingToolbar::createVirtualDisplayRequested, this, [this]() {
        const QScreen *scr = window()->screen() ? window()->screen() : QGuiApplication::primaryScreen();
        const QSize sz = scr ? scr->size() * scr->devicePixelRatio() : QSize(1920, 1080);
        showToast(QStringLiteral("Creating %1×%2 virtual display…").arg(sz.width()).arg(sz.height()));
        m_api->createVirtualDisplay(m_currentHost.baseUrl, sz.width(), sz.height(), false,
                                    [this](bool ok, const RemoteDisplayInfo &disp, const ApiError &err) {
                                        if (!ok) {
                                            showToast(QStringLiteral("Virtual display failed: %1").arg(err.message));
                                            return;
                                        }
                                        connectAndFetchStatus(false);
                                        m_store->setHostLastDisplay(m_currentHost.baseUrl, disp.id);
                                    });
    });
    connect(m_toolbar, &FloatingToolbar::matchScreenResolutionRequested, this, [this]() {
        if (m_currentDisplay.id.isEmpty()) return;
        const double dpr = devicePixelRatioF() > 0.0 ? devicePixelRatioF() : 1.0;
        const int targetW = static_cast<int>(width() * dpr) & ~1;
        const int targetH = static_cast<int>(height() * dpr) & ~1;
        m_api->matchDisplayResolution(
            m_currentHost.baseUrl, m_currentDisplay.id, targetW, targetH, dpr >= 1.5, m_sessionId,
            [this, targetW, targetH](bool ok, const RemoteDisplayInfo &updated, const ApiError &err) {
                if (ok) {
                    m_currentDisplay = updated;
                    m_rtcBridge->sendControlText(QStringLiteral("request-keyframe"));
                    showToast(QStringLiteral("Matched host display to %1×%2").arg(targetW).arg(targetH));
                } else {
                    showToast(QStringLiteral("Resolution match unsupported: %1").arg(err.message));
                }
            });
    });
    connect(m_toolbar, &FloatingToolbar::bitrateChanged, this, [this](int mbps) {
        m_activeMaxBitrateMbps = mbps;
        if (!m_sessionId.isEmpty()) {
            m_api->updateStream(m_currentHost.baseUrl, m_sessionId, m_store->settings().fps, mbps);
            showToast(mbps > 0 ? QStringLiteral("Max bitrate set to %1 Mbps").arg(mbps)
                               : QStringLiteral("Bitrate set to Auto (Maxxing)"));
        }
        m_webView->setFocus();
    });
    connect(m_toolbar, &FloatingToolbar::scaleModeChanged, this, [this](const QString &mode) {
        m_inputFilter->setScaleMode(mode);
        m_rtcBridge->setScaleMode(mode);
        StreamSettings s = m_store->settings();
        s.scaleMode = mode;
        m_store->setSettings(s);
        m_webView->setFocus();
    });
    connect(m_toolbar, &FloatingToolbar::toggleMuteClicked, this, [this]() {
        m_audioMuted = !m_audioMuted;
        m_rtcBridge->setAudioMuted(m_audioMuted);
        m_toolbar->setMutedState(m_audioMuted);
        showToast(m_audioMuted ? QStringLiteral("Remote audio muted") : QStringLiteral("Remote audio unmuted"));
    });
    connect(m_toolbar, &FloatingToolbar::toggleStatsClicked, this, [this]() {
        const bool vis = m_statsHud->isHidden();
        m_statsHud->setVisible(vis);
        m_toolbar->setStatsVisibleState(vis);
        layoutOverlays();
    });
    connect(m_toolbar, &FloatingToolbar::openLogsClicked, this, &StreamSessionWidget::requestOpenLogViewer);
    connect(m_toolbar, &FloatingToolbar::showShortcutsClicked, this, &StreamSessionWidget::showShortcutsDialog);
    connect(m_toolbar, &FloatingToolbar::toggleFullscreenClicked, this, &StreamSessionWidget::requestToggleFullscreen);
    connect(m_toolbar, &FloatingToolbar::disconnectClicked, this, [this]() {
        stopSession(true);
    });

    m_hostStatsTimer->setInterval(2000);
    connect(m_hostStatsTimer, &QTimer::timeout, this, &StreamSessionWidget::pollHostEncoderStats);

    m_reconnectTimer->setSingleShot(true);
    connect(m_reconnectTimer, &QTimer::timeout, this, [this]() {
        if (m_active) {
            connectAndFetchStatus(false);
        }
    });
}

StreamSessionWidget::~StreamSessionWidget() {
    stopSession(false);
}

void StreamSessionWidget::enableChildMouseTracking() {
    const auto children = m_webView->findChildren<QWidget *>();
    for (QWidget *child : children) {
        child->setMouseTracking(true);
        child->setContextMenuPolicy(Qt::NoContextMenu);
    }
}

bool StreamSessionWidget::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_webView && event->type() == QEvent::ChildAdded) {
        QTimer::singleShot(0, this, &StreamSessionWidget::enableChildMouseTracking);
    }
    return QWidget::eventFilter(watched, event);
}

void StreamSessionWidget::startSession(const HostEntry &host) {
    stopSession(false);
    ++m_generation;
    m_active = true;
    m_currentHost = host;
    TR_LOG_INFO(QStringLiteral("SESSION"),
                QStringLiteral("Starting session -> host='%1' (%2)").arg(host.name, host.baseUrl));
    DiagnosticLogger::instance().setSessionContext(host.baseUrl, host.platform, QStringLiteral("connecting"));
    m_codecOverride.clear();
    m_reconnectAttempt = 0;
    m_cursorEmbedded = false;
    m_remoteHideCursor = false;
    m_remoteCursorShape = Qt::ArrowCursor;

    const StreamSettings &s = m_store->settings();
    m_activeMaxBitrateMbps = s.effectiveMaxBitrateMbps();
    m_audioMuted = !s.audioEnabled;
    m_captureEnabled = s.autoGrabKeyboard;
    m_cursorConfined = s.confineCursor;

    m_inputFilter->setScaleMode(s.scaleMode);
    m_inputFilter->setSwapCtrlSuper(s.swapCtrlSuper);
    m_inputFilter->setInputCaptured(m_captureEnabled);
    m_inputFilter->setStreamingActive(true);

    m_rtcBridge->setScaleMode(s.scaleMode);
    m_rtcBridge->setAudioMuted(m_audioMuted);

    m_toolbar->setScaleMode(s.scaleMode);
    m_toolbar->setBitratePreset(m_activeMaxBitrateMbps);
    m_toolbar->setMutedState(m_audioMuted);
    m_toolbar->setGrabState(m_captureEnabled);
    m_toolbar->setStatsVisibleState(s.showStatsHud);

    m_statsHud->resetStats();
    m_statsHud->setVisible(s.showStatsHud);
    m_statsHud->updateInputStatus(m_captureEnabled, m_cursorConfined, m_nativeGrabber->backendSummary());

    m_clipboardSync->setActiveSession(host.baseUrl, s.autoClipboardSync);

    reapplyNativeGrabIfNeeded();
    enableChildMouseTracking();
    m_webView->setFocus();

    connectAndFetchStatus(false);
}

void StreamSessionWidget::stopSession(bool notifyDisconnect) {
    ++m_generation;
    m_reconnectTimer->stop();
    m_hostStatsTimer->stop();
    m_toastTimer->stop();
    m_toastWidget->hide();
    m_toolbar->hide();
    m_connectingOverlay->hide();

    m_inputFilter->releaseAllRemoteInputs();
    m_inputFilter->setStreamingActive(false);
    m_nativeGrabber->releaseAll();
    m_clipboardSync->clearSession();
    m_rtcBridge->closePeerConnection();

    if (!m_sessionId.isEmpty() && !m_currentHost.baseUrl.isEmpty()) {
        m_api->deleteSession(m_currentHost.baseUrl, m_sessionId);
    }
    m_sessionId.clear();
    m_webView->unsetCursor();

    const bool wasActive = m_active;
    m_active = false;
    if (wasActive && notifyDisconnect) {
        emit sessionEnded();
    }
}

void StreamSessionWidget::reapplyNativeGrabIfNeeded() {
    if (!m_active || !window()->windowHandle()) {
        return;
    }
    m_nativeGrabber->setKeyboardGrab(window()->windowHandle(), m_captureEnabled);
    m_nativeGrabber->setCursorConfinement(window()->windowHandle(), m_captureEnabled && m_cursorConfined);
}

void StreamSessionWidget::setCaptureEnabled(bool enabled) {
    m_captureEnabled = enabled;
    m_inputFilter->setInputCaptured(enabled);
    reapplyNativeGrabIfNeeded();
    m_toolbar->setGrabState(enabled);
    updateViewportCursor();
    showToast(enabled ? QStringLiteral("Shortcut Grab ON — OS shortcuts sent to remote (Ctrl+Alt+Shift+Z to release)")
                      : QStringLiteral("Shortcut Grab OFF — OS shortcuts active locally (Ctrl+Alt+Shift+Z to grab)"),
              false, 3200);
}

void StreamSessionWidget::connectAndFetchStatus(bool forceSwitchDirection) {
    if (!m_active) return;
    const uint64_t gen = m_generation;
    m_forceSwitchDirection = forceSwitchDirection;

    showStatusOverlay(QStringLiteral("Connecting to %1…").arg(m_currentHost.name),
                      m_currentHost.baseUrl, false);

    m_api->fetchStatus(m_currentHost.baseUrl, 6000,
                       [this, gen](bool ok, const HostStatusInfo &status, const ApiError &err) {
                           if (!m_active || gen != m_generation) return;

                           if (!ok) {
                               if (err.authRequired) {
                                   if (!m_currentHost.savedToken.isEmpty()) {
                                       const QString savedTok = m_currentHost.savedToken;
                                       m_currentHost.savedToken.clear(); // Try once automatically
                                       m_api->authenticate(m_currentHost.baseUrl, savedTok,
                                                           [this, gen, savedTok](bool authOk, const ApiError &) {
                                                               if (!m_active || gen != m_generation) return;
                                                               if (authOk) {
                                                                   m_store->setHostSavedToken(m_currentHost.baseUrl, savedTok);
                                                                   connectAndFetchStatus(m_forceSwitchDirection);
                                                               } else {
                                                                   promptForAuthToken(true);
                                                               }
                                                           });
                                       return;
                                   }
                                   promptForAuthToken(false);
                                   return;
                               }

                               showStatusOverlay(QStringLiteral("Could not connect to %1").arg(m_currentHost.name),
                                                 err.message, true);
                               return;
                           }

                           m_hostStatus = status;
                           m_store->updateHostRuntimeStatus(m_currentHost.baseUrl, status.name, status.platform,
                                                            true, true, status.connections);

                           if (status.sameDevice) {
                               showStatusOverlay(QStringLiteral("Cannot control your own local display"),
                                                 QStringLiteral("Select a different remote machine in the Host Hub."), true);
                               return;
                           }

                           if (status.sessionLocked) {
                               if (status.canUnlock) {
                                   promptForUnlockPassword(false);
                               } else {
                                   showStatusOverlay(QStringLiteral("Remote desktop is locked"),
                                                     QStringLiteral("Unlock the session on the host machine, then click Reconnect."),
                                                     true);
                               }
                               return;
                           }

                           if (status.displays.isEmpty()) {
                               if (status.virtualDisplays) {
                                   const QScreen *scr = window()->screen() ? window()->screen() : QGuiApplication::primaryScreen();
                                   const QSize sz = scr ? scr->size() * scr->devicePixelRatio() : QSize(1920, 1080);
                                   showStatusOverlay(QStringLiteral("Headless host — creating virtual display…"),
                                                     QStringLiteral("%1 × %2").arg(sz.width()).arg(sz.height()), false);
                                   m_api->createVirtualDisplay(m_currentHost.baseUrl, sz.width(), sz.height(), false,
                                                               [this, gen](bool vOk, const RemoteDisplayInfo &, const ApiError &vErr) {
                                                                   if (!m_active || gen != m_generation) return;
                                                                   if (vOk) connectAndFetchStatus(m_forceSwitchDirection);
                                                                   else showStatusOverlay(QStringLiteral("No display available"), vErr.message, true);
                                                               });
                                   return;
                               }
                               showStatusOverlay(QStringLiteral("No display connected on remote host"), QString(), true);
                               return;
                           }

                           // Select remembered display, primary display, or first display
                           RemoteDisplayInfo chosen = status.displays.first();
                           bool matched = false;
                           if (!m_currentHost.lastDisplayId.isEmpty()) {
                               for (const RemoteDisplayInfo &d : status.displays) {
                                   if (d.id == m_currentHost.lastDisplayId) {
                                       chosen = d;
                                       matched = true;
                                       break;
                                   }
                               }
                           }
                           if (!matched) {
                               for (const RemoteDisplayInfo &d : status.displays) {
                                   if (d.primary) {
                                       chosen = d;
                                       break;
                                   }
                               }
                           }

                           const bool hasAnyVirtual = std::any_of(status.displays.begin(), status.displays.end(),
                                                                  [](const RemoteDisplayInfo &d) { return d.isVirtual; });
                           m_toolbar->setDisplays(status.displays, chosen.id, status.virtualDisplays && !hasAnyVirtual);

                           emit windowTitleUpdated(QStringLiteral("%1 · %2 — TailRemote Qt")
                                                       .arg(status.name.isEmpty() ? m_currentHost.name : status.name, chosen.name));

                           beginWebRtcOffer(chosen, m_forceSwitchDirection);
                       });
}

void StreamSessionWidget::beginWebRtcOffer(const RemoteDisplayInfo &display, bool forceSwitchDirection) {
    if (!m_active) return;
    m_currentDisplay = display;
    m_forceSwitchDirection = forceSwitchDirection;
    m_cursorEmbedded = display.cursorBaked;
    updateViewportCursor();

    if (!m_sessionId.isEmpty()) {
        m_api->deleteSession(m_currentHost.baseUrl, m_sessionId);
        m_sessionId.clear();
    }

    const StreamSettings &s = m_store->settings();
    const QString effectiveCodec = m_codecOverride.isEmpty() ? s.codec : m_codecOverride;
    const int hostRefreshCap = display.refreshRate >= 110 ? 144 : (display.refreshRate >= 82 ? 90 : 60);
    const int targetFps = std::min(s.fps, std::max(s.fps, hostRefreshCap));

    m_inputFilter->setVideoFrameSize(display.pixelWidth, display.pixelHeight);
    showStatusOverlay(QStringLiteral("Negotiating P2P WebRTC stream…"),
                      QStringLiteral("%1 (%2×%3)").arg(display.name).arg(display.pixelWidth).arg(display.pixelHeight),
                      false);

    m_rtcBridge->requestOffer(effectiveCodec, s.hdrEnabled && display.hdr, s.audioEnabled,
                              display.pixelWidth, display.pixelHeight, targetFps, m_hostStatus.codecs);
}

void StreamSessionWidget::onOfferCreated(const QString &sdp, const QString &preferredCodec, int hevcLevel) {
    if (!m_active) return;
    const uint64_t gen = m_generation;
    const StreamSettings &s = m_store->settings();
    const QString effectiveCodec = m_codecOverride.isEmpty() ? s.codec : m_codecOverride;

    OfferParams offer;
    offer.sdp = sdp;
    offer.displayId = m_currentDisplay.id;
    offer.clientId = m_store->clientId();
    offer.fps = s.fps;
    offer.maxBitrateMbps = m_activeMaxBitrateMbps;
    offer.codec = effectiveCodec;
    offer.preferredCodec = preferredCodec;
    offer.hevcLevel = hevcLevel;
    offer.audio = s.audioEnabled;
    offer.hdr = s.hdrEnabled && m_currentDisplay.hdr;
    offer.showCursor = false;
    offer.switchDirection = m_forceSwitchDirection;

    if (s.bitrateMode == QLatin1String("saver")) {
        offer.maxWidth = 1920;
        offer.maxHeight = 1080;
    }

    m_api->sendOffer(m_currentHost.baseUrl, offer,
                     [this, gen](bool ok, const OfferResponse &resp, const ApiError &err) {
                         if (!m_active || gen != m_generation) return;

                         if (!ok) {
                             if (err.authRequired) {
                                 promptForAuthToken(false);
                                 return;
                             }
                             if (err.code == QLatin1String("session-locked")) {
                                 promptForUnlockPassword(false);
                                 return;
                             }
                             if (err.code == QLatin1String("reverse-control")) {
                                 m_nativeGrabber->releaseAll();
                                 const auto ans = QMessageBox::question(
                                     this,
                                     QStringLiteral("Reverse Control Active"),
                                     QStringLiteral("%1 is currently controlling this machine. Disconnect that session and switch control direction?")
                                         .arg(m_currentHost.name),
                                     QMessageBox::Yes | QMessageBox::No);
                                 reapplyNativeGrabIfNeeded();
                                 if (ans == QMessageBox::Yes) {
                                     beginWebRtcOffer(m_currentDisplay, true);
                                 } else {
                                     stopSession(true);
                                 }
                                 return;
                             }
                             showStatusOverlay(QStringLiteral("Signaling failed"), err.message, true);
                             return;
                         }

                         m_sessionId = resp.sessionId;
                         m_rtcBridge->setRemoteAnswer(resp.answerSdp);
                         m_hostStatsTimer->start();
                     });
}

void StreamSessionWidget::onRtcConnStateChanged(const QString &connState, const QString &iceState) {
    if (!m_active) return;
    DiagnosticLogger::instance().setSessionContext(
        m_currentHost.baseUrl, m_hostStatus.platform, QStringLiteral("conn=%1,ice=%2").arg(connState, iceState));
    if (connState == QLatin1String("connected")) {
        m_reconnectAttempt = 0;
        m_reconnectTimer->stop();
    } else if (connState == QLatin1String("failed") ||
               (connState == QLatin1String("disconnected") && iceState == QLatin1String("failed"))) {
        if (m_reconnectAttempt < 5) {
            const int delayMs = 300 * (1 << m_reconnectAttempt);
            ++m_reconnectAttempt;
            showStatusOverlay(QStringLiteral("Connection interrupted — reconnecting…"),
                              QStringLiteral("Attempt %1 / 5").arg(m_reconnectAttempt), true);
            m_reconnectTimer->start(delayMs);
        } else {
            showStatusOverlay(QStringLiteral("Connection lost"),
                              QStringLiteral("WebRTC peer connection failed (%1)").arg(iceState), true);
        }
    }
}

void StreamSessionWidget::onFirstFrame(int width, int height) {
    if (!m_active) return;
    m_inputFilter->setVideoFrameSize(width, height);
    hideStatusOverlay();
    m_toolbar->revealTemporarily(2600);
    layoutOverlays();
    enableChildMouseTracking();
    m_webView->setFocus();
    reapplyNativeGrabIfNeeded();
}

void StreamSessionWidget::onHostBinaryMessage(const QByteArray &data) {
    if (!m_active) return;
    const auto msg = TailRemoteProtocol::decodeHostBinaryMessage(data);
    switch (msg.type) {
        case TailRemoteProtocol::HostMessage::Type::CursorEmbedded:
            m_cursorEmbedded = msg.flag;
            updateViewportCursor();
            break;
        case TailRemoteProtocol::HostMessage::Type::CursorShape:
            m_remoteCursorShape = TailRemoteProtocol::cursorNameToQtShape(msg.text, &m_remoteHideCursor);
            updateViewportCursor();
            break;
        case TailRemoteProtocol::HostMessage::Type::ClipboardText:
            m_clipboardSync->handleRemoteClipboardText(msg.text, msg.flag);
            break;
        case TailRemoteProtocol::HostMessage::Type::ClipboardFiles:
            m_clipboardSync->handleRemoteClipboardFiles(msg.files);
            break;
        case TailRemoteProtocol::HostMessage::Type::SasResult:
            if (!msg.flag) {
                showToast(QStringLiteral("Enable Remote Unlock in Windows TailRemote host to send Ctrl+Alt+Del"));
            }
            break;
        default:
            break;
    }
}

void StreamSessionWidget::onHostTextMessage(const QString &text) {
    if (!m_active) return;
    if (text == QLatin1String("display-configuration-changed")) {
        const uint64_t gen = m_generation;
        m_api->fetchStatus(m_currentHost.baseUrl, 4000,
                           [this, gen](bool ok, const HostStatusInfo &st, const ApiError &) {
                               if (!ok || !m_active || gen != m_generation) return;
                               m_hostStatus = st;
                               const bool hasVirtual = std::any_of(st.displays.begin(), st.displays.end(),
                                                                   [](const RemoteDisplayInfo &d) { return d.isVirtual; });
                               m_toolbar->setDisplays(st.displays, m_currentDisplay.id, st.virtualDisplays && !hasVirtual);
                           });
    } else if (text == QLatin1String("session-locked")) {
        promptForUnlockPassword(false);
    } else if (text == QLatin1String("direction-switched") || text == QLatin1String("session-replaced")) {
        showStatusOverlay(QStringLiteral("Session ended by remote host"), text, true);
    }
}

void StreamSessionWidget::pollHostEncoderStats() {
    if (!m_active || m_sessionId.isEmpty()) {
        return;
    }
    const QString sid = m_sessionId;
    m_api->fetchSessionStats(m_currentHost.baseUrl, sid,
                             [this, sid](bool ok, const HostEncoderStats &stats, const ApiError &) {
                                 if (ok && m_active && sid == m_sessionId) {
                                     m_statsHud->updateHostStats(stats);
                                 }
                             });
}

void StreamSessionWidget::updateViewportCursor() {
    if (!m_captureEnabled) {
        m_webView->unsetCursor();
        return;
    }
    if (m_cursorEmbedded || m_remoteHideCursor) {
        m_webView->setCursor(Qt::BlankCursor);
    } else {
        m_webView->setCursor(m_remoteCursorShape);
    }
}

void StreamSessionWidget::promptForAuthToken(bool hadError) {
    m_inputFilter->releaseAllRemoteInputs();
    m_nativeGrabber->releaseAll();

    bool ok = false;
    const QString label = hadError
                              ? QStringLiteral("Incorrect code. Enter 6-digit access code or Direct Token for %1:").arg(m_currentHost.name)
                              : QStringLiteral("Enter 6-digit access code or Direct Token for %1:").arg(m_currentHost.name);
    const QString token = QInputDialog::getText(this, QStringLiteral("TailRemote Authentication"),
                                                label, QLineEdit::Normal, QString(), &ok).trimmed();
    reapplyNativeGrabIfNeeded();
    if (!ok || token.isEmpty()) {
        stopSession(true);
        return;
    }

    const uint64_t gen = m_generation;
    m_api->authenticate(m_currentHost.baseUrl, token, [this, gen, token](bool authOk, const ApiError &) {
        if (!m_active || gen != m_generation) return;
        if (authOk) {
            m_store->setHostSavedToken(m_currentHost.baseUrl, token);
            connectAndFetchStatus(m_forceSwitchDirection);
        } else {
            promptForAuthToken(true);
        }
    });
}

void StreamSessionWidget::promptForUnlockPassword(bool hadError) {
    m_inputFilter->releaseAllRemoteInputs();
    m_nativeGrabber->releaseAll();

    bool ok = false;
    const QString prompt = hadError
                               ? QStringLiteral("Unlock failed. Enter host OS password for %1:").arg(m_currentHost.name)
                               : QStringLiteral("Remote host %1 is locked. Enter password to unlock:").arg(m_currentHost.name);
    const QString pwd = QInputDialog::getText(this, QStringLiteral("Unlock Remote Desktop"),
                                              prompt, QLineEdit::Password, QString(), &ok);
    reapplyNativeGrabIfNeeded();
    if (!ok || pwd.isEmpty()) {
        showStatusOverlay(QStringLiteral("Remote desktop is locked"), QStringLiteral("Click Reconnect to unlock."), true);
        return;
    }

    const uint64_t gen = m_generation;
    m_api->unlockSession(m_currentHost.baseUrl, pwd, [this, gen](bool unlockOk, const ApiError &) {
        if (!m_active || gen != m_generation) return;
        if (unlockOk) {
            connectAndFetchStatus(m_forceSwitchDirection);
        } else {
            promptForUnlockPassword(true);
        }
    });
}

void StreamSessionWidget::onMoonlightAction(StreamInputFilter::MoonlightAction action) {
    switch (action) {
        case StreamInputFilter::MoonlightAction::ToggleGrab:
            setCaptureEnabled(!m_captureEnabled);
            break;
        case StreamInputFilter::MoonlightAction::Disconnect:
            stopSession(true);
            break;
        case StreamInputFilter::MoonlightAction::ToggleFullscreen:
            emit requestToggleFullscreen();
            break;
        case StreamInputFilter::MoonlightAction::ToggleStatsHud: {
            const bool vis = m_statsHud->isHidden();
            m_statsHud->setVisible(vis);
            m_toolbar->setStatsVisibleState(vis);
            layoutOverlays();
            break;
        }
        case StreamInputFilter::MoonlightAction::ToggleMute:
            m_audioMuted = !m_audioMuted;
            m_rtcBridge->setAudioMuted(m_audioMuted);
            m_toolbar->setMutedState(m_audioMuted);
            showToast(m_audioMuted ? QStringLiteral("Audio Muted") : QStringLiteral("Audio Unmuted"));
            break;
        case StreamInputFilter::MoonlightAction::NextDisplay: {
            if (m_hostStatus.displays.size() < 2) {
                showToast(QStringLiteral("Only 1 remote display active"));
                break;
            }
            int idx = 0;
            for (int i = 0; i < m_hostStatus.displays.size(); ++i) {
                if (m_hostStatus.displays[i].id == m_currentDisplay.id) {
                    idx = (i + 1) % m_hostStatus.displays.size();
                    break;
                }
            }
            const RemoteDisplayInfo &nextDisp = m_hostStatus.displays[idx];
            m_toolbar->setDisplays(m_hostStatus.displays, nextDisp.id, false);
            emit m_toolbar->displaySelected(nextDisp.id);
            break;
        }
        case StreamInputFilter::MoonlightAction::TypeClipboardText: {
            if (QClipboard *cb = QGuiApplication::clipboard()) {
                const QString txt = cb->text();
                if (!txt.isEmpty()) {
                    // Chunk up to 1024 chars per opcode 7 packet just like app.js
                    for (int pos = 0; pos < txt.size(); pos += 1024) {
                        const QByteArray pkt = TailRemoteProtocol::encodeText(txt.mid(pos, 1024));
                        if (!pkt.isEmpty()) {
                            m_rtcBridge->sendReliableInputPacket(pkt);
                        }
                    }
                    showToast(QStringLiteral("Typed %1 character(s) from local clipboard").arg(txt.size()));
                }
            }
            break;
        }
        case StreamInputFilter::MoonlightAction::DownloadRemoteFile:
            m_clipboardSync->downloadPendingRemoteFiles();
            break;
        case StreamInputFilter::MoonlightAction::ToggleSwapCtrlSuper: {
            const bool nextSwap = !m_inputFilter->swapCtrlSuper();
            m_inputFilter->setSwapCtrlSuper(nextSwap);
            showToast(nextSwap ? QStringLiteral("Swap Ctrl ↔ Super: ON")
                               : QStringLiteral("Swap Ctrl ↔ Super: OFF"));
            break;
        }
        case StreamInputFilter::MoonlightAction::ToggleConfineCursor:
            m_cursorConfined = !m_cursorConfined;
            reapplyNativeGrabIfNeeded();
            showToast(m_cursorConfined ? QStringLiteral("Cursor Confined to Window: ON")
                                       : QStringLiteral("Cursor Confined to Window: OFF"));
            break;
        case StreamInputFilter::MoonlightAction::RequestKeyframe:
            m_rtcBridge->sendControlText(QStringLiteral("request-keyframe"));
            showToast(QStringLiteral("Requested IDR video keyframe"));
            break;
        case StreamInputFilter::MoonlightAction::ToggleControlBar:
            m_toolbar->toggleVisibility();
            layoutOverlays();
            break;
        case StreamInputFilter::MoonlightAction::SendCtrlAltDel:
            m_rtcBridge->sendControlText(QStringLiteral("sas"));
            showToast(QStringLiteral("Sent Ctrl+Alt+Del (SAS) to host"));
            break;
        case StreamInputFilter::MoonlightAction::ShowShortcutsHelp:
            showShortcutsDialog();
            break;
        case StreamInputFilter::MoonlightAction::OpenLogs:
            emit requestOpenLogViewer();
            break;
    }
}

void StreamSessionWidget::showShortcutsDialog() {
    m_inputFilter->releaseAllRemoteInputs();
    m_nativeGrabber->releaseAll();
    QMessageBox::information(
        this,
        QStringLiteral("Moonlight-Style Session Hotkeys"),
        QStringLiteral(
            "All standard shortcuts (Alt+Tab, Super, Ctrl+W, Ctrl+T, Alt+F4, F1–F12, Esc) "
            "are forwarded directly to the remote host while Grab is ON.\n\n"
            "Local Client Chords (Ctrl + Alt + Shift + Key):\n"
            "• Ctrl+Alt+Shift+Z : Toggle OS Shortcut Grab ON / OFF\n"
            "• Ctrl+Alt+Shift+Q : Disconnect & Return to Host Hub\n"
            "• Ctrl+Alt+Shift+X : Toggle Fullscreen / Windowed\n"
            "• Ctrl+Alt+Shift+S : Toggle Performance Telemetry HUD\n"
            "• Ctrl+Alt+Shift+D : Cycle Remote Displays\n"
            "• Ctrl+Alt+Shift+M : Mute / Unmute Remote Audio\n"
            "• Ctrl+Alt+Shift+V : Type Local Clipboard as Keystrokes\n"
            "• Ctrl+Alt+Shift+F : Download Copied Remote File(s)\n"
            "• Ctrl+Alt+Shift+C : Toggle Swap Ctrl ↔ Super/Cmd\n"
            "• Ctrl+Alt+Shift+L : Confine Mouse Cursor to Window\n"
            "• Ctrl+Alt+Shift+R : Request Instant IDR Keyframe\n"
            "• Ctrl+Alt+Shift+B : Show / Hide Floating Top Toolbar\n"
            "• Ctrl+Alt+Shift+Del : Send Ctrl+Alt+Del (SAS)"));
    reapplyNativeGrabIfNeeded();
    m_webView->setFocus();
}

void StreamSessionWidget::syncFullscreenUi(bool isFullscreen) {
    m_toolbar->setFullscreenState(isFullscreen);
}

void StreamSessionWidget::showStatusOverlay(const QString &title, const QString &subtitle, bool showRetry) {
    m_connectingTitle->setText(title);
    m_connectingSub->setText(subtitle);
    m_connectingSub->setVisible(!subtitle.isEmpty());
    m_retryBtn->setVisible(showRetry);
    m_copyLogBtn->setVisible(showRetry);
    m_viewLogBtn->setVisible(showRetry);
    m_connectingOverlay->adjustSize();
    m_connectingOverlay->show();
    m_connectingOverlay->raise();
    layoutOverlays();
}

void StreamSessionWidget::hideStatusOverlay() {
    m_connectingOverlay->hide();
}

void StreamSessionWidget::showToast(const QString &message, bool showDownloadBtn, int timeoutMs) {
    m_toastLabel->setText(message);
    m_toastActionBtn->setVisible(showDownloadBtn);
    m_toastWidget->adjustSize();
    m_toastWidget->show();
    m_toastWidget->raise();
    layoutOverlays();
    m_toastTimer->start(timeoutMs);
}

void StreamSessionWidget::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    m_webView->setGeometry(rect());
    layoutOverlays();
}

void StreamSessionWidget::layoutOverlays() {
    m_statsHud->adjustSize();
    m_statsHud->move(14, 14);

    m_toolbar->adjustSize();
    m_toolbar->move(std::max(8, (width() - m_toolbar->width()) / 2), 10);

    if (!m_connectingOverlay->isHidden()) {
        m_connectingOverlay->setFixedWidth(std::min(560, std::max(340, width() - 40)));
        m_connectingOverlay->adjustSize();
        m_connectingOverlay->move((width() - m_connectingOverlay->width()) / 2,
                                  (height() - m_connectingOverlay->height()) / 2);
    }

    if (!m_toastWidget->isHidden()) {
        m_toastWidget->adjustSize();
        m_toastWidget->move(std::max(12, width() - m_toastWidget->width() - 18),
                            std::max(12, height() - m_toastWidget->height() - 18));
    }
}

void StreamSessionWidget::dragEnterEvent(QDragEnterEvent *event) {
    if (m_active && event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    }
}

void StreamSessionWidget::dropEvent(QDropEvent *event) {
    if (!m_active || !event->mimeData()->hasUrls()) {
        return;
    }
    QStringList localFiles;
    for (const QUrl &u : event->mimeData()->urls()) {
        if (u.isLocalFile()) {
            localFiles.append(u.toLocalFile());
        }
    }
    if (localFiles.isEmpty()) {
        return;
    }

    m_nativeGrabber->releaseAll();
    QStringList destinations{
        QStringLiteral("Downloads folder"),
        QStringLiteral("Remote Desktop"),
        QStringLiteral("Remote Clipboard"),
    };
    bool ok = false;
    const QString choice = QInputDialog::getItem(
        this,
        QStringLiteral("Upload %1 File(s) to Remote Host").arg(localFiles.size()),
        QStringLiteral("Choose destination on %1:").arg(m_currentHost.name),
        destinations, 0, false, &ok);
    reapplyNativeGrabIfNeeded();
    m_webView->setFocus();

    if (!ok) {
        return;
    }
    QString destKey = QStringLiteral("downloads");
    if (choice.contains(QLatin1String("Desktop"))) destKey = QStringLiteral("desktop");
    else if (choice.contains(QLatin1String("Clipboard"))) destKey = QStringLiteral("clipboard");

    showToast(QStringLiteral("Uploading %1 file(s) to %2…").arg(localFiles.size()).arg(destKey));
    m_clipboardSync->uploadDroppedFiles(localFiles, destKey);
    event->acceptProposedAction();
}
