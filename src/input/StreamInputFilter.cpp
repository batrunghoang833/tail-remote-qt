#include "input/StreamInputFilter.h"
#include "diag/DiagnosticLogger.h"
#include "input/EvdevKeyMap.h"
#include "input/TailRemoteProtocol.h"

#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

StreamInputFilter::StreamInputFilter(QObject *parent)
    : QObject(parent) {
    m_hoverThrottleTimer.start();
}

void StreamInputFilter::setTargetViewport(QWidget *viewport, QWidget *overlayExclude1, QWidget *overlayExclude2) {
    m_viewport = viewport;
    m_exclude1 = overlayExclude1;
    m_exclude2 = overlayExclude2;
}

void StreamInputFilter::setStreamingActive(bool active) {
    if (m_streamingActive == active) {
        return;
    }
    if (!active) {
        releaseAllRemoteInputs();
    }
    m_streamingActive = active;
}

void StreamInputFilter::setInputCaptured(bool captured) {
    if (m_inputCaptured == captured) {
        return;
    }
    if (!captured) {
        releaseAllRemoteInputs();
    }
    m_inputCaptured = captured;
}

void StreamInputFilter::setSwapCtrlSuper(bool swap) {
    if (m_swapCtrlSuper == swap) {
        return;
    }
    releaseAllRemoteInputs();
    m_swapCtrlSuper = swap;
}

void StreamInputFilter::setScaleMode(const QString &scaleMode) {
    m_scaleMode = scaleMode;
}

void StreamInputFilter::setVideoFrameSize(int width, int height) {
    if (width > 0 && height > 0) {
        m_videoWidth = width;
        m_videoHeight = height;
    }
}

uint32_t StreamInputFilter::nextSeq() {
    ++m_seq;
    if (m_seq == 0) {
        m_seq = 1;
    }
    return m_seq;
}

uint8_t StreamInputFilter::currentRemoteModifiers() const {
    uint8_t mods = m_capsLockActive ? TailRemoteProtocol::ModCapsLock : TailRemoteProtocol::ModNone;
    for (auto it = m_activeKeyMap.constBegin(); it != m_activeKeyMap.constEnd(); ++it) {
        mods |= EvdevKeyMap::modifierBitForDomCode(it.value());
    }
    return mods;
}

void StreamInputFilter::releaseAllRemoteInputs() {
    // Release any held remote keys in clean reverse/modifier-safe order
    if (!m_activeKeyMap.isEmpty()) {
        const QList<QByteArray> remoteCodes = m_activeKeyMap.values();
        m_activeKeyMap.clear();
        for (const QByteArray &remoteCode : remoteCodes) {
            const QByteArray pkt = TailRemoteProtocol::encodeKey(false, remoteCode, TailRemoteProtocol::ModNone, false);
            if (!pkt.isEmpty()) {
                emit sendReliablePacket(pkt);
            }
        }
    }
    m_physicalModsHeld.clear();

    // Release any held remote mouse buttons
    if (m_pressedButtonsMask != 0) {
        for (uint8_t domBtn = 0; domBtn < 5; ++domBtn) {
            if (m_pressedButtonsMask & (1u << domBtn)) {
                emit sendReliablePacket(
                    TailRemoteProtocol::encodeMouseButton(false, domBtn, m_lastNormX, m_lastNormY, TailRemoteProtocol::ModNone, nextSeq()));
            }
        }
        m_pressedButtonsMask = 0;
    }
}

void StreamInputFilter::injectRawDomKey(const QByteArray &physicalDomCode, bool isPress) {
    if (!m_streamingActive || !m_inputCaptured || physicalDomCode.isEmpty()) {
        return;
    }
    if (isPress) {
        const bool isRepeat = m_activeKeyMap.contains(physicalDomCode);
        const QByteArray remoteCode = EvdevKeyMap::applyCtrlSuperSwap(physicalDomCode, m_swapCtrlSuper);
        m_activeKeyMap.insert(physicalDomCode, remoteCode);
        const QByteArray pkt = TailRemoteProtocol::encodeKey(true, remoteCode, currentRemoteModifiers(), isRepeat);
        if (!pkt.isEmpty()) {
            emit sendReliablePacket(pkt);
        }
    } else if (m_activeKeyMap.contains(physicalDomCode)) {
        const QByteArray remoteCode = m_activeKeyMap.take(physicalDomCode);
        const QByteArray pkt = TailRemoteProtocol::encodeKey(false, remoteCode, currentRemoteModifiers(), false);
        if (!pkt.isEmpty()) {
            emit sendReliablePacket(pkt);
        }
    }
}

