#include "net/TailRemoteApi.h"
#include "diag/DiagnosticLogger.h"
#include "net/PersistentCookieJar.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSslConfiguration>
#include <QSslError>
#include <QUdpSocket>
#include <QUrl>

RemoteDisplayInfo RemoteDisplayInfo::fromJson(const QJsonObject &obj) {
    RemoteDisplayInfo d;
    d.id = obj.value(QStringLiteral("id")).toVariant().toString();
    d.name = obj.value(QStringLiteral("name")).toString(QStringLiteral("Display"));
    d.width = obj.value(QStringLiteral("width")).toInt(1920);
    d.height = obj.value(QStringLiteral("height")).toInt(1080);
    d.pixelWidth = obj.value(QStringLiteral("pixelWidth")).toInt(d.width);
    d.pixelHeight = obj.value(QStringLiteral("pixelHeight")).toInt(d.height);
    d.refreshRate = obj.value(QStringLiteral("refreshRate")).toInt(60);
    d.primary = obj.value(QStringLiteral("primary")).toBool(false);
    d.isVirtual = obj.value(QStringLiteral("isVirtual")).toBool(false);
    d.canRestore = obj.value(QStringLiteral("canRestore")).toBool(false);
    d.hdr = obj.value(QStringLiteral("hdr")).toBool(false);
    d.cursorBaked = obj.value(QStringLiteral("cursorBaked")).toBool(false);
    return d;
}

HostStatusInfo HostStatusInfo::fromJson(const QJsonObject &obj) {
    HostStatusInfo s;
    s.name = obj.value(QStringLiteral("name")).toString();
    s.platform = obj.value(QStringLiteral("platform")).toString();
    s.version = obj.value(QStringLiteral("version")).toString();
    if (s.version.isEmpty()) {
        s.version = obj.value(QStringLiteral("update")).toObject().value(QStringLiteral("current")).toString();
    }
    for (const QJsonValue &c : obj.value(QStringLiteral("codecs")).toArray()) {
        s.codecs.append(c.toString());
    }
    for (const QJsonValue &d : obj.value(QStringLiteral("displays")).toArray()) {
        if (d.isObject()) {
            s.displays.append(RemoteDisplayInfo::fromJson(d.toObject()));
        }
    }
    for (const QJsonValue &w : obj.value(QStringLiteral("wakeablePeers")).toArray()) {
        if (w.isObject()) {
            const QJsonObject wo = w.toObject();
            WakeablePeerInfo peer;
            peer.name = wo.value(QStringLiteral("name")).toString();
            peer.mac = wo.value(QStringLiteral("mac")).toString();
            peer.broadcast = wo.value(QStringLiteral("broadcast")).toString();
            peer.lastSeen = wo.value(QStringLiteral("lastSeen")).toString();
            if (!peer.mac.isEmpty()) {
                s.wakeablePeers.append(peer);
            }
        }
    }
    s.sessionLocked = obj.value(QStringLiteral("sessionLocked")).toBool(false);
    s.canUnlock = obj.value(QStringLiteral("canUnlock")).toBool(false);
    s.sameDevice = obj.value(QStringLiteral("sameDevice")).toBool(false);
    if (obj.contains(QStringLiteral("screenRecording"))) {
        s.screenRecording = obj.value(QStringLiteral("screenRecording")).toBool(true);
    }
    if (obj.contains(QStringLiteral("virtualDisplays"))) {
        s.virtualDisplays = obj.value(QStringLiteral("virtualDisplays")).toBool(true);
    }
    if (obj.contains(QStringLiteral("displayModes"))) {
        s.displayModes = obj.value(QStringLiteral("displayModes")).toBool(true);
    }
    s.connections = obj.value(QStringLiteral("connections")).toInt(0);
    s.lastSessionErrorCode = obj.value(QStringLiteral("lastSessionErrorCode")).toString();
    s.lastSessionError = obj.value(QStringLiteral("lastSessionError")).toString();
    return s;
}

