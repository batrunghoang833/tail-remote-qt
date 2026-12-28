#pragma once

#include <QObject>

class HostStore;
class TailRemoteApi;

class TailscaleDiscovery : public QObject {
    Q_OBJECT

public:
    explicit TailscaleDiscovery(HostStore *store, TailRemoteApi *api, QObject *parent = nullptr);

    void refreshAll();
    bool isScanning() const { return m_pendingProbes > 0 || m_tailscaleRunning; }

signals:
    void scanStateChanged(bool scanning);
    void discoverySummary(const QString &message);

private:
    void parseTailscaleJson(const QByteArray &jsonBytes);
    void probeCandidateUrls(const QString &hostName, const QString &dnsName, const QString &tsIp,
                            const QString &osName, bool online, const QStringList &candidateUrls, int index = 0);
    void probeExistingHosts();
    void adjustPending(int delta);

    HostStore *m_store = nullptr;
    TailRemoteApi *m_api = nullptr;
    bool m_tailscaleRunning = false;
    int m_pendingProbes = 0;
};
