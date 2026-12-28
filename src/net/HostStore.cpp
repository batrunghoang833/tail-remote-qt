#include "net/HostStore.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

QJsonObject StreamSettings::toJson() const {
    return QJsonObject{
        {QStringLiteral("codec"), codec},
        {QStringLiteral("fps"), fps},
        {QStringLiteral("bitrateMode"), bitrateMode},
        {QStringLiteral("customBitrateMbps"), customBitrateMbps},
        {QStringLiteral("scaleMode"), scaleMode},
        {QStringLiteral("windowMode"), windowMode},
        {QStringLiteral("audioEnabled"), audioEnabled},
        {QStringLiteral("hdrEnabled"), hdrEnabled},
        {QStringLiteral("autoGrabKeyboard"), autoGrabKeyboard},
        {QStringLiteral("confineCursor"), confineCursor},
        {QStringLiteral("swapCtrlSuper"), swapCtrlSuper},
        {QStringLiteral("autoClipboardSync"), autoClipboardSync},
        {QStringLiteral("showStatsHud"), showStatsHud},
        {QStringLiteral("allowSelfSignedTls"), allowSelfSignedTls},
    };
}

StreamSettings StreamSettings::fromJson(const QJsonObject &obj) {
    StreamSettings s;
    s.codec = obj.value(QStringLiteral("codec")).toString(s.codec);
    s.fps = qBound(15, obj.value(QStringLiteral("fps")).toInt(s.fps), 240);
    s.bitrateMode = obj.value(QStringLiteral("bitrateMode")).toString(s.bitrateMode);
    s.customBitrateMbps = qBound(1, obj.value(QStringLiteral("customBitrateMbps")).toInt(s.customBitrateMbps), 150);
    s.scaleMode = obj.value(QStringLiteral("scaleMode")).toString(s.scaleMode);
    s.windowMode = obj.value(QStringLiteral("windowMode")).toString(s.windowMode);
    s.audioEnabled = obj.value(QStringLiteral("audioEnabled")).toBool(s.audioEnabled);
    s.hdrEnabled = obj.value(QStringLiteral("hdrEnabled")).toBool(s.hdrEnabled);
    s.autoGrabKeyboard = obj.value(QStringLiteral("autoGrabKeyboard")).toBool(s.autoGrabKeyboard);
    s.confineCursor = obj.value(QStringLiteral("confineCursor")).toBool(s.confineCursor);
    s.swapCtrlSuper = obj.value(QStringLiteral("swapCtrlSuper")).toBool(s.swapCtrlSuper);
    s.autoClipboardSync = obj.value(QStringLiteral("autoClipboardSync")).toBool(s.autoClipboardSync);
    s.showStatsHud = obj.value(QStringLiteral("showStatsHud")).toBool(s.showStatsHud);
    s.allowSelfSignedTls = obj.value(QStringLiteral("allowSelfSignedTls")).toBool(s.allowSelfSignedTls);
    return s;
}

QJsonObject HostEntry::toJson() const {
    return QJsonObject{
        {QStringLiteral("id"), id},
        {QStringLiteral("name"), name},
        {QStringLiteral("baseUrl"), baseUrl},
        {QStringLiteral("tailscaleDns"), tailscaleDns},
        {QStringLiteral("tailscaleIp"), tailscaleIp},
        {QStringLiteral("platform"), platform},
        {QStringLiteral("macAddress"), macAddress},
        {QStringLiteral("broadcastIp"), broadcastIp},
        {QStringLiteral("savedToken"), savedToken},
        {QStringLiteral("lastDisplayId"), lastDisplayId},
        {QStringLiteral("isManual"), isManual},
    };
}

HostEntry HostEntry::fromJson(const QJsonObject &obj) {
    HostEntry h;
    h.id = obj.value(QStringLiteral("id")).toString();
    h.name = obj.value(QStringLiteral("name")).toString();
    h.baseUrl = obj.value(QStringLiteral("baseUrl")).toString();
    h.tailscaleDns = obj.value(QStringLiteral("tailscaleDns")).toString();
    h.tailscaleIp = obj.value(QStringLiteral("tailscaleIp")).toString();
    h.platform = obj.value(QStringLiteral("platform")).toString();
    h.macAddress = obj.value(QStringLiteral("macAddress")).toString();
    h.broadcastIp = obj.value(QStringLiteral("broadcastIp")).toString();
    h.savedToken = obj.value(QStringLiteral("savedToken")).toString();
    h.lastDisplayId = obj.value(QStringLiteral("lastDisplayId")).toString();
    h.isManual = obj.value(QStringLiteral("isManual")).toBool(true);
    return h;
}

