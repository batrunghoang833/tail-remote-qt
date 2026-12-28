#pragma once

#include "net/TailRemoteApi.h"
#include "rtc/LocalRtcBridge.h"
#include <QLabel>
#include <QWidget>

class StatsOverlayWidget : public QWidget {
    Q_OBJECT

public:
    explicit StatsOverlayWidget(QWidget *parent = nullptr);

    void updateClientStats(const ClientRtcStats &stats);
    void updateHostStats(const HostEncoderStats &stats);
    void updateInputStatus(bool keyboardGrabActive, bool cursorConfined, const QString &backend);
    void resetStats();

private:
    void refreshText();

    QLabel *m_titleLabel = nullptr;
    QLabel *m_bodyLabel = nullptr;

    ClientRtcStats m_client;
    HostEncoderStats m_host;
    qint64 m_prevHostFrames = 0;
    double m_prevHostEncodeTime = 0.0;
    double m_hostEncodeMsPerFrame = 0.0;

    bool m_grabActive = false;
    bool m_cursorConfined = false;
    QString m_backendName;
};