bool StreamInputFilter::belongsToExcludedOverlay(QObject *obj) const {
    auto *w = qobject_cast<QWidget *>(obj);
    while (w) {
        if ((m_exclude1 && w == m_exclude1) || (m_exclude2 && w == m_exclude2)) {
            return true;
        }
        w = w->parentWidget();
    }
    return false;
}

bool StreamInputFilter::belongsToViewport(QObject *obj) const {
    if (!m_viewport || !obj) {
        return false;
    }
    if (belongsToExcludedOverlay(obj)) {
        return false;
    }
    if (auto *w = qobject_cast<QWidget *>(obj)) {
        if (w == m_viewport || m_viewport->isAncestorOf(w) || w == m_viewport->window()) {
            return true;
        }
    }
    return false;
}

QRectF StreamInputFilter::computeVideoContentRect() const {
    if (!m_viewport) {
        return QRectF(0, 0, 1, 1);
    }
    const double vw = std::max(1, m_viewport->width());
    const double vh = std::max(1, m_viewport->height());
    const double fw = std::max(1, m_videoWidth);
    const double fh = std::max(1, m_videoHeight);

    if (m_scaleMode == QLatin1String("stretch")) {
        return QRectF(0.0, 0.0, vw, vh);
    }

    if (m_scaleMode == QLatin1String("actual")) {
        const double dpr = m_viewport->devicePixelRatioF() > 0.0 ? m_viewport->devicePixelRatioF() : 1.0;
        const double logicalW = fw / dpr;
        const double logicalH = fh / dpr;
        const double left = (vw - logicalW) * 0.5;
        const double top = (vh - logicalH) * 0.5;
        return QRectF(left, top, logicalW, logicalH);
    }

    // Default "fit" (preserve aspect ratio with letterbox/pillarbox)
    const double scale = std::min(vw / fw, vh / fh);
    const double rw = fw * scale;
    const double rh = fh * scale;
    return QRectF((vw - rw) * 0.5, (vh - rh) * 0.5, rw, rh);
}

bool StreamInputFilter::mapViewportPointToNormalized(const QPointF &posInViewport, bool clampOutside,
                                                     double &outX, double &outY) const {
    const QRectF rect = computeVideoContentRect();
    if (rect.width() <= 1.0 || rect.height() <= 1.0) {
        return false;
    }

    if (!clampOutside && !rect.contains(posInViewport)) {
        return false;
    }

    const double nx = (posInViewport.x() - rect.left()) / std::max(1.0, rect.width() - 1.0);
    const double ny = (posInViewport.y() - rect.top()) / std::max(1.0, rect.height() - 1.0);
    outX = std::clamp(nx, 0.0, 1.0);
    outY = std::clamp(ny, 0.0, 1.0);
    return true;
}