TailRemoteApi::TailRemoteApi(PersistentCookieJar *cookieJar, QObject *parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this))
    , m_localKey(readLocalTailRemoteKey()) {
    if (cookieJar) {
        cookieJar->setParent(nullptr);
        m_nam->setCookieJar(cookieJar);
        cookieJar->setParent(this);
    }

    connect(m_nam, &QNetworkAccessManager::sslErrors, this, [this](QNetworkReply *reply, const QList<QSslError> &errors) {
        QStringList errStrs;
        for (const QSslError &e : errors) {
            errStrs << e.errorString();
        }
        const QString urlStr = reply ? reply->url().toString() : QStringLiteral("unknown");
        if (m_allowSelfSignedTls && reply) {
            TR_LOG_WARN(QStringLiteral("TLS"),
                        QStringLiteral("Allowed self-signed/TLS cert on %1 (%2)").arg(urlStr, errStrs.join(QStringLiteral("; "))));
            reply->ignoreSslErrors();
        } else {
            TR_LOG_ERROR(QStringLiteral("TLS"),
                         QStringLiteral("Blocked TLS error on %1 (%2)").arg(urlStr, errStrs.join(QStringLiteral("; "))));
        }
    });
}

QString TailRemoteApi::readLocalTailRemoteKey() {
    QStringList candidates;
    QString cfgBase = qEnvironmentVariable("XDG_CONFIG_HOME");
    if (cfgBase.isEmpty()) {
        cfgBase = QDir::homePath() + QStringLiteral("/.config");
    }
    candidates << (cfgBase + QStringLiteral("/tailremote/local.key"));
#if defined(Q_OS_WIN)
    const QString localApp = qEnvironmentVariable("LOCALAPPDATA");
    const QString roamingApp = qEnvironmentVariable("APPDATA");
    if (!localApp.isEmpty()) candidates << (localApp + QStringLiteral("/TailRemote/local.key"));
    if (!roamingApp.isEmpty()) candidates << (roamingApp + QStringLiteral("/TailRemote/local.key"));
#endif

    static const QRegularExpression kHex64(QStringLiteral("^[0-9a-f]{64}$"));
    for (const QString &path : candidates) {
        QFile keyFile(path);
        if (!keyFile.exists() || !keyFile.symLinkTarget().isEmpty() || !keyFile.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QString candidate = QString::fromUtf8(keyFile.readAll()).trimmed();
        if (kHex64.match(candidate).hasMatch()) {
            return candidate;
        }
    }
    return QString();
}

QNetworkRequest TailRemoteApi::makeRequest(const QString &baseUrl, const QString &path, int timeoutMs) const {
    QUrl url(baseUrl + path);
    QNetworkRequest req(url);
    req.setTransferTimeout(timeoutMs);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("TailRemote-Qt/1.0"));
    req.setRawHeader("Cache-Control", "no-store");

    if (m_allowSelfSignedTls && url.scheme().compare(QLatin1String("https"), Qt::CaseInsensitive) == 0) {
        QSslConfiguration sslCfg = QSslConfiguration::defaultConfiguration();
        sslCfg.setPeerVerifyMode(QSslSocket::VerifyNone);
        req.setSslConfiguration(sslCfg);
    }

    const QString host = url.host().toLower();
    if (!m_localKey.isEmpty() && (host == QLatin1String("127.0.0.1") || host == QLatin1String("localhost"))) {
        req.setRawHeader("X-TailRemote-Local", m_localKey.toUtf8());
    }
    return req;
}

