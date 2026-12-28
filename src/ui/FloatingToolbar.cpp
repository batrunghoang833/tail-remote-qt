#include "ui/FloatingToolbar.h"

#include <QHBoxLayout>
#include <QStyle>

FloatingToolbar::FloatingToolbar(QWidget *parent)
    : QWidget(parent)
    , m_hideTimer(new QTimer(this)) {
    setAttribute(Qt::WA_StyledBackground, true);
    setObjectName(QStringLiteral("FloatingToolbar"));
    setFocusPolicy(Qt::NoFocus);

    setStyleSheet(QStringLiteral(R"(
        #FloatingToolbar {
            background-color: rgba(14, 17, 25, 232);
            border: 1px solid rgba(255, 255, 255, 36);
            border-radius: 12px;
        }
        QPushButton {
            background-color: rgba(255, 255, 255, 12);
            color: #f4f4f5;
            border: 1px solid rgba(255, 255, 255, 20);
            border-radius: 7px;
            padding: 5px 10px;
            font-size: 12px;
            font-weight: 600;
        }
        QPushButton:hover {
            background-color: rgba(255, 255, 255, 26);
        }
        QPushButton:checked {
            background-color: rgba(59, 130, 246, 85);
            border-color: rgba(96, 165, 250, 150);
            color: #ffffff;
        }
        QPushButton#GrabBtnActive {
            background-color: rgba(16, 185, 129, 65);
            border-color: rgba(52, 211, 153, 150);
            color: #a7f3d0;
        }
        QPushButton#DisconnectBtn {
            background-color: rgba(239, 68, 68, 65);
            border-color: rgba(248, 113, 113, 130);
            color: #fecaca;
        }
        QPushButton#DisconnectBtn:hover {
            background-color: rgba(239, 68, 68, 120);
        }
        QComboBox {
            background-color: rgba(255, 255, 255, 12);
            color: #f4f4f5;
            border: 1px solid rgba(255, 255, 255, 22);
            border-radius: 7px;
            padding: 4px 8px;
            font-size: 12px;
            min-width: 95px;
        }
        QComboBox QAbstractItemView {
            background-color: #141824;
            color: #f4f4f5;
            selection-background-color: #2563eb;
            border: 1px solid #2e364f;
        }
    )"));

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(10, 6, 10, 6);
    layout->setSpacing(6);

    m_pinBtn = new QPushButton(QStringLiteral("Pin"), this);
    m_pinBtn->setCheckable(true);
    m_pinBtn->setFocusPolicy(Qt::NoFocus);
    m_pinBtn->setToolTip(QStringLiteral("Keep toolbar visible (Ctrl+Alt+Shift+B toggles toolbar)"));

    m_grabBtn = new QPushButton(QStringLiteral("Grab: ON"), this);
    m_grabBtn->setFocusPolicy(Qt::NoFocus);
    m_grabBtn->setToolTip(QStringLiteral("Toggle OS Shortcut Capture (Ctrl+Alt+Shift+Z)"));

    m_displayCombo = new QComboBox(this);
    m_displayCombo->setFocusPolicy(Qt::NoFocus);
    m_displayCombo->setToolTip(QStringLiteral("Switch remote display (Ctrl+Alt+Shift+D)"));

    m_matchResBtn = new QPushButton(QStringLiteral("Match Res"), this);
    m_matchResBtn->setFocusPolicy(Qt::NoFocus);
    m_matchResBtn->setToolTip(QStringLiteral("Match remote display resolution to this window/screen"));

    m_bitrateCombo = new QComboBox(this);
    m_bitrateCombo->setFocusPolicy(Qt::NoFocus);
    m_bitrateCombo->setToolTip(QStringLiteral("Live bitrate limit"));
    m_bitrateCombo->addItem(QStringLiteral("Maxxing (Auto)"), 0);
    m_bitrateCombo->addItem(QStringLiteral("Data Saver (3M)"), 3);
    m_bitrateCombo->addItem(QStringLiteral("10 Mbps"), 10);
    m_bitrateCombo->addItem(QStringLiteral("25 Mbps"), 25);
    m_bitrateCombo->addItem(QStringLiteral("50 Mbps"), 50);
    m_bitrateCombo->addItem(QStringLiteral("100 Mbps"), 100);
    m_bitrateCombo->addItem(QStringLiteral("150 Mbps"), 150);

    m_scaleCombo = new QComboBox(this);
    m_scaleCombo->setFocusPolicy(Qt::NoFocus);
    m_scaleCombo->addItem(QStringLiteral("Scale: Fit"), QStringLiteral("fit"));
    m_scaleCombo->addItem(QStringLiteral("Scale: 1:1"), QStringLiteral("actual"));
    m_scaleCombo->addItem(QStringLiteral("Scale: Stretch"), QStringLiteral("stretch"));

    m_muteBtn = new QPushButton(QStringLiteral("Audio: ON"), this);
    m_muteBtn->setCheckable(true);
    m_muteBtn->setChecked(true);
    m_muteBtn->setFocusPolicy(Qt::NoFocus);
    m_muteBtn->setToolTip(QStringLiteral("Toggle remote audio (Ctrl+Alt+Shift+M)"));

    m_statsBtn = new QPushButton(QStringLiteral("HUD"), this);
    m_statsBtn->setCheckable(true);
    m_statsBtn->setFocusPolicy(Qt::NoFocus);
    m_statsBtn->setToolTip(QStringLiteral("Toggle performance stats HUD (Ctrl+Alt+Shift+S)"));

    m_logsBtn = new QPushButton(QStringLiteral("Logs"), this);
    m_logsBtn->setFocusPolicy(Qt::NoFocus);
    m_logsBtn->setToolTip(QStringLiteral("Open diagnostic logs & copy feedback report (Ctrl+Alt+Shift+E)"));

    m_helpBtn = new QPushButton(QStringLiteral("Hotkeys"), this);
    m_helpBtn->setFocusPolicy(Qt::NoFocus);
    m_helpBtn->setToolTip(QStringLiteral("Show Moonlight hotkey shortcuts (Ctrl+Alt+Shift+H)"));

    m_fullscreenBtn = new QPushButton(QStringLiteral("Fullscreen"), this);
    m_fullscreenBtn->setCheckable(true);
    m_fullscreenBtn->setFocusPolicy(Qt::NoFocus);
    m_fullscreenBtn->setToolTip(QStringLiteral("Toggle Fullscreen (Ctrl+Alt+Shift+X)"));

    m_disconnectBtn = new QPushButton(QStringLiteral("Disconnect"), this);
    m_disconnectBtn->setObjectName(QStringLiteral("DisconnectBtn"));
    m_disconnectBtn->setFocusPolicy(Qt::NoFocus);
    m_disconnectBtn->setToolTip(QStringLiteral("Disconnect session (Ctrl+Alt+Shift+Q)"));

    layout->addWidget(m_pinBtn);
    layout->addWidget(m_grabBtn);
    layout->addWidget(m_displayCombo);
    layout->addWidget(m_matchResBtn);
    layout->addWidget(m_bitrateCombo);
    layout->addWidget(m_scaleCombo);
    layout->addWidget(m_muteBtn);
    layout->addWidget(m_statsBtn);
    layout->addWidget(m_logsBtn);
    layout->addWidget(m_helpBtn);
    layout->addWidget(m_fullscreenBtn);
    layout->addWidget(m_disconnectBtn);

    m_hideTimer->setSingleShot(true);
    connect(m_hideTimer, &QTimer::timeout, this, [this]() {
        if (!m_pinned && !underMouse()) {
            hide();
        }
    });

    connect(m_pinBtn, &QPushButton::toggled, this, [this](bool checked) {
        m_pinned = checked;
        if (m_pinned) {
            m_hideTimer->stop();
            show();
        } else {
            revealTemporarily(2200);
        }
    });
    connect(m_grabBtn, &QPushButton::clicked, this, &FloatingToolbar::toggleGrabClicked);
    connect(m_matchResBtn, &QPushButton::clicked, this, &FloatingToolbar::matchScreenResolutionRequested);
    connect(m_muteBtn, &QPushButton::clicked, this, &FloatingToolbar::toggleMuteClicked);
    connect(m_statsBtn, &QPushButton::clicked, this, &FloatingToolbar::toggleStatsClicked);
    connect(m_logsBtn, &QPushButton::clicked, this, &FloatingToolbar::openLogsClicked);
    connect(m_helpBtn, &QPushButton::clicked, this, &FloatingToolbar::showShortcutsClicked);
    connect(m_fullscreenBtn, &QPushButton::clicked, this, &FloatingToolbar::toggleFullscreenClicked);
    connect(m_disconnectBtn, &QPushButton::clicked, this, &FloatingToolbar::disconnectClicked);

    connect(m_displayCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (m_updatingCombo || idx < 0) return;
        const QString data = m_displayCombo->itemData(idx).toString();
        if (data == QLatin1String("__add_virtual__")) {
            emit createVirtualDisplayRequested();
        } else if (!data.isEmpty()) {
            emit displaySelected(data);
        }
    });

    connect(m_bitrateCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (m_updatingCombo || idx < 0) return;
        emit bitrateChanged(m_bitrateCombo->itemData(idx).toInt());
    });

    connect(m_scaleCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (m_updatingCombo || idx < 0) return;
        emit scaleModeChanged(m_scaleCombo->itemData(idx).toString());
    });
}