bool StreamInputFilter::eventFilter(QObject *watched, QEvent *event) {
    if (!m_streamingActive || !m_viewport) {
        return QObject::eventFilter(watched, event);
    }

    // Release all held remote inputs if window deactivates or modal dialog pops up
    if (event->type() == QEvent::ApplicationStateChange || event->type() == QEvent::WindowDeactivate) {
        if (QApplication::applicationState() != Qt::ApplicationActive) {
            releaseAllRemoteInputs();
        }
        return QObject::eventFilter(watched, event);
    }

    if (QApplication::activeModalWidget() != nullptr) {
        return QObject::eventFilter(watched, event);
    }

    switch (event->type()) {
        case QEvent::ShortcutOverride: {
            if (belongsToViewport(watched)) {
                // Always block Qt/Chromium shortcuts while streaming so Ctrl+W, Tab, F5, Esc, etc. never fire locally!
                event->accept();
                return true;
            }
            break;
        }
        case QEvent::KeyPress: {
            if (belongsToViewport(watched)) {
                return handleKeyEvent(static_cast<QKeyEvent *>(event), true);
            }
            break;
        }
        case QEvent::KeyRelease: {
            if (belongsToViewport(watched)) {
                return handleKeyEvent(static_cast<QKeyEvent *>(event), false);
            }
            break;
        }
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick: {
            if (m_inputCaptured && belongsToViewport(watched) && qobject_cast<QWidget *>(watched) != m_viewport->window()) {
                return handleMouseButton(static_cast<QMouseEvent *>(event), true);
            }
            break;
        }
        case QEvent::MouseButtonRelease: {
            if (m_inputCaptured && belongsToViewport(watched) && qobject_cast<QWidget *>(watched) != m_viewport->window()) {
                return handleMouseButton(static_cast<QMouseEvent *>(event), false);
            }
            break;
        }
        case QEvent::MouseMove: {
            if (belongsToViewport(watched) && qobject_cast<QWidget *>(watched) != m_viewport->window()) {
                return handleMouseMove(static_cast<QMouseEvent *>(event));
            }
            break;
        }
        case QEvent::Wheel: {
            if (m_inputCaptured && belongsToViewport(watched) && qobject_cast<QWidget *>(watched) != m_viewport->window()) {
                return handleWheel(static_cast<QWheelEvent *>(event));
            }
            break;
        }
        case QEvent::ContextMenu: {
            if (m_inputCaptured && belongsToViewport(watched)) {
                event->accept();
                return true; // Suppress browser right-click context menu completely
            }
            break;
        }
        default:
            break;
    }

    return QObject::eventFilter(watched, event);
}