void TailRemoteApi::requestJson(const QString &method, const QString &baseUrl, const QString &path,
                                const QJsonObject *body, int timeoutMs, JsonCallback cb) {
    QNetworkRequest req = makeRequest(baseUrl, path, timeoutMs);
    QByteArray payload;
    if (body) {
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        payload = QJsonDocument(*body).toJson(QJsonDocument::Compact);
    }

    QElapsedTimer timer;
    timer.start();

    QNetworkReply *reply = nullptr;
    if (method == QLatin1String("GET")) {
        reply = m_nam->get(req);
    } else if (method == QLatin1String("POST")) {
        reply = m_nam->post(req, payload);
    } else if (method == QLatin1String("DELETE")) {
        reply = m_nam->deleteResource(req);
    } else {
        reply = m_nam->sendCustomRequest(req, method.toUtf8(), payload);
    }

    connect(reply, &QNetworkReply::finished, this, [reply, method, baseUrl, path, timeoutMs, timer, cb]() {
        reply->deleteLater();
        const qint64 elapsedMs = timer.elapsed();
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray raw = reply->readAll();

        QJsonParseError parseErr{};
        QJsonObject obj;
        if (!raw.trimmed().isEmpty()) {
            const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseErr);
            if (doc.isObject()) {
                obj = doc.object();
            }
        }

        if (reply->error() == QNetworkReply::NoError && httpStatus >= 200 && httpStatus < 300) {
            // Avoid spamming 2s stats polling, log all other API calls
            if (!path.endsWith(QLatin1String("/stats"))) {
                TR_LOG_INFO(QStringLiteral("NET"),
                            QStringLiteral("%1 %2%3 -> HTTP %4 (%5 ms)")
                                .arg(method, baseUrl, path)
                                .arg(httpStatus)
                                .arg(elapsedMs));
            }
            if (cb) {
                cb(true, obj, ApiError{});
            }
            return;
        }

        ApiError err;
        err.httpStatus = httpStatus;
        err.code = obj.value(QStringLiteral("code")).toString();
        err.authRequired = (httpStatus == 401) || obj.value(QStringLiteral("authRequired")).toBool(false);
        err.message = obj.value(QStringLiteral("error")).toString().trimmed();
        if (err.message.isEmpty()) {
            err.message = reply->errorString();
        }

        // Routine background 1.5s peer discovery probes use timeoutMs <= 2200; log them as INFO/WARN, real errors as ERROR
        const bool isBackgroundProbe = (path == QLatin1String("/api/status") && timeoutMs <= 2500);
        const QString summary = QStringLiteral("%1 %2%3 FAILED -> HTTP %4 | code=%5 | err=%6 (%7 ms)")
                                    .arg(method, baseUrl, path)
                                    .arg(httpStatus)
                                    .arg(err.code.isEmpty() ? QStringLiteral("-") : err.code, err.message)
                                    .arg(elapsedMs);
        if (err.authRequired) {
            TR_LOG_WARN(QStringLiteral("AUTH"), summary);
        } else if (isBackgroundProbe) {
            TR_LOG_INFO(QStringLiteral("PROBE"), summary);
        } else {
            TR_LOG_ERROR(QStringLiteral("NET"), summary);
        }

        if (cb) {
            cb(false, obj, err);
        }
    });
}

void TailRemoteApi::fetchStatus(const QString &baseUrl, int timeoutMs,
                                std::function<void(bool ok, const HostStatusInfo &status, const ApiError &err)> cb) {
    requestJson(QStringLiteral("GET"), baseUrl, QStringLiteral("/api/status"), nullptr, timeoutMs,
                [cb](bool ok, const QJsonObject &json, const ApiError &err) {
                    if (!cb) return;
                    if (!ok) {
                        cb(false, HostStatusInfo{}, err);
                        return;
                    }
                    cb(true, HostStatusInfo::fromJson(json), ApiError{});
                });
}

void TailRemoteApi::authenticate(const QString &baseUrl, const QString &token,
                                 std::function<void(bool ok, const ApiError &err)> cb) {
    QJsonObject body{{QStringLiteral("token"), token.trimmed()}};
    requestJson(QStringLiteral("POST"), baseUrl, QStringLiteral("/api/auth"), &body, 8000,
                [cb](bool ok, const QJsonObject &, const ApiError &err) {
                    if (cb) cb(ok, err);
                });
}

void TailRemoteApi::unlockSession(const QString &baseUrl, const QString &password,
                                  std::function<void(bool ok, const ApiError &err)> cb) {
    QJsonObject body{{QStringLiteral("password"), password}};
    requestJson(QStringLiteral("POST"), baseUrl, QStringLiteral("/api/unlock"), &body, 10000,
                [cb](bool ok, const QJsonObject &, const ApiError &err) {
                    if (cb) cb(ok, err);
                });
}