void FloatingToolbar::setDisplays(const QList<RemoteDisplayInfo> &displays, const QString &activeId, bool canCreateVirtual) {
    m_updatingCombo = true;
    m_displayCombo->clear();
    int activeIndex = 0;
    for (int i = 0; i < displays.size(); ++i) {
        const RemoteDisplayInfo &d = displays[i];
        const QString label = QStringLiteral("%1 (%2×%3)%4")
                                  .arg(d.name)
                                  .arg(d.pixelWidth)
                                  .arg(d.pixelHeight)
                                  .arg(d.isVirtual ? QStringLiteral(" [Virtual]") : QString());
        m_displayCombo->addItem(label, d.id);
        if (d.id == activeId) {
            activeIndex = i;
        }
    }
    if (canCreateVirtual) {
        m_displayCombo->addItem(QStringLiteral("+ Add Virtual Display"), QStringLiteral("__add_virtual__"));
    }
    m_displayCombo->setCurrentIndex(activeIndex);
    m_updatingCombo = false;
}

void FloatingToolbar::setGrabState(bool grabbed) {
    m_grabBtn->setText(grabbed ? QStringLiteral("Grab: ON") : QStringLiteral("Grab: OFF"));
    m_grabBtn->setObjectName(grabbed ? QStringLiteral("GrabBtnActive") : QString());
    m_grabBtn->style()->unpolish(m_grabBtn);
    m_grabBtn->style()->polish(m_grabBtn);
}