bool StreamInputFilter::handleKeyEvent(QKeyEvent *keyEvent, bool isPress) {
    const QByteArray physicalCode = EvdevKeyMap::mapKeyEventToDomCode(keyEvent);
    if (physicalCode.isEmpty()) {
        return false;
    }

    if (physicalCode == QByteArrayLiteral("CapsLock") && isPress && !keyEvent->isAutoRepeat()) {
        m_capsLockActive = !m_capsLockActive;
    }

    // Track physical Ctrl / Alt / Shift state for Moonlight Ctrl+Alt+Shift+<Key> chords
    const uint8_t physModBit = EvdevKeyMap::modifierBitForDomCode(physicalCode);
    if (physModBit != 0) {
        if (isPress) {
            m_physicalModsHeld.insert(physicalCode);
        } else {
            m_physicalModsHeld.remove(physicalCode);
        }
    }

    // Swallow the key release of a triggered Moonlight chord
    if (!isPress && !m_swallowedChordKey.isEmpty() && physicalCode == m_swallowedChordKey) {
        m_swallowedChordKey.clear();
        keyEvent->accept();
        return true;
    }

    const bool hasPhysCtrl = m_physicalModsHeld.contains(QByteArrayLiteral("ControlLeft")) ||
                             m_physicalModsHeld.contains(QByteArrayLiteral("ControlRight")) ||
                             keyEvent->modifiers().testFlag(Qt::ControlModifier);
    const bool hasPhysAlt = m_physicalModsHeld.contains(QByteArrayLiteral("AltLeft")) ||
                            m_physicalModsHeld.contains(QByteArrayLiteral("AltRight")) ||
                            keyEvent->modifiers().testFlag(Qt::AltModifier);
    const bool hasPhysShift = m_physicalModsHeld.contains(QByteArrayLiteral("ShiftLeft")) ||
                              m_physicalModsHeld.contains(QByteArrayLiteral("ShiftRight")) ||
                              keyEvent->modifiers().testFlag(Qt::ShiftModifier);

    // Check Moonlight-Qt Ctrl+Alt+Shift+<Key> local session chords (works whether grabbed or ungrabbed!)
    if (isPress && !keyEvent->isAutoRepeat() && hasPhysCtrl && hasPhysAlt && hasPhysShift && physModBit == 0) {
        MoonlightAction action{};
        bool matched = true;
        if (physicalCode == QByteArrayLiteral("KeyZ")) {
            action = MoonlightAction::ToggleGrab;
        } else if (physicalCode == QByteArrayLiteral("KeyQ")) {
            action = MoonlightAction::Disconnect;
        } else if (physicalCode == QByteArrayLiteral("KeyX")) {
            action = MoonlightAction::ToggleFullscreen;
        } else if (physicalCode == QByteArrayLiteral("KeyS")) {
            action = MoonlightAction::ToggleStatsHud;
        } else if (physicalCode == QByteArrayLiteral("KeyM")) {
            action = MoonlightAction::ToggleMute;
        } else if (physicalCode == QByteArrayLiteral("KeyD")) {
            action = MoonlightAction::NextDisplay;
        } else if (physicalCode == QByteArrayLiteral("KeyV")) {
            action = MoonlightAction::TypeClipboardText;
        } else if (physicalCode == QByteArrayLiteral("KeyF")) {
            action = MoonlightAction::DownloadRemoteFile;
        } else if (physicalCode == QByteArrayLiteral("KeyC")) {
            action = MoonlightAction::ToggleSwapCtrlSuper;
        } else if (physicalCode == QByteArrayLiteral("KeyL")) {
            action = MoonlightAction::ToggleConfineCursor;
        } else if (physicalCode == QByteArrayLiteral("KeyR")) {
            action = MoonlightAction::RequestKeyframe;
        } else if (physicalCode == QByteArrayLiteral("KeyB")) {
            action = MoonlightAction::ToggleControlBar;
        } else if (physicalCode == QByteArrayLiteral("Delete") || physicalCode == QByteArrayLiteral("End")) {
            action = MoonlightAction::SendCtrlAltDel;
        } else if (physicalCode == QByteArrayLiteral("KeyH") || physicalCode == QByteArrayLiteral("F1")) {
            action = MoonlightAction::ShowShortcutsHelp;
        } else if (physicalCode == QByteArrayLiteral("KeyE")) {
            action = MoonlightAction::OpenLogs;
        } else {
            matched = false;
        }

        if (matched) {
            TR_LOG_INFO(QStringLiteral("INPUT"),
                        QStringLiteral("Moonlight chord triggered: Ctrl+Alt+Shift+%1").arg(QString::fromLatin1(physicalCode)));
            m_swallowedChordKey = physicalCode;
            // Release remote modifiers first so remote PC never gets stuck Ctrl+Alt+Shift!
            const QSet<QByteArray> savedPhysMods = m_physicalModsHeld;
            releaseAllRemoteInputs();
            m_physicalModsHeld = savedPhysMods;
            emit moonlightActionTriggered(action);
            keyEvent->accept();
            return true;
        }
    }

    if (!m_inputCaptured) {
        return false;
    }

    if (isPress) {
        const QByteArray remoteCode = EvdevKeyMap::applyCtrlSuperSwap(physicalCode, m_swapCtrlSuper);
        m_activeKeyMap.insert(physicalCode, remoteCode);
        const uint8_t mods = currentRemoteModifiers();
        const QByteArray pkt = TailRemoteProtocol::encodeKey(true, remoteCode, mods, keyEvent->isAutoRepeat());
        if (!pkt.isEmpty()) {
            emit sendReliablePacket(pkt);
        }
    } else {
        if (m_activeKeyMap.contains(physicalCode)) {
            const QByteArray remoteCode = m_activeKeyMap.take(physicalCode);
            const uint8_t mods = currentRemoteModifiers();
            const QByteArray pkt = TailRemoteProtocol::encodeKey(false, remoteCode, mods, false);
            if (!pkt.isEmpty()) {
                emit sendReliablePacket(pkt);
            }
        }
    }

    keyEvent->accept();
    return true;
}

