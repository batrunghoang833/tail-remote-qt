#include "ui/StatsOverlayWidget.h"

#include <QVBoxLayout>

StatsOverlayWidget::StatsOverlayWidget(QWidget *parent)
    : QWidget(parent) {
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_StyledBackground, true);
    setObjectName(QStringLiteral("StatsOverlayWidget"));

    setStyleSheet(QStringLiteral(R"(
        #StatsOverlayWidget {
            background-color: rgba(11, 13, 19, 218);
            border: 1px solid rgba(255, 255, 255, 32);
            border-radius: 10px;
        }
        QLabel#StatsTitle {
            color: #60a5fa;
            font-family: "JetBrains Mono", "Fira Code", monospace;
            font-size: 11px;
            font-weight: 700;
        }
        QLabel#StatsBody {
            color: #e4e4e7;
            font-family: "JetBrains Mono", "Fira Code", monospace;
            font-size: 11px;
        }
    )"));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 9, 12, 9);
    layout->setSpacing(4);

    m_titleLabel = new QLabel(QStringLiteral("TAILREMOTE-QT · PERFORMANCE HUD"), this);
    m_titleLabel->setObjectName(QStringLiteral("StatsTitle"));

    m_bodyLabel = new QLabel(QStringLiteral("Waiting for WebRTC stream…"), this);
    m_bodyLabel->setObjectName(QStringLiteral("StatsBody"));

    layout->addWidget(m_titleLabel);
    layout->addWidget(m_bodyLabel);
}

void StatsOverlayWidget::resetStats() {
    m_client = ClientRtcStats{};
    m_host = HostEncoderStats{};
    m_prevHostFrames = 0;
    m_prevHostEncodeTime = 0.0;
    m_hostEncodeMsPerFrame = 0.0;
    m_bodyLabel->setText(QStringLiteral("Connecting to remote host…"));
}

void StatsOverlayWidget::updateClientStats(const ClientRtcStats &stats) {
    m_client = stats;
    refreshText();
}

void StatsOverlayWidget::updateHostStats(const HostEncoderStats &stats) {
    if (m_prevHostFrames > 0 && stats.framesEncoded > m_prevHostFrames) {
        const qint64 df = stats.framesEncoded - m_prevHostFrames;
        const double dt = stats.totalEncodeTime - m_prevHostEncodeTime;
        if (df > 0 && dt >= 0.0) {
            m_hostEncodeMsPerFrame = (dt * 1000.0) / static_cast<double>(df);
        }
    }
    m_prevHostFrames = stats.framesEncoded;
    m_prevHostEncodeTime = stats.totalEncodeTime;
    m_host = stats;
    refreshText();
}

void StatsOverlayWidget::updateInputStatus(bool keyboardGrabActive, bool cursorConfined, const QString &backend) {
    m_grabActive = keyboardGrabActive;
    m_cursorConfined = cursorConfined;
    m_backendName = backend;
    refreshText();
}

void StatsOverlayWidget::refreshText() {
    const QString codec = m_client.codec.isEmpty() ? QStringLiteral("—") : m_client.codec;
    const QString res = (m_client.frameWidth > 0 && m_client.frameHeight > 0)
                            ? QStringLiteral("%1×%2").arg(m_client.frameWidth).arg(m_client.frameHeight)
                            : QStringLiteral("—");
    const QString fps = QStringLiteral("%1 FPS").arg(m_client.fps, 0, 'f', 0);

    QString pathStr = QStringLiteral("Direct P2P");
    if (m_host.networkPath.startsWith(QLatin1String("relay:"))) {
        pathStr = QStringLiteral("DERP (%1)").arg(m_host.networkPath.mid(6));
    } else if (m_host.networkPath == QLatin1String("peer-relay")) {
        pathStr = QStringLiteral("Peer Relay");
    }

    const QString rtt = m_client.rttMs >= 0.0 ? QStringLiteral("%1 ms").arg(m_client.rttMs, 0, 'f', 1)
                                              : QStringLiteral("—");
    const QString bitrate = QStringLiteral("%1 Mbps").arg(m_client.bitrateMbps, 0, 'f', 1);
    const QString loss = QStringLiteral("%1%").arg(m_client.lossPct, 0, 'f', 1);

    QString decStr = m_client.decoderImplementation.isEmpty() ? QStringLiteral("Auto") : m_client.decoderImplementation;
    if (m_client.hwDecoder) {
        decStr += QStringLiteral(" (HW)");
    }

    QString encStr = m_host.encoderImplementation.isEmpty() ? QStringLiteral("Host Auto") : m_host.encoderImplementation;
    if (m_host.powerEfficient) {
        encStr += QStringLiteral(" (HW)");
    }
    if (m_hostEncodeMsPerFrame > 0.01) {
        encStr += QStringLiteral(" · %1 ms/f").arg(m_hostEncodeMsPerFrame, 0, 'f', 1);
    }

    const QString grabStr = m_grabActive
                                ? QStringLiteral("ON (%1)%2")
                                      .arg(m_backendName.isEmpty() ? QStringLiteral("Native") : m_backendName)
                                      .arg(m_cursorConfined ? QStringLiteral(" + Cursor Locked") : QString())
                                : QStringLiteral("OFF (Ctrl+Alt+Shift+Z to grab)");

    const QString text = QStringLiteral(
        "Stream  : %1 · %2 @ %3\n"
        "Network : %4 · RTT %5 · %6 · Loss %7\n"
        "Decoder : %8 · Dropped %9\n"
        "Encoder : %10\n"
        "Input   : %11")
        .arg(codec, res, fps,
             pathStr, rtt, bitrate, loss,
             decStr, QString::number(m_client.framesDropped),
             encStr,
             grabStr);

    m_bodyLabel->setText(text);
    adjustSize();
}
