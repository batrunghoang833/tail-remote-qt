#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QRectF>
#include <QSet>
#include <QWidget>
#include <cstdint>

class StreamInputFilter : public QObject {
    Q_OBJECT

public:
    enum class MoonlightAction {
        ToggleGrab,         // Ctrl+Alt+Shift+Z
        Disconnect,         // Ctrl+Alt+Shift+Q
        ToggleFullscreen,   // Ctrl+Alt+Shift+X
        ToggleStatsHud,     // Ctrl+Alt+Shift+S
        ToggleMute,         // Ctrl+Alt+Shift+M
        NextDisplay,        // Ctrl+Alt+Shift+D
        TypeClipboardText,  // Ctrl+Alt+Shift+V
        DownloadRemoteFile, // Ctrl+Alt+Shift+F
        ToggleSwapCtrlSuper,// Ctrl+Alt+Shift+C
        ToggleConfineCursor,// Ctrl+Alt+Shift+L
        RequestKeyframe,    // Ctrl+Alt+Shift+R
        ToggleControlBar,   // Ctrl+Alt+Shift+B
        SendCtrlAltDel,     // Ctrl+Alt+Shift+Delete / End
        ShowShortcutsHelp,  // Ctrl+Alt+Shift+H / F1
        OpenLogs,           // Ctrl+Alt+Shift+E
    };

    explicit StreamInputFilter(QObject *parent = nullptr);

    void setTargetViewport(QWidget *viewport, QWidget *overlayExclude1 = nullptr, QWidget *overlayExclude2 = nullptr);
    void setStreamingActive(bool active);
    void setInputCaptured(bool captured);
    bool isInputCaptured() const { return m_inputCaptured; }

    void setSwapCtrlSuper(bool swap);
    bool swapCtrlSuper() const { return m_swapCtrlSuper; }

    void setScaleMode(const QString &scaleMode);
    void setVideoFrameSize(int width, int height);

    // Immediately releases all pressed remote keys and mouse buttons (prevents stuck modifiers!)
    void releaseAllRemoteInputs();

    // Injects an OS-intercepted key (from Windows WH_KEYBOARD_LL hook) directly into the remote stream
    void injectRawDomKey(const QByteArray &physicalDomCode, bool isPress);

    // Compute exact rendered video rect inside viewport for accurate mouse coordinate mapping
    QRectF computeVideoContentRect() const;

signals:
    void sendReliablePacket(const QByteArray &packet);
    void sendUnreliableMousePacket(const QByteArray &packet);
    void moonlightActionTriggered(StreamInputFilter::MoonlightAction action);
    void topEdgeRevealed();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    bool belongsToViewport(QObject *obj) const;
    bool belongsToExcludedOverlay(QObject *obj) const;
    bool handleKeyEvent(QKeyEvent *keyEvent, bool isPress);
    bool handleMouseButton(QMouseEvent *mouseEvent, bool isPress);
    bool handleMouseMove(QMouseEvent *mouseEvent);
    bool handleWheel(QWheelEvent *wheelEvent);
    bool mapViewportPointToNormalized(const QPointF &posInViewport, bool clampOutside, double &outX, double &outY) const;

    uint8_t currentRemoteModifiers() const;
    uint32_t nextSeq();

    QPointer<QWidget> m_viewport;
    QPointer<QWidget> m_exclude1;
    QPointer<QWidget> m_exclude2;

    bool m_streamingActive = false;
    bool m_inputCaptured = true;
    bool m_swapCtrlSuper = false;
    bool m_capsLockActive = false;

    QString m_scaleMode = QStringLiteral("fit");
    int m_videoWidth = 1920;
    int m_videoHeight = 1080;

    // Physical code -> mapped remote DOM code currently sent down
    QHash<QByteArray, QByteArray> m_activeKeyMap;
    QSet<QByteArray> m_physicalModsHeld;
    QByteArray m_swallowedChordKey;

    uint8_t m_pressedButtonsMask = 0;
    double m_lastNormX = 0.5;
    double m_lastNormY = 0.5;
    uint32_t m_seq = 0;

    QElapsedTimer m_hoverThrottleTimer;
};