bool StreamInputFilter::handleMouseButton(QMouseEvent *mouseEvent, bool isPress) {
    auto *senderWidget = qobject_cast<QWidget *>(sender() ? sender() : m_viewport.data());
    Q_UNUSED(senderWidget);

    const QPointF globalPos = mouseEvent->globalPosition();
    const QPointF localPos = m_viewport->mapFromGlobal(globalPos.toPoint());

    const int domBtn = TailRemoteProtocol::qtMouseButtonToDom(mouseEvent->button());
    if (domBtn < 0) {
        return false;
    }

    double nx = m_lastNormX;
    double ny = m_lastNormY;
    if (!mapViewportPointToNormalized(localPos, !isPress && m_pressedButtonsMask != 0, nx, ny)) {
        if (isPress) {
            mouseEvent->accept();
            return true;
        }
    } else {
        m_lastNormX = nx;
        m_lastNormY = ny;
    }

    if (isPress) {
        m_pressedButtonsMask |= static_cast<uint8_t>(1u << domBtn);
        m_viewport->setFocus(Qt::MouseFocusReason);
    } else {
        m_pressedButtonsMask &= static_cast<uint8_t>(~(1u << domBtn));
    }

    emit sendReliablePacket(TailRemoteProtocol::encodeMouseButton(
        isPress, static_cast<uint8_t>(domBtn), m_lastNormX, m_lastNormY, currentRemoteModifiers(), nextSeq()));

    mouseEvent->accept();
    return true;
}

bool StreamInputFilter::handleMouseMove(QMouseEvent *mouseEvent) {
    const QPointF localPos = m_viewport->mapFromGlobal(mouseEvent->globalPosition().toPoint());

    // Reveal top floating toolbar when hovering at the very top 4px edge with no mouse buttons pressed
    if (m_pressedButtonsMask == 0 && localPos.y() <= 4.0 && localPos.x() >= m_viewport->width() * 0.25 &&
        localPos.x() <= m_viewport->width() * 0.75) {
        emit topEdgeRevealed();
    }

    if (!m_inputCaptured) {
        return false;
    }

    double nx = 0.0;
    double ny = 0.0;
    const bool dragging = (m_pressedButtonsMask != 0);
    if (!mapViewportPointToNormalized(localPos, dragging, nx, ny)) {
        return false;
    }

    // Light 2ms micro-coalesce on hover only (~500Hz max) to keep SCTP buffer at 0
    if (!dragging && m_hoverThrottleTimer.nsecsElapsed() < 1800000LL) {
        if (std::abs(nx - m_lastNormX) < 0.008 && std::abs(ny - m_lastNormY) < 0.008) {
            return true;
        }
    }
    m_hoverThrottleTimer.restart();

    m_lastNormX = nx;
    m_lastNormY = ny;
    const QByteArray pkt = TailRemoteProtocol::encodeMouseMove(nx, ny, currentRemoteModifiers(), nextSeq());
    if (dragging) {
        emit sendReliablePacket(pkt); // Dragging uses ordered input channel so drag never reorders vs mouseup!
    } else {
        emit sendUnreliableMousePacket(pkt); // Hover uses unordered 0-retransmit mouse channel!
    }
    return true;
}

bool StreamInputFilter::handleWheel(QWheelEvent *wheelEvent) {
    const QPointF localPos = m_viewport->mapFromGlobal(wheelEvent->globalPosition().toPoint());
    double nx = m_lastNormX;
    double ny = m_lastNormY;
    if (!mapViewportPointToNormalized(localPos, false, nx, ny)) {
        return false;
    }

    float dx = 0.0f;
    float dy = 0.0f;
    if (!wheelEvent->pixelDelta().isNull()) {
        dx = static_cast<float>(-wheelEvent->pixelDelta().x());
        dy = static_cast<float>(-wheelEvent->pixelDelta().y());
    } else {
        // Qt angleDelta is in eighths of a degree (120 = 1 standard wheel notch -> ~100px in DOM wheel)
        dx = static_cast<float>(-wheelEvent->angleDelta().x()) * (100.0f / 120.0f);
        dy = static_cast<float>(-wheelEvent->angleDelta().y()) * (100.0f / 120.0f);
    }

    if (std::abs(dx) > 0.01f || std::abs(dy) > 0.01f) {
        emit sendReliablePacket(TailRemoteProtocol::encodeWheel(nx, ny, dx, dy, currentRemoteModifiers(), true));
    }
    wheelEvent->accept();
    return true;
}