QString HostStore::configDirPath() {
    QString base = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    if (base.isEmpty()) {
        base = QDir::homePath() + QStringLiteral("/.config/tailremote-qt");
    }
    QDir().mkpath(base);
    return base;
}

HostStore::HostStore(QObject *parent)
    : QObject(parent)
    , m_storagePath(configDirPath() + QStringLiteral("/config.json")) {
    load();
    if (m_clientId.isEmpty()) {
        m_clientId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        save();
    }
}

QString HostStore::normalizeHostUrl(const QString &rawInput, QString *extractedToken) {
    QString s = rawInput.trimmed();
    if (s.isEmpty()) {
        return QString();
    }

    if (!s.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) &&
        !s.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        // Default to http://<ip>:7442 for raw IPv4/localhost, and https://<host>:7443 for Tailscale DNS
        static const QRegularExpression kIpv4OrLocal(
            QStringLiteral("^(localhost|127\\.\\d+\\.\\d+\\.\\d+|\\d+\\.\\d+\\.\\d+\\.\\d+)(:\\d+)?(/.*)?$"),
            QRegularExpression::CaseInsensitiveOption);
        const auto m = kIpv4OrLocal.match(s);
        if (m.hasMatch()) {
            const bool hasPort = !m.captured(2).isEmpty();
            s = QStringLiteral("http://") + (hasPort ? s : (m.captured(1) + QStringLiteral(":7442") + m.captured(3)));
        } else {
            const int slashIdx = s.indexOf(QLatin1Char('/'));
            const QString hostPart = slashIdx >= 0 ? s.left(slashIdx) : s;
            const QString pathPart = slashIdx >= 0 ? s.mid(slashIdx) : QString();
            const bool hasPort = hostPart.contains(QLatin1Char(':'));
            s = QStringLiteral("https://") + hostPart + (hasPort ? QString() : QStringLiteral(":7443")) + pathPart;
        }
    }

    QUrl url(s);
    if (!url.isValid() || url.host().isEmpty()) {
        return QString();
    }

    QUrlQuery query(url);
    if (query.hasQueryItem(QStringLiteral("token"))) {
        if (extractedToken) {
            *extractedToken = query.queryItemValue(QStringLiteral("token")).trimmed();
        }
    }

    QUrl clean;
    clean.setScheme(url.scheme().toLower());
    clean.setHost(url.host().toLower());
    if (url.port() > 0) {
        clean.setPort(url.port());
    }
    return clean.toString(QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment);
}

void HostStore::setSettings(const StreamSettings &settings) {
    m_settings = settings;
    save();
    emit settingsChanged();
}

HostEntry *HostStore::findHostById(const QString &id) {
    for (HostEntry &h : m_hosts) {
        if (h.id == id) {
            return &h;
        }
    }
    return nullptr;
}

HostEntry *HostStore::findHostByUrl(const QString &baseUrl) {
    const QString norm = normalizeHostUrl(baseUrl);
    for (HostEntry &h : m_hosts) {
        if (h.baseUrl.compare(norm, Qt::CaseInsensitive) == 0) {
            return &h;
        }
    }
    return nullptr;
}

HostEntry HostStore::upsertManualHost(const QString &rawUrlOrHost, const QString &customName) {
    QString token;
    const QString normUrl = normalizeHostUrl(rawUrlOrHost, &token);
    if (normUrl.isEmpty()) {
        return HostEntry{};
    }

    if (HostEntry *existing = findHostByUrl(normUrl)) {
        existing->isManual = true;
        if (!customName.trimmed().isEmpty()) {
            existing->name = customName.trimmed();
        }
        if (!token.isEmpty()) {
            existing->savedToken = token;
        }
        save();
        emit hostsChanged();
        return *existing;
    }

    HostEntry entry;
    entry.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    entry.baseUrl = normUrl;
    entry.name = customName.trimmed().isEmpty() ? QUrl(normUrl).host() : customName.trimmed();
    entry.savedToken = token;
    entry.isManual = true;
    m_hosts.append(entry);
    save();
    emit hostsChanged();
    return entry;
}

