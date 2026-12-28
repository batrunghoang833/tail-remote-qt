#include "net/ClipboardFileSync.h"
#include "net/TailRemoteApi.h"

#include <QClipboard>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMimeData>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <memory>

ClipboardFileSync::ClipboardFileSync(TailRemoteApi *api, QObject *parent)
    : QObject(parent)
    , m_api(api) {
    if (QClipboard *cb = QGuiApplication::clipboard()) {
        connect(cb, &QClipboard::dataChanged, this, &ClipboardFileSync::onLocalClipboardChanged);
    }
}

void ClipboardFileSync::setActiveSession(const QString &baseUrl, bool autoSyncEnabled) {
    m_baseUrl = baseUrl;
    m_autoSyncEnabled = autoSyncEnabled;
    m_pendingRemoteFiles.clear();
    if (QClipboard *cb = QGuiApplication::clipboard()) {
        m_lastSyncedSignature = computeTextSignature(cb->text());
    }
}

void ClipboardFileSync::clearSession() {
    m_baseUrl.clear();
    m_pendingRemoteFiles.clear();
}

QString ClipboardFileSync::computeTextSignature(const QString &text) {
    if (text.isEmpty()) {
        return QString();
    }
    const QByteArray hash = QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256).toHex();
    return QStringLiteral("%1:%2").arg(text.size()).arg(QString::fromLatin1(hash));
}

void ClipboardFileSync::applyTextToLocalClipboard(const QString &text) {
    if (text.isEmpty()) {
        return;
    }
    const QString sig = computeTextSignature(text);
    if (sig == m_lastSyncedSignature) {
        return;
    }
    m_lastSyncedSignature = sig;
    if (QClipboard *cb = QGuiApplication::clipboard()) {
        m_ignoringLocalChange = true;
        cb->setText(text);
        m_ignoringLocalChange = false;
    }
}

void ClipboardFileSync::handleRemoteClipboardText(const QString &inlineText, bool fetchViaHttp) {
    if (!m_autoSyncEnabled || m_baseUrl.isEmpty()) {
        return;
    }
    if (!fetchViaHttp) {
        applyTextToLocalClipboard(inlineText);
        return;
    }
    const QString url = m_baseUrl;
    m_api->getClipboard(url, [this, url](bool ok, const QString &text, const ApiError &) {
        if (ok && url == m_baseUrl) {
            applyTextToLocalClipboard(text);
        }
    });
}

void ClipboardFileSync::handleRemoteClipboardFiles(const QList<TailRemoteProtocol::ClipboardFileItem> &files) {
    if (files.isEmpty() || m_baseUrl.isEmpty()) {
        return;
    }
    m_pendingRemoteFiles = files;
    if (files.size() == 1) {
        emit toastNotification(
            QStringLiteral("Remote copied \"%1\" — click Download or press Ctrl+Alt+Shift+F").arg(files.first().name),
            true);
    } else {
        emit toastNotification(
            QStringLiteral("Remote copied %1 files — click Download or press Ctrl+Alt+Shift+F").arg(files.size()),
            true);
    }
}

void ClipboardFileSync::downloadPendingRemoteFiles() {
    if (m_pendingRemoteFiles.isEmpty() || m_baseUrl.isEmpty()) {
        return;
    }
    QString downloadsDir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (downloadsDir.isEmpty()) {
        downloadsDir = QDir::homePath() + QStringLiteral("/Downloads");
    }

    const QList<TailRemoteProtocol::ClipboardFileItem> items = m_pendingRemoteFiles;
    m_pendingRemoteFiles.clear();

    for (const auto &item : items) {
        const QString cleanName = QFileInfo(item.name).fileName();
        if (cleanName.isEmpty()) {
            continue;
        }
        const QString targetPath = downloadsDir + QLatin1Char('/') + cleanName;
        m_api->downloadFile(m_baseUrl, item.token, targetPath,
                            [this, cleanName](bool ok, const QString &savedPath, const ApiError &err) {
                                if (ok) {
                                    emit toastNotification(QStringLiteral("Saved to %1").arg(savedPath), false);
                                } else {
                                    emit toastNotification(QStringLiteral("Download failed (%1): %2").arg(cleanName, err.message), false);
                                }
                            });
    }
}

void ClipboardFileSync::onLocalClipboardChanged() {
    if (m_ignoringLocalChange || !m_autoSyncEnabled || m_baseUrl.isEmpty()) {
        return;
    }
    pushLocalClipboardNow();
}

void ClipboardFileSync::pushLocalClipboardNow() {
    if (m_baseUrl.isEmpty()) {
        return;
    }
    QClipboard *cb = QGuiApplication::clipboard();
    if (!cb) {
        return;
    }
    const QMimeData *mime = cb->mimeData();
    if (!mime) {
        return;
    }

    if (mime->hasText()) {
        const QString text = mime->text();
        if (text.isEmpty()) {
            return;
        }
        const QString sig = computeTextSignature(text);
        if (sig == m_lastSyncedSignature) {
            return;
        }
        m_lastSyncedSignature = sig;
        const QString html = mime->hasHtml() ? mime->html() : QString();
        m_api->setClipboardText(m_baseUrl, text, html);
    }
}

void ClipboardFileSync::uploadDroppedFiles(const QStringList &localPaths, const QString &destination) {
    if (m_baseUrl.isEmpty() || localPaths.isEmpty()) {
        return;
    }

    const QString transferId = QStringLiteral("tr-%1").arg(QDateTime::currentMSecsSinceEpoch(), 0, 36);
    auto uploadedRemotePaths = std::make_shared<QStringList>();
    auto remaining = std::make_shared<int>(0);

    QStringList validFiles;
    for (const QString &p : localPaths) {
        QFileInfo fi(p);
        if (fi.exists() && fi.isFile()) {
            validFiles.append(fi.absoluteFilePath());
        }
    }
    if (validFiles.isEmpty()) {
        return;
    }

    *remaining = validFiles.size();
    const QString baseUrl = m_baseUrl;

    for (const QString &filePath : validFiles) {
        const QString fileName = QFileInfo(filePath).fileName();
        m_api->uploadFile(
            baseUrl,
            filePath,
            destination,
            transferId,
            [this, fileName](qint64 sent, qint64 total) {
                if (total > 0) {
                    emit transferProgress(fileName, static_cast<int>((sent * 100) / total));
                }
            },
            [this, baseUrl, destination, fileName, uploadedRemotePaths, remaining]
            (bool ok, const QString &remotePath, const ApiError &err) {
                if (ok && !remotePath.isEmpty()) {
                    uploadedRemotePaths->append(remotePath);
                } else if (!ok) {
                    emit toastNotification(QStringLiteral("Upload failed (%1): %2").arg(fileName, err.message), false);
                }

                *remaining -= 1;
                if (*remaining == 0 && !uploadedRemotePaths->isEmpty()) {
                    if (destination == QLatin1String("clipboard")) {
                        m_api->setClipboardFiles(baseUrl, *uploadedRemotePaths,
                                                 [this, count = uploadedRemotePaths->size()](bool clipOk, const ApiError &) {
                                                     if (clipOk) {
                                                         emit toastNotification(
                                                             QStringLiteral("Uploaded %1 file(s) to remote clipboard").arg(count), false);
                                                     }
                                                 });
                    } else {
                        emit toastNotification(
                            QStringLiteral("Uploaded %1 file(s) to remote %2").arg(uploadedRemotePaths->size()).arg(destination),
                            false);
                    }
                }
            });
    }
}