void FloatingToolbar::setMutedState(bool muted) {
    m_muteBtn->setChecked(!muted);
    m_muteBtn->setText(muted ? QStringLiteral("Audio: Muted") : QStringLiteral("Audio: ON"));
}

void FloatingToolbar::setFullscreenState(bool fullscreen) {
    m_fullscreenBtn->setChecked(fullscreen);
    m_fullscreenBtn->setText(fullscreen ? QStringLiteral("Exit Full") : QStringLiteral("Fullscreen"));
}

void FloatingToolbar::setStatsVisibleState(bool visible) {
    m_statsBtn->setChecked(visible);
}

void FloatingToolbar::setScaleMode(const QString &scaleMode) {
    m_updatingCombo = true;
    for (int i = 0; i < m_scaleCombo->count(); ++i) {
        if (m_scaleCombo->itemData(i).toString() == scaleMode) {
            m_scaleCombo->setCurrentIndex(i);
            break;
        }
    }
    m_updatingCombo = false;
}

void FloatingToolbar::setBitratePreset(int maxBitrateMbps) {
    m_updatingCombo = true;
    int found = -1;
    for (int i = 0; i < m_bitrateCombo->count(); ++i) {
        if (m_bitrateCombo->itemData(i).toInt() == maxBitrateMbps) {
            found = i;
            break;
        }
    }
    if (found < 0 && maxBitrateMbps > 0) {
        m_bitrateCombo->addItem(QStringLiteral("%1 Mbps (Custom)").arg(maxBitrateMbps), maxBitrateMbps);
        found = m_bitrateCombo->count() - 1;
    }
    if (found >= 0) {
        m_bitrateCombo->setCurrentIndex(found);
    }
    m_updatingCombo = false;
}

void FloatingToolbar::revealTemporarily(int ms) {
    show();
    raise();
    if (!m_pinned) {
        m_hideTimer->start(ms);
    }
}

void FloatingToolbar::toggleVisibility() {
    if (isVisible()) {
        m_hideTimer->stop();
        hide();
    } else {
        revealTemporarily(4000);
    }
}

void FloatingToolbar::enterEvent(QEnterEvent *event) {
    m_hideTimer->stop();
    QWidget::enterEvent(event);
}

void FloatingToolbar::leaveEvent(QEvent *event) {
    if (!m_pinned) {
        m_hideTimer->start(1800);
    }
    QWidget::leaveEvent(event);
}