void TailRemoteApi::sendOffer(const QString &baseUrl, const OfferParams &params,
                              std::function<void(bool ok, const OfferResponse &resp, const ApiError &err)> cb) {
    QJsonObject body{
        {QStringLiteral("sdp"), params.sdp},
        {QStringLiteral("displayID"), params.displayId},
        {QStringLiteral("fps"), params.fps},
        {QStringLiteral("audio"), params.audio},
        {QStringLiteral("showCursor"), params.showCursor},
        {QStringLiteral("clientId"), params.clientId},
    };
    if (params.maxBitrateMbps > 0) {
        body.insert(QStringLiteral("maxBitrateMbps"), params.maxBitrateMbps);
    }
    if (params.maxWidth >= 320 && params.maxHeight >= 320) {
        body.insert(QStringLiteral("maxWidth"), params.maxWidth);
        body.insert(QStringLiteral("maxHeight"), params.maxHeight);
    }
    if (!params.codec.isEmpty() && params.codec.compare(QLatin1String("auto"), Qt::CaseInsensitive) != 0) {
        body.insert(QStringLiteral("codec"), params.codec.toUpper());
    }
    if (!params.preferredCodec.isEmpty()) {
        body.insert(QStringLiteral("preferredCodec"), params.preferredCodec.toUpper());
    }
    if (params.hdr) {
        body.insert(QStringLiteral("hdr"), true);
    }
    if (params.hevcLevel > 0) {
        body.insert(QStringLiteral("hevcLevel"), params.hevcLevel);
    }
    if (params.switchDirection) {
        body.insert(QStringLiteral("switchDirection"), true);
    }

    requestJson(QStringLiteral("POST"), baseUrl, QStringLiteral("/api/offer"), &body, 12000,
                [cb](bool ok, const QJsonObject &json, const ApiError &err) {
                    if (!cb) return;
                    if (!ok) {
                        cb(false, OfferResponse{}, err);
                        return;
                    }
                    OfferResponse r;
                    r.sessionId = json.value(QStringLiteral("sessionID")).toString();
                    r.answerSdp = json.value(QStringLiteral("sdp")).toString();
                    cb(true, r, ApiError{});
                });
}

void TailRemoteApi::deleteSession(const QString &baseUrl, const QString &sessionId) {
    if (baseUrl.isEmpty() || sessionId.isEmpty()) {
        return;
    }
    const QString path = QStringLiteral("/api/sessions/") + QString::fromUtf8(QUrl::toPercentEncoding(sessionId));
    requestJson(QStringLiteral("DELETE"), baseUrl, path, nullptr, 3000, nullptr);
}

void TailRemoteApi::updateStream(const QString &baseUrl, const QString &sessionId, int fps, int maxBitrateMbps,
                                 int maxWidth, int maxHeight, JsonCallback cb) {
    QJsonObject body{
        {QStringLiteral("fps"), fps},
        {QStringLiteral("updateBitrate"), true},
        {QStringLiteral("maxBitrateMbps"), maxBitrateMbps > 0 ? QJsonValue(maxBitrateMbps) : QJsonValue::Null},
    };
    if (maxWidth > 0 && maxHeight > 0) {
        body.insert(QStringLiteral("updateMaxSize"), true);
        body.insert(QStringLiteral("maxWidth"), maxWidth);
        body.insert(QStringLiteral("maxHeight"), maxHeight);
    }
    const QString path = QStringLiteral("/api/sessions/") + QString::fromUtf8(QUrl::toPercentEncoding(sessionId)) + QStringLiteral("/stream");
    requestJson(QStringLiteral("POST"), baseUrl, path, &body, 6000, cb);
}

void TailRemoteApi::switchDisplay(const QString &baseUrl, const QString &sessionId, const QString &displayId,
                                  int fps, int maxBitrateMbps,
                                  std::function<void(bool ok, const ApiError &err)> cb) {
    QJsonObject body{
        {QStringLiteral("displayId"), displayId},
        {QStringLiteral("fps"), fps},
        {QStringLiteral("updateBitrate"), true},
        {QStringLiteral("maxBitrateMbps"), maxBitrateMbps > 0 ? QJsonValue(maxBitrateMbps) : QJsonValue::Null},
        {QStringLiteral("showCursor"), false},
    };
    const QString path = QStringLiteral("/api/sessions/") + QString::fromUtf8(QUrl::toPercentEncoding(sessionId)) + QStringLiteral("/display");
    requestJson(QStringLiteral("POST"), baseUrl, path, &body, 6000,
                [cb](bool ok, const QJsonObject &, const ApiError &err) {
                    if (cb) cb(ok, err);
                });
}

