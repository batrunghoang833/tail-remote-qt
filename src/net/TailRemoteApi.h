#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QString>
#include <functional>

class PersistentCookieJar;

struct RemoteDisplayInfo {
    QString id;
    QString name;
    int width = 1920;
    int height = 1080;
    int pixelWidth = 1920;
    int pixelHeight = 1080;
    int refreshRate = 60;
    bool primary = false;
    bool isVirtual = false;
    bool canRestore = false;
    bool hdr = false;
    bool cursorBaked = false;

    static RemoteDisplayInfo fromJson(const QJsonObject &obj);
};

struct WakeablePeerInfo {
    QString name;
    QString mac;
    QString broadcast;
    QString lastSeen;
};

struct HostStatusInfo {
    QString name;
    QString platform;
    QString version;
    QStringList codecs;
    QList<RemoteDisplayInfo> displays;
    QList<WakeablePeerInfo> wakeablePeers;
    bool sessionLocked = false;
    bool canUnlock = false;
    bool sameDevice = false;
    bool screenRecording = true;
    bool virtualDisplays = true;
    bool displayModes = true;
    int connections = 0;
    QString lastSessionErrorCode;
    QString lastSessionError;

    static HostStatusInfo fromJson(const QJsonObject &obj);
};

struct ApiError {
    int httpStatus = 0;
    QString code;
    QString message;
    bool authRequired = false;
};

struct OfferParams {
    QString sdp;
    QString displayId;
    QString clientId;
    int fps = 60;
    int maxBitrateMbps = 0; // 0 = omit (auto maxxing)
    int maxWidth = 0;
    int maxHeight = 0;
    QString codec = QStringLiteral("auto");
    QString preferredCodec;
    int hevcLevel = 0;
    bool audio = true;
    bool hdr = false;
    bool showCursor = false;
    bool switchDirection = false;
};

struct OfferResponse {
    QString sessionId;
    QString answerSdp;
};

struct HostEncoderStats {
    QString encoderImplementation;
    bool powerEfficient = false;
    int frameWidth = 0;
    int frameHeight = 0;
    double framesPerSecond = 0.0;
    double totalEncodeTime = 0.0;
    qint64 framesEncoded = 0;
    QString networkPath;
};

class TailRemoteApi : public QObject {
    Q_OBJECT

public:
    explicit TailRemoteApi(PersistentCookieJar *cookieJar, QObject *parent = nullptr);

    void setAllowSelfSignedTls(bool allow) { m_allowSelfSignedTls = allow; }
    bool allowSelfSignedTls() const { return m_allowSelfSignedTls; }

    using JsonCallback = std::function<void(bool ok, const QJsonObject &json, const ApiError &err)>;

    void fetchStatus(const QString &baseUrl, int timeoutMs,
                     std::function<void(bool ok, const HostStatusInfo &status, const ApiError &err)> cb);
    void authenticate(const QString &baseUrl, const QString &token,
                      std::function<void(bool ok, const ApiError &err)> cb);
    void unlockSession(const QString &baseUrl, const QString &password,
                       std::function<void(bool ok, const ApiError &err)> cb);
    void sendOffer(const QString &baseUrl, const OfferParams &params,
                   std::function<void(bool ok, const OfferResponse &resp, const ApiError &err)> cb);
    void deleteSession(const QString &baseUrl, const QString &sessionId);
    void updateStream(const QString &baseUrl, const QString &sessionId, int fps, int maxBitrateMbps,
                      int maxWidth = 0, int maxHeight = 0, JsonCallback cb = nullptr);
    void switchDisplay(const QString &baseUrl, const QString &sessionId, const QString &displayId,
                       int fps, int maxBitrateMbps,
                       std::function<void(bool ok, const ApiError &err)> cb);
    void fetchSessionStats(const QString &baseUrl, const QString &sessionId,
                           std::function<void(bool ok, const HostEncoderStats &stats, const ApiError &err)> cb);

    void createVirtualDisplay(const QString &baseUrl, int width, int height, bool hiDPI,
                              std::function<void(bool ok, const RemoteDisplayInfo &disp, const ApiError &err)> cb);
    void removeVirtualDisplay(const QString &baseUrl, const QString &displayId,
                              std::function<void(bool ok, const ApiError &err)> cb);
    void matchDisplayResolution(const QString &baseUrl, const QString &displayId, int width, int height,
                                bool hiDPI, const QString &sessionId,
                                std::function<void(bool ok, const RemoteDisplayInfo &disp, const ApiError &err)> cb);
    void restoreDisplayResolution(const QString &baseUrl, const QString &displayId,
                                  std::function<void(bool ok, const RemoteDisplayInfo &disp, const ApiError &err)> cb);

    void getClipboard(const QString &baseUrl,
                      std::function<void(bool ok, const QString &text, const ApiError &err)> cb);
    void setClipboardText(const QString &baseUrl, const QString &text, const QString &html = QString(),
                          std::function<void(bool ok, const ApiError &err)> cb = nullptr);
    void setClipboardFiles(const QString &baseUrl, const QStringList &remotePaths,
                           std::function<void(bool ok, const ApiError &err)> cb = nullptr);

    void uploadFile(const QString &baseUrl, const QString &localFilePath, const QString &destination,
                    const QString &transferId,
                    std::function<void(qint64 sent, qint64 total)> onProgress,
                    std::function<void(bool ok, const QString &remotePath, const ApiError &err)> cb);
    void downloadFile(const QString &baseUrl, const QString &fileToken, const QString &saveFilePath,
                      std::function<void(bool ok, const QString &savedPath, const ApiError &err)> cb);

    void sendWakeOnLan(const QString &macAddress, const QString &broadcastIp = QString(),
                       const QString &relayBaseUrl = QString(),
                       std::function<void(bool ok, const QString &detail)> cb = nullptr);

    static QByteArray buildMagicPacket(const QString &macAddress);

private:
    QNetworkRequest makeRequest(const QString &baseUrl, const QString &path, int timeoutMs = 8000) const;
    void requestJson(const QString &method, const QString &baseUrl, const QString &path,
                     const QJsonObject *body, int timeoutMs, JsonCallback cb);
    static QString readLocalTailRemoteKey();

    QNetworkAccessManager *m_nam = nullptr;
    bool m_allowSelfSignedTls = true;
    QString m_localKey;
};