void HostStore::upsertDiscoveredHost(const HostEntry &discovered) {
    if (discovered.baseUrl.isEmpty()) {
        return;
    }
    if (HostEntry *existing = findHostByUrl(discovered.baseUrl)) {
        if (existing->name.isEmpty() || existing->name == QUrl(existing->baseUrl).host()) {
            if (!discovered.name.isEmpty()) {
                existing->name = discovered.name;
            }
        }
        if (!discovered.tailscaleDns.isEmpty()) {
            existing->tailscaleDns = discovered.tailscaleDns;
        }
        if (!discovered.tailscaleIp.isEmpty()) {
            existing->tailscaleIp = discovered.tailscaleIp;
        }
        if (!discovered.platform.isEmpty()) {
            existing->platform = discovered.platform;
        }
        if (!discovered.macAddress.isEmpty()) {
            existing->macAddress = discovered.macAddress;
        }
        existing->online = discovered.online;
        existing->tailRemoteReady = discovered.tailRemoteReady;
        existing->activeConnections = discovered.activeConnections;
        emit hostsChanged();
        return;
    }

    // Also avoid duplicate entries if same Tailscale IP or DNS already exists
    for (HostEntry &h : m_hosts) {
        if ((!discovered.tailscaleDns.isEmpty() && h.tailscaleDns.compare(discovered.tailscaleDns, Qt::CaseInsensitive) == 0) ||
            (!discovered.tailscaleIp.isEmpty() && h.tailscaleIp == discovered.tailscaleIp)) {
            if (discovered.tailRemoteReady && !h.tailRemoteReady) {
                h.baseUrl = discovered.baseUrl;
            }
            if (!discovered.platform.isEmpty()) {
                h.platform = discovered.platform;
            }
            h.online = discovered.online;
            h.tailRemoteReady = h.tailRemoteReady || discovered.tailRemoteReady;
            h.activeConnections = discovered.activeConnections;
            emit hostsChanged();
            return;
        }
    }

    HostEntry entry = discovered;
    if (entry.id.isEmpty()) {
        entry.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    }
    entry.isManual = false;
    m_hosts.append(entry);
    emit hostsChanged();
}

void HostStore::updateHostRuntimeStatus(const QString &baseUrl, const QString &name, const QString &platform,
                                        bool online, bool ready, int connections) {
    if (HostEntry *h = findHostByUrl(baseUrl)) {
        bool persistNeeded = false;
        if (!name.isEmpty() && h->name != name) {
            h->name = name;
            persistNeeded = h->isManual;
        }
        if (!platform.isEmpty() && h->platform != platform) {
            h->platform = platform;
            persistNeeded = h->isManual;
        }
        h->online = online;
        h->tailRemoteReady = ready;
        h->activeConnections = connections;
        if (persistNeeded) {
            save();
        }
        emit hostsChanged();
    }
}

void HostStore::setHostSavedToken(const QString &baseUrl, const QString &token) {
    if (HostEntry *h = findHostByUrl(baseUrl)) {
        h->savedToken = token;
        h->isManual = true;
        save();
        emit hostsChanged();
    }
}

void HostStore::setHostLastDisplay(const QString &baseUrl, const QString &displayId) {
    if (HostEntry *h = findHostByUrl(baseUrl)) {
        if (h->lastDisplayId != displayId) {
            h->lastDisplayId = displayId;
            if (h->isManual) {
                save();
            }
        }
    }
}

void HostStore::removeHost(const QString &id) {
    for (int i = 0; i < m_hosts.size(); ++i) {
        if (m_hosts[i].id == id) {
            m_hosts.removeAt(i);
            save();
            emit hostsChanged();
            return;
        }
    }
}

void HostStore::load() {
    QFile file(m_storagePath);
    if (!file.exists() || !file.open(QIODevice::ReadOnly)) {
        return;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject()) {
        return;
    }
    const QJsonObject root = doc.object();
    m_clientId = root.value(QStringLiteral("clientId")).toString();
    m_settings = StreamSettings::fromJson(root.value(QStringLiteral("settings")).toObject());

    m_hosts.clear();
    const QJsonArray arr = root.value(QStringLiteral("hosts")).toArray();
    for (const QJsonValue &v : arr) {
        if (v.isObject()) {
            const HostEntry h = HostEntry::fromJson(v.toObject());
            if (!h.baseUrl.isEmpty()) {
                m_hosts.append(h);
            }
        }
    }
}

void HostStore::save() const {
    QJsonArray arr;
    for (const HostEntry &h : m_hosts) {
        if (h.isManual || !h.savedToken.isEmpty() || !h.lastDisplayId.isEmpty()) {
            arr.append(h.toJson());
        }
    }

    QJsonObject root{
        {QStringLiteral("clientId"), m_clientId},
        {QStringLiteral("settings"), m_settings.toJson()},
        {QStringLiteral("hosts"), arr},
    };

    QFile file(m_storagePath);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    }
}
