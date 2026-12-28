#pragma once

#include "input/TailRemoteProtocol.h"
#include <QObject>
#include <QString>
#include <QStringList>

class TailRemoteApi;

class ClipboardFileSync : public QObject {
    Q_OBJECT

public:
    explicit ClipboardFileSync(TailRemoteApi *api, QObject *parent = nullptr);

    void setActiveSession(const QString &baseUrl, bool autoSyncEnabled);
    void clearSession();
    void setAutoSyncEnabled(bool enabled) { m_autoSyncEnabled = enabled; }

    // Triggered when remote sends opcode 18 (clipboard-text) or 19 (clipboard-file)
    void handleRemoteClipboardText(const QString &inlineText, bool fetchViaHttp);
    void handleRemoteClipboardFiles(const QList<TailRemoteProtocol::ClipboardFileItem> &files);

    // Explicitly push local OS clipboard to remote host
    void pushLocalClipboardNow();

    // Upload dropped local files to remote host (destination: "downloads", "desktop", "clipboard")
    void uploadDroppedFiles(const QStringList &localPaths, const QString &destination);

    // Download remote clipboard files to ~/Downloads
    void downloadPendingRemoteFiles();

signals:
    void toastNotification(const QString &message, bool actionableDownload);
    void transferProgress(const QString &fileName, int percent);

private slots:
    void onLocalClipboardChanged();

private:
    void applyTextToLocalClipboard(const QString &text);
    static QString computeTextSignature(const QString &text);

    TailRemoteApi *m_api = nullptr;
    QString m_baseUrl;
    bool m_autoSyncEnabled = true;
    bool m_ignoringLocalChange = false;
    QString m_lastSyncedSignature;
    QList<TailRemoteProtocol::ClipboardFileItem> m_pendingRemoteFiles;
};
