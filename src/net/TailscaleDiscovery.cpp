#include "net/TailscaleDiscovery.h"
#include "diag/DiagnosticLogger.h"
#include "net/HostStore.h"
#include "net/TailRemoteApi.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>

TailscaleDiscovery::TailscaleDiscovery(HostStore *store, TailRemoteApi *api, QObject *parent)
    : QObject(parent)
    , m_store(store)
    , m_api(api) {}

void TailscaleDiscovery::adjustPending(int delta) {
    const bool wasScanning = isScanning();
    m_pendingProbes = qMax(0, m_pendingProbes + delta);
    if (wasScanning != isScanning()) {
        emit scanStateChanged(isScanning());
    }
}

void TailscaleDiscovery::refreshAll() {
    probeExistingHosts();

    if (m_tailscaleRunning) {
        return;
    }

    auto *proc = new QProcess(this);
    m_tailscaleRunning = true;
    emit scanStateChanged(true);

    connect(proc, &QProcess::finished, this, [this, proc](int exitCode, QProcess::ExitStatus status) {
        proc->deleteLater();
        m_tailscaleRunning = false;
        if (status == QProcess::NormalExit && exitCode == 0) {
            parseTailscaleJson(proc->readAllStandardOutput());
        } else {
            const QString stdErr = QString::fromUtf8(proc->readAllStandardError()).trimmed();
            TR_LOG_WARN(QStringLiteral("DISCOVER"),
                        QStringLiteral("tailscale status --json exited with code %1: %2").arg(exitCode).arg(stdErr));
            emit discoverySummary(QStringLiteral("Tailscale CLI unavailable or offline — manual LAN/URL hosts active."));
        }
        emit scanStateChanged(isScanning());
    });

    connect(proc, &QProcess::errorOccurred, this, [this, proc](QProcess::ProcessError err) {
        TR_LOG_WARN(QStringLiteral("DISCOVER"),
                    QStringLiteral("Failed to invoke tailscale CLI (QProcess error %1)").arg(static_cast<int>(err)));
        proc->deleteLater();
        m_tailscaleRunning = false;
        emit scanStateChanged(isScanning());
    });

    QString tsExe = QStringLiteral("tailscale");
#if defined(Q_OS_WIN)
    const QString winDefault = QStringLiteral("C:/Program Files/Tailscale/tailscale.exe");
    if (QFileInfo::exists(winDefault)) {
        tsExe = winDefault;
    }
#endif
    proc->start(tsExe, {QStringLiteral("status"), QStringLiteral("--json")});
}

void TailscaleDiscovery::probeExistingHosts() {
    const QList<HostEntry> snapshot = m_store->hosts();
    for (const HostEntry &h : snapshot) {
        if (h.baseUrl.isEmpty()) {
            continue;
        }
        const QString baseUrl = h.baseUrl;
        adjustPending(1);
        m_api->fetchStatus(baseUrl, 2200, [this, baseUrl](bool ok, const HostStatusInfo &status, const ApiError &err) {
            if (ok && !status.sameDevice) {
                m_store->updateHostRuntimeStatus(baseUrl, status.name, status.platform, true, true, status.connections);
            } else if (err.authRequired) {
                m_store->updateHostRuntimeStatus(baseUrl, QString(), QString(), true, true, 0);
            } else {
                m_store->updateHostRuntimeStatus(baseUrl, QString(), QString(), false, false, 0);
            }
            adjustPending(-1);
        });
    }
}

void TailscaleDiscovery::parseTailscaleJson(const QByteArray &jsonBytes) {
    const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes);
    if (!doc.isObject()) {
        return;
    }

    const QJsonObject peers = doc.object().value(QStringLiteral("Peer")).toObject();
    int peerCount = 0;

    for (auto it = peers.begin(); it != peers.end(); ++it) {
        const QJsonObject p = it.value().toObject();
        // Skip Mullvad exit nodes
        bool isExitNode = false;
        for (const QJsonValue &tag : p.value(QStringLiteral("Tags")).toArray()) {
            if (tag.toString().contains(QLatin1String("mullvad-exit-node"))) {
                isExitNode = true;
                break;
            }
        }
        if (isExitNode) {
            continue;
        }

        const QString hostName = p.value(QStringLiteral("HostName")).toString();
        QString dnsName = p.value(QStringLiteral("DNSName")).toString();
        while (dnsName.endsWith(QLatin1Char('.'))) {
            dnsName.chop(1);
        }
        const QString osName = p.value(QStringLiteral("OS")).toString().toLower();
        const bool online = p.value(QStringLiteral("Online")).toBool(false);

        QString ipv4;
        for (const QJsonValue &ipVal : p.value(QStringLiteral("TailscaleIPs")).toArray()) {
            const QString ip = ipVal.toString();
            if (ip.contains(QLatin1Char('.'))) {
                ipv4 = ip;
                break;
            }
        }

        QStringList candidates;
        if (!dnsName.isEmpty()) {
            candidates << QStringLiteral("https://%1:7443").arg(dnsName)
                       << QStringLiteral("https://%1").arg(dnsName);
        }
        if (!ipv4.isEmpty()) {
            candidates << QStringLiteral("http://%1:7442").arg(ipv4)
                       << QStringLiteral("https://%1:7443").arg(ipv4);
        }
        if (candidates.isEmpty()) {
            continue;
        }

        ++peerCount;
        if (!online) {
            HostEntry offlineEntry;
            offlineEntry.name = hostName.isEmpty() ? dnsName : hostName;
            offlineEntry.baseUrl = candidates.first();
            offlineEntry.tailscaleDns = dnsName;
            offlineEntry.tailscaleIp = ipv4;
            offlineEntry.platform = osName;
            offlineEntry.online = false;
            offlineEntry.tailRemoteReady = false;
            m_store->upsertDiscoveredHost(offlineEntry);
            continue;
        }

        probeCandidateUrls(hostName, dnsName, ipv4, osName, online, candidates, 0);
    }

    emit discoverySummary(QStringLiteral("Scanned %1 Tailscale peer(s)").arg(peerCount));
}

void TailscaleDiscovery::probeCandidateUrls(const QString &hostName, const QString &dnsName, const QString &tsIp,
                                            const QString &osName, bool online,
                                            const QStringList &candidateUrls, int index) {
    if (index >= candidateUrls.size()) {
        return;
    }

    const QString url = candidateUrls.at(index);
    adjustPending(1);
    m_api->fetchStatus(url, 1500, [this, hostName, dnsName, tsIp, osName, online, candidateUrls, index, url]
                                  (bool ok, const HostStatusInfo &status, const ApiError &err) {
        adjustPending(-1);
        if ((ok && !status.sameDevice) || err.authRequired) {
            HostEntry entry;
            entry.name = (!status.name.isEmpty()) ? status.name : (hostName.isEmpty() ? dnsName : hostName);
            entry.baseUrl = url;
            entry.tailscaleDns = dnsName;
            entry.tailscaleIp = tsIp;
            entry.platform = status.platform.isEmpty() ? osName : status.platform;
            entry.online = true;
            entry.tailRemoteReady = true;
            entry.activeConnections = status.connections;
            m_store->upsertDiscoveredHost(entry);
            return;
        }
        if (ok && status.sameDevice) {
            return; // Do not list local machine itself
        }
        probeCandidateUrls(hostName, dnsName, tsIp, osName, online, candidateUrls, index + 1);
    });
}
