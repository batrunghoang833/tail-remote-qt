#pragma once

#include "input/StreamInputFilter.h"
#include "net/HostStore.h"
#include "net/TailRemoteApi.h"
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QWebEngineView>
#include <QWidget>

class ClipboardFileSync;
class FloatingToolbar;
class LocalRtcBridge;
class NativeInputGrabber;
class StatsOverlayWidget;

class StreamSessionWidget : public QWidget {
    Q_OBJECT

public:
    explicit StreamSessionWidget(HostStore *store,
                                 TailRemoteApi *api,
                                 ClipboardFileSync *clipboardSync,
                                 NativeInputGrabber *nativeGrabber,
                                 StreamInputFilter *inputFilter,
                                 QWidget *parent = nullptr);
    ~StreamSessionWidget() override;

    void startSession(const HostEntry &host);
    void stopSession(bool notifyDisconnect = true);
    bool isSessionActive() const { return m_active; }
    void syncFullscreenUi(bool isFullscreen);
    void reapplyNativeGrabIfNeeded();

signals:
    void sessionEnded();
    void requestToggleFullscreen();
    void requestOpenLogViewer();
    void windowTitleUpdated(const QString &title);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void onMoonlightAction(StreamInputFilter::MoonlightAction action);
    void onOfferCreated(const QString &sdp, const QString &preferredCodec, int hevcLevel);
    void onRtcConnStateChanged(const QString &connState, const QString &iceState);
    void onFirstFrame(int width, int height);
    void onHostBinaryMessage(const QByteArray &data);
    void onHostTextMessage(const QString &text);
    void pollHostEncoderStats();

private:
    void connectAndFetchStatus(bool forceSwitchDirection = false);
    void beginWebRtcOffer(const RemoteDisplayInfo &display, bool forceSwitchDirection = false);
    void promptForAuthToken(bool hadError);
    void promptForUnlockPassword(bool hadError);
    void setCaptureEnabled(bool enabled);
    void updateViewportCursor();
    void layoutOverlays();
    void showStatusOverlay(const QString &title, const QString &subtitle = QString(), bool showRetry = false);
    void hideStatusOverlay();
    void showToast(const QString &message, bool showDownloadBtn = false, int timeoutMs = 4200);
    void showShortcutsDialog();
    void enableChildMouseTracking();

    HostStore *m_store = nullptr;
    TailRemoteApi *m_api = nullptr;
    ClipboardFileSync *m_clipboardSync = nullptr;
    NativeInputGrabber *m_nativeGrabber = nullptr;
    StreamInputFilter *m_inputFilter = nullptr;
    LocalRtcBridge *m_rtcBridge = nullptr;

    QWebEngineView *m_webView = nullptr;
    StatsOverlayWidget *m_statsHud = nullptr;
    FloatingToolbar *m_toolbar = nullptr;

    QWidget *m_connectingOverlay = nullptr;
    QLabel *m_connectingTitle = nullptr;
    QLabel *m_connectingSub = nullptr;
    QPushButton *m_retryBtn = nullptr;
    QPushButton *m_copyLogBtn = nullptr;
    QPushButton *m_viewLogBtn = nullptr;
    QPushButton *m_backHubBtn = nullptr;

    QWidget *m_toastWidget = nullptr;
    QLabel *m_toastLabel = nullptr;
    QPushButton *m_toastActionBtn = nullptr;
    QTimer *m_toastTimer = nullptr;

    QTimer *m_hostStatsTimer = nullptr;
    QTimer *m_reconnectTimer = nullptr;

    HostEntry m_currentHost;
    HostStatusInfo m_hostStatus;
    RemoteDisplayInfo m_currentDisplay;
    QString m_sessionId;
    QString m_codecOverride;

    bool m_active = false;
    bool m_captureEnabled = true;
    bool m_cursorConfined = false;
    bool m_audioMuted = false;
    bool m_forceSwitchDirection = false;
    bool m_cursorEmbedded = false;
    bool m_remoteHideCursor = false;
    Qt::CursorShape m_remoteCursorShape = Qt::ArrowCursor;
    int m_activeMaxBitrateMbps = 0;
    int m_reconnectAttempt = 0;
    uint64_t m_generation = 0;
};
