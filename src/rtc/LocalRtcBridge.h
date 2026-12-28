#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTcpServer>
#include <QWebSocket>
#include <QWebSocketServer>
#include <QUrl>

struct ClientRtcStats {
    QString codec;
    QString decoderImplementation;
    bool hwDecoder = false;
    int frameWidth = 0;
    int frameHeight = 0;
    double fps = 0.0;
    double rttMs = -1.0;
    double bitrateMbps = 0.0;
    double lossPct = 0.0;
    qint64 framesDecoded = 0;
    qint64 framesDropped = 0;
    QString iceState;
    QString connState;
};

class LocalRtcBridge : public QObject {
    Q_OBJECT

public:
    explicit LocalRtcBridge(QObject *parent = nullptr);
    ~LocalRtcBridge() override;

    bool start();
    QUrl enginePageUrl() const;
    bool isEngineReady() const { return m_wsClient != nullptr; }

    // Commands to embedded WebRTC engine
    void requestOffer(const QString &codecPref, bool hdr, bool audio,
                      int pixelWidth, int pixelHeight, int fps, const QStringList &hostCodecs);
    void setRemoteAnswer(const QString &answerSdp);
    void sendControlText(const QString &text);
    void setAudioMuted(bool muted);
    void setScaleMode(const QString &mode);
    void closePeerConnection();

    // Zero-copy binary input packets
    void sendReliableInputPacket(const QByteArray &packet);
    void sendUnreliableMousePacket(const QByteArray &packet);

signals:
    void engineReady();
    void offerCreated(const QString &sdp, const QString &preferredCodec, int hevcLevel);
    void connectionStateChanged(const QString &connState, const QString &iceState);
    void firstFrameRendered(int width, int height);
    void videoDimensionsChanged(int width, int height);
    void hostBinaryMessageReceived(const QByteArray &data);
    void hostTextMessageReceived(const QString &text);
    void rtcStatsUpdated(const ClientRtcStats &stats);
    void hevcFallbackRequested();
    void engineError(const QString &context, const QString &error);

private slots:
    void onHttpNewConnection();
    void onWsNewConnection();
    void onWsTextMessage(const QString &message);
    void onWsBinaryMessage(const QByteArray &data);

private:
    void sendJsonCommand(const QJsonObject &cmd);
    QByteArray buildEngineHtml() const;

    QTcpServer *m_httpServer = nullptr;
    QWebSocketServer *m_wsServer = nullptr;
    QPointer<QWebSocket> m_wsClient;
    QString m_secret;
    QList<QJsonObject> m_pendingCommands;
};