void TailRemoteApi::fetchSessionStats(const QString &baseUrl, const QString &sessionId,
                                      std::function<void(bool ok, const HostEncoderStats &stats, const ApiError &err)> cb) {
    const QString path = QStringLiteral("/api/sessions/") + QString::fromUtf8(QUrl::toPercentEncoding(sessionId)) + QStringLiteral("/stats");
    requestJson(QStringLiteral("GET"), baseUrl, path, nullptr, 4000,
                [cb](bool ok, const QJsonObject &json, const ApiError &err) {
                    if (!cb) return;
                    if (!ok) {
                        cb(false, HostEncoderStats{}, err);
                        return;
                    }
                    HostEncoderStats st;
                    st.encoderImplementation = json.value(QStringLiteral("encoderImplementation")).toString();
                    st.powerEfficient = json.value(QStringLiteral("powerEfficientEncoder")).toBool(false);
                    st.frameWidth = json.value(QStringLiteral("frameWidth")).toInt(0);
                    st.frameHeight = json.value(QStringLiteral("frameHeight")).toInt(0);
                    st.framesPerSecond = json.value(QStringLiteral("framesPerSecond")).toDouble(0.0);
                    st.totalEncodeTime = json.value(QStringLiteral("totalEncodeTime")).toDouble(0.0);
                    st.framesEncoded = static_cast<qint64>(json.value(QStringLiteral("framesEncoded")).toDouble(0.0));
                    st.networkPath = json.value(QStringLiteral("networkPath")).toString();
                    cb(true, st, ApiError{});
                });
}

void TailRemoteApi::createVirtualDisplay(const QString &baseUrl, int width, int height, bool hiDPI,
                                         std::function<void(bool ok, const RemoteDisplayInfo &disp, const ApiError &err)> cb) {
    QJsonObject body{
        {QStringLiteral("width"), width & ~1},
        {QStringLiteral("height"), height & ~1},
        {QStringLiteral("hiDPI"), hiDPI},
    };
    requestJson(QStringLiteral("POST"), baseUrl, QStringLiteral("/api/displays"), &body, 15000,
                [cb](bool ok, const QJsonObject &json, const ApiError &err) {
                    if (!cb) return;
                    cb(ok, ok ? RemoteDisplayInfo::fromJson(json) : RemoteDisplayInfo{}, err);
                });
}

void TailRemoteApi::removeVirtualDisplay(const QString &baseUrl, const QString &displayId,
                                         std::function<void(bool ok, const ApiError &err)> cb) {
    const QString path = QStringLiteral("/api/displays/") + QString::fromUtf8(QUrl::toPercentEncoding(displayId));
    requestJson(QStringLiteral("DELETE"), baseUrl, path, nullptr, 8000,
                [cb](bool ok, const QJsonObject &, const ApiError &err) {
                    if (cb) cb(ok, err);
                });
}

void TailRemoteApi::matchDisplayResolution(const QString &baseUrl, const QString &displayId, int width, int height,
                                           bool hiDPI, const QString &sessionId,
                                           std::function<void(bool ok, const RemoteDisplayInfo &disp, const ApiError &err)> cb) {
    QJsonObject body{
        {QStringLiteral("width"), width & ~1},
        {QStringLiteral("height"), height & ~1},
        {QStringLiteral("hiDPI"), hiDPI},
    };
    if (!sessionId.isEmpty()) {
        body.insert(QStringLiteral("sessionID"), sessionId);
    }
    const QString path = QStringLiteral("/api/displays/") + QString::fromUtf8(QUrl::toPercentEncoding(displayId)) + QStringLiteral("/mode");
    requestJson(QStringLiteral("POST"), baseUrl, path, &body, 10000,
                [cb](bool ok, const QJsonObject &json, const ApiError &err) {
                    if (!cb) return;
                    cb(ok, ok ? RemoteDisplayInfo::fromJson(json) : RemoteDisplayInfo{}, err);
                });
}

