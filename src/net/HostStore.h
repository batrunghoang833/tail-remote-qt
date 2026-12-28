#pragma once

#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>

struct StreamSettings {
    QString codec = QStringLiteral("auto");       // "auto", "H265", "H264"
    int fps = 60;                                 // 30, 60, 90, 120, 144
    QString bitrateMode = QStringLiteral("auto"); // "auto", "saver", "custom"
    int customBitrateMbps = 40;                   // 1..150 Mbps
    QString scaleMode = QStringLiteral("fit");    // "fit", "actual", "stretch"
    QString windowMode = QStringLiteral("fullscreen"); // "fullscreen", "borderless", "windowed"
    bool audioEnabled = true;
    bool hdrEnabled = false;
    bool autoGrabKeyboard = true;
    bool confineCursor = false;
    bool swapCtrlSuper = false;
    bool autoClipboardSync = true;
    bool showStatsHud = false;
    bool allowSelfSignedTls = true;

    int effectiveMaxBitrateMbps() const {
        if (bitrateMode == QLatin1String("saver")) {
            return 3;
        }
        if (bitrateMode == QLatin1String("custom")) {
            return qBound(1, customBitrateMbps, 150);
        }
        return 0; // 0 = unlimited / host auto ("Maxxing")
    }

    QJsonObject toJson() const;
    static StreamSettings fromJson(const QJsonObject &obj);
};

struct HostEntry {
    QString id;
    QString name;
    QString baseUrl;
    QString tailscaleDns;
    QString tailscaleIp;
    QString platform;
    QString macAddress;
    QString broadcastIp;
    QString savedToken;
    QString lastDisplayId;
    bool isManual = true;
    bool online = false;
    bool tailRemoteReady = false;
    int activeConnections = 0;

    QJsonObject toJson() const;
    static HostEntry fromJson(const QJsonObject &obj);
};

class HostStore : public QObject {
    Q_OBJECT

public:
    explicit HostStore(QObject *parent = nullptr);

    static QString configDirPath();
    QString clientId() const { return m_clientId; }

    const StreamSettings &settings() const { return m_settings; }
    void setSettings(const StreamSettings &settings);

    const QList<HostEntry> &hosts() const { return m_hosts; }
    HostEntry *findHostById(const QString &id);
    HostEntry *findHostByUrl(const QString &baseUrl);

    HostEntry upsertManualHost(const QString &rawUrlOrHost, const QString &customName = QString());
    void upsertDiscoveredHost(const HostEntry &discovered);
    void updateHostRuntimeStatus(const QString &baseUrl, const QString &name, const QString &platform,
                                 bool online, bool ready, int connections = 0);
    void setHostSavedToken(const QString &baseUrl, const QString &token);
    void setHostLastDisplay(const QString &baseUrl, const QString &displayId);
    void removeHost(const QString &id);

    static QString normalizeHostUrl(const QString &rawInput, QString *extractedToken = nullptr);

    void load();
    void save() const;

signals:
    void hostsChanged();
    void settingsChanged();

private:
    QString m_storagePath;
    QString m_clientId;
    StreamSettings m_settings;
    QList<HostEntry> m_hosts;
};
