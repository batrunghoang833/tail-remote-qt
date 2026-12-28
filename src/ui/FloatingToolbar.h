#pragma once

#include "net/TailRemoteApi.h"
#include <QComboBox>
#include <QPushButton>
#include <QTimer>
#include <QWidget>

class FloatingToolbar : public QWidget {
    Q_OBJECT

public:
    explicit FloatingToolbar(QWidget *parent = nullptr);

    void setDisplays(const QList<RemoteDisplayInfo> &displays, const QString &activeId, bool canCreateVirtual);
    void setGrabState(bool grabbed);
    void setMutedState(bool muted);
    void setFullscreenState(bool fullscreen);
    void setStatsVisibleState(bool visible);
    void setScaleMode(const QString &scaleMode);
    void setBitratePreset(int maxBitrateMbps);

    void revealTemporarily(int ms = 2800);
    void toggleVisibility();
    bool isPinned() const { return m_pinned; }

signals:
    void toggleGrabClicked();
    void displaySelected(const QString &displayId);
    void createVirtualDisplayRequested();
    void matchScreenResolutionRequested();
    void bitrateChanged(int maxBitrateMbps); // 0 = Auto Maxxing
    void scaleModeChanged(const QString &scaleMode);
    void toggleMuteClicked();
    void toggleStatsClicked();
    void openLogsClicked();
    void showShortcutsClicked();
    void toggleFullscreenClicked();
    void disconnectClicked();

protected:
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QPushButton *m_pinBtn = nullptr;
    QPushButton *m_grabBtn = nullptr;
    QComboBox *m_displayCombo = nullptr;
    QPushButton *m_matchResBtn = nullptr;
    QComboBox *m_bitrateCombo = nullptr;
    QComboBox *m_scaleCombo = nullptr;
    QPushButton *m_muteBtn = nullptr;
    QPushButton *m_statsBtn = nullptr;
    QPushButton *m_logsBtn = nullptr;
    QPushButton *m_helpBtn = nullptr;
    QPushButton *m_fullscreenBtn = nullptr;
    QPushButton *m_disconnectBtn = nullptr;

    QTimer *m_hideTimer = nullptr;
    bool m_pinned = false;
    bool m_updatingCombo = false;
};