void TailRemoteApi::restoreDisplayResolution(const QString &baseUrl, const QString &displayId,
                                             std::function<void(bool ok, const RemoteDisplayInfo &disp, const ApiError &err)> cb) {
    QJsonObject body{{QStringLiteral("restore"), true}};
    const QString path = QStringLiteral("/api/displays/") + QString::fromUtf8(QUrl::toPercentEncoding(displayId)) + QStringLiteral("/mode");
    requestJson(QStringLiteral("POST"), baseUrl, path, &body, 10000,
                [cb](bool ok, const QJsonObject &json, const ApiError &err) {
                    if (!cb) return;
                    cb(ok, ok ? RemoteDisplayInfo::fromJson(json) : RemoteDisplayInfo{}, err);
                });
}

void TailRemoteApi::getClipboard(const QString &baseUrl,
                                 std::function<void(bool ok, const QString &text, const ApiError &err)> cb) {
    requestJson(QStringLiteral("GET"), baseUrl, QStringLiteral("/api/clipboard"), nullptr, 8000,
                [cb](bool ok, const QJsonObject &json, const ApiError &err) {
                    if (!cb) return;
                    cb(ok, json.value(QStringLiteral("text")).toString(), err);
                });
}

void TailRemoteApi::setClipboardText(const QString &baseUrl, const QString &text, const QString &html,
                                     std::function<void(bool ok, const ApiError &err)> cb) {
    QJsonObject body{{QStringLiteral("text"), text}};
    if (!html.isEmpty()) {
        body.insert(QStringLiteral("html"), html);
    }
    requestJson(QStringLiteral("POST"), baseUrl, QStringLiteral("/api/clipboard"), &body, 6000,
                [cb](bool ok, const QJsonObject &, const ApiError &err) {
                    if (cb) cb(ok, err);
                });
}

void TailRemoteApi::setClipboardFiles(const QString &baseUrl, const QStringList &remotePaths,
                                      std::function<void(bool ok, const ApiError &err)> cb) {
    QJsonArray filesArr;
    for (const QString &p : remotePaths) {
        filesArr.append(p);
    }
    QJsonObject body{{QStringLiteral("files"), filesArr}};
    requestJson(QStringLiteral("POST"), baseUrl, QStringLiteral("/api/clipboard"), &body, 6000,
                [cb](bool ok, const QJsonObject &, const ApiError &err) {
                    if (cb) cb(ok, err);
                });
}

void TailRemoteApi::uploadFile(const QString &baseUrl, const QString &localFilePath, const QString &destination,
                               const QString &transferId,
                               std::function<void(qint64 sent, qint64 total)> onProgress,
                               std::function<void(bool ok, const QString &remotePath, const ApiError &err)> cb) {
    auto *file = new QFile(localFilePath);
    if (!file->open(QIODevice::ReadOnly)) {
        delete file;
        ApiError err{0, QStringLiteral("file-open"), QStringLiteral("Cannot open local file for upload."), false};
        if (cb) cb(false, QString(), err);
        return;
    }

    const QFileInfo fi(localFilePath);
    QNetworkRequest req = makeRequest(baseUrl, QStringLiteral("/api/files/upload"), 120000);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/octet-stream"));
    req.setRawHeader("X-Filename", QUrl::toPercentEncoding(fi.fileName()));
    req.setRawHeader("X-Destination", destination.toUtf8());
    if (!transferId.isEmpty()) {
        req.setRawHeader("X-Transfer-Id", transferId.toUtf8());
    }

    QNetworkReply *reply = m_nam->post(req, file);
    file->setParent(reply);

    if (onProgress) {
        connect(reply, &QNetworkReply::uploadProgress, this, onProgress);
    }

    connect(reply, &QNetworkReply::finished, this, [reply, fi, transferId, cb]() {
        reply->deleteLater();
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray raw = reply->readAll();
        const QJsonObject obj = QJsonDocument::fromJson(raw).object();

        if (reply->error() == QNetworkReply::NoError && httpStatus >= 200 && httpStatus < 300) {
            QString path = obj.value(QStringLiteral("path")).toString();
            if (path.isEmpty()) {
                const QString name = obj.value(QStringLiteral("name")).toString(fi.fileName());
                path = transferId.isEmpty() ? name : (transferId + QLatin1Char('/') + name);
            }
            if (cb) cb(true, path, ApiError{});
            return;
        }

        ApiError err;
        err.httpStatus = httpStatus;
        err.message = obj.value(QStringLiteral("error")).toString(reply->errorString());
        if (cb) cb(false, QString(), err);
    });
}

void TailRemoteApi::downloadFile(const QString &baseUrl, const QString &fileToken, const QString &saveFilePath,
                                 std::function<void(bool ok, const QString &savedPath, const ApiError &err)> cb) {
    const QString path = QStringLiteral("/api/files/download?token=") + QString::fromUtf8(QUrl::toPercentEncoding(fileToken));
    QNetworkRequest req = makeRequest(baseUrl, path, 120000);
    QNetworkReply *reply = m_nam->get(req);

    connect(reply, &QNetworkReply::finished, this, [reply, saveFilePath, cb]() {
        reply->deleteLater();
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError || httpStatus < 200 || httpStatus >= 300) {
            ApiError err{httpStatus, QString(), reply->errorString(), httpStatus == 401};
            if (cb) cb(false, QString(), err);
            return;
        }

        QFileInfo fi(saveFilePath);
        QDir().mkpath(fi.absolutePath());
        QFile out(saveFilePath);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            ApiError err{0, QStringLiteral("write-failed"), QStringLiteral("Cannot write downloaded file."), false};
            if (cb) cb(false, QString(), err);
            return;
        }
        out.write(reply->readAll());
        out.close();
        if (cb) cb(true, saveFilePath, ApiError{});
    });
}

QByteArray TailRemoteApi::buildMagicPacket(const QString &macAddress) {
    QString clean = macAddress;
    clean.remove(QRegularExpression(QStringLiteral("[^0-9A-Fa-f]")));
    if (clean.size() != 12) {
        return QByteArray();
    }
    const QByteArray macBytes = QByteArray::fromHex(clean.toLatin1());
    if (macBytes.size() != 6) {
        return QByteArray();
    }
    QByteArray pkt(6, '\xFF');
    for (int i = 0; i < 16; ++i) {
        pkt.append(macBytes);
    }
    return pkt;
}

void TailRemoteApi::sendWakeOnLan(const QString &macAddress, const QString &broadcastIp,
                                  const QString &relayBaseUrl,
                                  std::function<void(bool ok, const QString &detail)> cb) {
    const QByteArray pkt = buildMagicPacket(macAddress);
    bool sentLocal = false;
    if (!pkt.isEmpty()) {
        QUdpSocket sock;
        const QHostAddress target = broadcastIp.isEmpty() ? QHostAddress(QHostAddress::Broadcast) : QHostAddress(broadcastIp);
        sentLocal = (sock.writeDatagram(pkt, target, 9) == pkt.size());
    }

    if (!relayBaseUrl.isEmpty()) {
        QJsonObject body{{QStringLiteral("mac"), macAddress}};
        if (!broadcastIp.isEmpty()) {
            body.insert(QStringLiteral("broadcast"), broadcastIp);
        }
        requestJson(QStringLiteral("POST"), relayBaseUrl, QStringLiteral("/api/wake"), &body, 5000,
                    [sentLocal, cb](bool ok, const QJsonObject &json, const ApiError &err) {
                        if (!cb) return;
                        if (ok) {
                            const QString via = json.value(QStringLiteral("via")).toString(QStringLiteral("remote peer"));
                            cb(true, QStringLiteral("Wake packet sent via %1").arg(via));
                        } else if (sentLocal) {
                            cb(true, QStringLiteral("Local UDP Wake-on-LAN packet sent"));
                        } else {
                            cb(false, err.message);
                        }
                    });
        return;
    }

    if (cb) {
        cb(sentLocal, sentLocal ? QStringLiteral("Local UDP Wake-on-LAN packet broadcast on port 9")
                                : QStringLiteral("Invalid MAC address for Wake-on-LAN"));
    }
}
