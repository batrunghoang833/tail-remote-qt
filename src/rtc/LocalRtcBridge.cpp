#include "rtc/LocalRtcBridge.h"
#include "diag/DiagnosticLogger.h"

#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpSocket>
#include <QUuid>
#include <memory>

LocalRtcBridge::LocalRtcBridge(QObject *parent)
    : QObject(parent)
    , m_httpServer(new QTcpServer(this))
    , m_wsServer(new QWebSocketServer(QStringLiteral("TailRemoteQtBridge"), QWebSocketServer::NonSecureMode, this))
    , m_secret(QUuid::createUuid().toString(QUuid::Id128)) {
    connect(m_httpServer, &QTcpServer::newConnection, this, &LocalRtcBridge::onHttpNewConnection);
    connect(m_wsServer, &QWebSocketServer::newConnection, this, &LocalRtcBridge::onWsNewConnection);
}

LocalRtcBridge::~LocalRtcBridge() {
    if (m_wsClient) {
        m_wsClient->close();
    }
    m_wsServer->close();
    m_httpServer->close();
}

bool LocalRtcBridge::start() {
    if (m_httpServer->isListening() && m_wsServer->isListening()) {
        return true;
    }
    if (!m_httpServer->listen(QHostAddress::LocalHost, 0)) {
        return false;
    }
    if (!m_wsServer->listen(QHostAddress::LocalHost, 0)) {
        m_httpServer->close();
        return false;
    }
    return true;
}

QUrl LocalRtcBridge::enginePageUrl() const {
    return QUrl(QStringLiteral("http://127.0.0.1:%1/engine.html?token=%2&ws=%3")
                    .arg(m_httpServer->serverPort())
                    .arg(m_secret)
                    .arg(m_wsServer->serverPort()));
}

void LocalRtcBridge::onHttpNewConnection() {
    while (QTcpSocket *sock = m_httpServer->nextPendingConnection()) {
        sock->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        auto reqBuffer = std::make_shared<QByteArray>();
        auto handled = std::make_shared<bool>(false);

        auto tryProcessRequest = [this, sock, reqBuffer, handled]() {
            if (*handled || sock->state() != QAbstractSocket::ConnectedState) {
                return;
            }
            reqBuffer->append(sock->readAll());
            if (!reqBuffer->contains("\r\n\r\n")) {
                return;
            }
            *handled = true;

            const int lineEnd = reqBuffer->indexOf("\r\n");
            const QByteArray firstLine = lineEnd > 0 ? reqBuffer->left(lineEnd) : *reqBuffer;

            if (!firstLine.contains(m_secret.toUtf8()) && !firstLine.contains("favicon")) {
                const QByteArray forbidden = "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                sock->write(forbidden);
                sock->flush();
                sock->disconnectFromHost();
                return;
            }

            if (firstLine.contains("favicon")) {
                const QByteArray noContent = "HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n";
                sock->write(noContent);
                sock->flush();
                sock->disconnectFromHost();
                return;
            }

            const QByteArray html = buildEngineHtml();
            QByteArray header;
            header.append("HTTP/1.1 200 OK\r\n");
            header.append("Content-Type: text/html; charset=utf-8\r\n");
            header.append("Cache-Control: no-store\r\n");
            header.append("Content-Length: " + QByteArray::number(html.size()) + "\r\n");
            header.append("Connection: close\r\n\r\n");
            sock->write(header);
            sock->write(html);
            sock->flush();
            sock->disconnectFromHost();
        };

        connect(sock, &QTcpSocket::readyRead, this, tryProcessRequest);
        connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
        if (sock->bytesAvailable() > 0) {
            tryProcessRequest();
        }
    }
}

void LocalRtcBridge::onWsNewConnection() {
    while (QWebSocket *sock = m_wsServer->nextPendingConnection()) {
        const QUrl reqUrl = sock->requestUrl();
        if (!reqUrl.query().contains(m_secret)) {
            sock->close();
            sock->deleteLater();
            continue;
        }

        if (m_wsClient) {
            m_wsClient->disconnect(this);
            m_wsClient->close();
            m_wsClient->deleteLater();
        }

        m_wsClient = sock;
        // Enable TCP_NODELAY on underlying socket via Qt parent/socket internals where supported
        connect(sock, &QWebSocket::textMessageReceived, this, &LocalRtcBridge::onWsTextMessage);
        connect(sock, &QWebSocket::binaryMessageReceived, this, &LocalRtcBridge::onWsBinaryMessage);
        connect(sock, &QWebSocket::disconnected, this, [this, sock]() {
            if (m_wsClient == sock) {
                m_wsClient = nullptr;
            }
            sock->deleteLater();
        });

        for (const QJsonObject &queued : std::as_const(m_pendingCommands)) {
            m_wsClient->sendTextMessage(QString::fromUtf8(QJsonDocument(queued).toJson(QJsonDocument::Compact)));
        }
        m_pendingCommands.clear();
        emit engineReady();
    }
}

void LocalRtcBridge::sendJsonCommand(const QJsonObject &cmd) {
    if (!m_wsClient) {
        m_pendingCommands.append(cmd);
        return;
    }
    m_wsClient->sendTextMessage(QString::fromUtf8(QJsonDocument(cmd).toJson(QJsonDocument::Compact)));
}

void LocalRtcBridge::requestOffer(const QString &codecPref, bool hdr, bool audio,
                                  int pixelWidth, int pixelHeight, int fps, const QStringList &hostCodecs) {
    QJsonArray codecsArr;
    for (const QString &c : hostCodecs) {
        codecsArr.append(c);
    }
    sendJsonCommand(QJsonObject{
        {QStringLiteral("cmd"), QStringLiteral("createOffer")},
        {QStringLiteral("codec"), codecPref},
        {QStringLiteral("hdr"), hdr},
        {QStringLiteral("audio"), audio},
        {QStringLiteral("pixelWidth"), pixelWidth},
        {QStringLiteral("pixelHeight"), pixelHeight},
        {QStringLiteral("fps"), fps},
        {QStringLiteral("hostCodecs"), codecsArr},
    });
}

void LocalRtcBridge::setRemoteAnswer(const QString &answerSdp) {
    sendJsonCommand(QJsonObject{
        {QStringLiteral("cmd"), QStringLiteral("setAnswer")},
        {QStringLiteral("sdp"), answerSdp},
    });
}

void LocalRtcBridge::sendControlText(const QString &text) {
    sendJsonCommand(QJsonObject{
        {QStringLiteral("cmd"), QStringLiteral("sendControlText")},
        {QStringLiteral("text"), text},
    });
}

void LocalRtcBridge::setAudioMuted(bool muted) {
    sendJsonCommand(QJsonObject{
        {QStringLiteral("cmd"), QStringLiteral("setMuted")},
        {QStringLiteral("muted"), muted},
    });
}

void LocalRtcBridge::setScaleMode(const QString &mode) {
    sendJsonCommand(QJsonObject{
        {QStringLiteral("cmd"), QStringLiteral("setScaleMode")},
        {QStringLiteral("mode"), mode},
    });
}

void LocalRtcBridge::closePeerConnection() {
    sendJsonCommand(QJsonObject{
        {QStringLiteral("cmd"), QStringLiteral("closeSession")},
    });
}

void LocalRtcBridge::sendReliableInputPacket(const QByteArray &packet) {
    if (!m_wsClient || packet.isEmpty()) {
        return;
    }
    QByteArray frame;
    frame.reserve(1 + packet.size());
    frame.append('\x01'); // Channel 1 = reliable ordered "input"
    frame.append(packet);
    m_wsClient->sendBinaryMessage(frame);
}

void LocalRtcBridge::sendUnreliableMousePacket(const QByteArray &packet) {
    if (!m_wsClient || packet.isEmpty()) {
        return;
    }
    QByteArray frame;
    frame.reserve(1 + packet.size());
    frame.append('\x00'); // Channel 0 = unreliable 0-retransmit "mouse"
    frame.append(packet);
    m_wsClient->sendBinaryMessage(frame);
}

void LocalRtcBridge::onWsBinaryMessage(const QByteArray &data) {
    if (!data.isEmpty()) {
        emit hostBinaryMessageReceived(data);
    }
}

void LocalRtcBridge::onWsTextMessage(const QString &message) {
    const QJsonObject obj = QJsonDocument::fromJson(message.toUtf8()).object();
    const QString ev = obj.value(QStringLiteral("event")).toString();

    if (ev == QLatin1String("offerCreated")) {
        const QString prefCodec = obj.value(QStringLiteral("preferredCodec")).toString();
        const int hevcLvl = obj.value(QStringLiteral("hevcLevel")).toInt(0);
        TR_LOG_INFO(QStringLiteral("RTC"),
                    QStringLiteral("WebRTC Offer generated (preferredCodec=%1, hevcLevel=%2)").arg(prefCodec).arg(hevcLvl));
        emit offerCreated(obj.value(QStringLiteral("sdp")).toString(), prefCodec, hevcLvl);
    } else if (ev == QLatin1String("connState")) {
        const QString conn = obj.value(QStringLiteral("conn")).toString();
        const QString ice = obj.value(QStringLiteral("ice")).toString();
        const QString diag = obj.value(QStringLiteral("diag")).toString();
        if (conn == QLatin1String("failed") || ice == QLatin1String("failed")) {
            TR_LOG_ERROR(QStringLiteral("RTC"),
                         QStringLiteral("PeerConnection FAILED (conn=%1, ice=%2%3)")
                             .arg(conn, ice, diag.isEmpty() ? QString() : QStringLiteral(", ") + diag));
        } else if (conn == QLatin1String("disconnected")) {
            TR_LOG_WARN(QStringLiteral("RTC"),
                        QStringLiteral("PeerConnection disconnected (conn=%1, ice=%2%3)")
                            .arg(conn, ice, diag.isEmpty() ? QString() : QStringLiteral(", ") + diag));
        } else {
            TR_LOG_INFO(QStringLiteral("RTC"), QStringLiteral("State -> conn=%1, ice=%2").arg(conn, ice));
        }
        emit connectionStateChanged(conn, ice);
    } else if (ev == QLatin1String("firstFrame")) {
        const int w = obj.value(QStringLiteral("width")).toInt(1920);
        const int h = obj.value(QStringLiteral("height")).toInt(1080);
        TR_LOG_INFO(QStringLiteral("RTC"), QStringLiteral("First video frame decoded & rendered (%1x%2)").arg(w).arg(h));
        emit firstFrameRendered(w, h);
    } else if (ev == QLatin1String("videoResize")) {
        emit videoDimensionsChanged(
            obj.value(QStringLiteral("width")).toInt(1920),
            obj.value(QStringLiteral("height")).toInt(1080));
    } else if (ev == QLatin1String("hostText")) {
        const QString txt = obj.value(QStringLiteral("text")).toString();
        TR_LOG_INFO(QStringLiteral("HOST"), QStringLiteral("Host control message: %1").arg(txt));
        emit hostTextMessageReceived(txt);
    } else if (ev == QLatin1String("rtcStats")) {
        ClientRtcStats st;
        st.codec = obj.value(QStringLiteral("codec")).toString();
        st.decoderImplementation = obj.value(QStringLiteral("decoder")).toString();
        st.hwDecoder = obj.value(QStringLiteral("hw")).toBool(false);
        st.frameWidth = obj.value(QStringLiteral("width")).toInt(0);
        st.frameHeight = obj.value(QStringLiteral("height")).toInt(0);
        st.fps = obj.value(QStringLiteral("fps")).toDouble(0.0);
        st.rttMs = obj.value(QStringLiteral("rttMs")).toDouble(-1.0);
        st.bitrateMbps = obj.value(QStringLiteral("bitrateMbps")).toDouble(0.0);
        st.lossPct = obj.value(QStringLiteral("lossPct")).toDouble(0.0);
        st.framesDecoded = static_cast<qint64>(obj.value(QStringLiteral("framesDecoded")).toDouble(0.0));
        st.framesDropped = static_cast<qint64>(obj.value(QStringLiteral("framesDropped")).toDouble(0.0));
        st.iceState = obj.value(QStringLiteral("ice")).toString();
        st.connState = obj.value(QStringLiteral("conn")).toString();
        if (st.lossPct >= 5.0) {
            TR_LOG_WARN(QStringLiteral("RTC"),
                        QStringLiteral("High packet loss detected: %1% (RTT %2 ms, %3 Mbps)")
                            .arg(st.lossPct, 0, 'f', 1)
                            .arg(st.rttMs, 0, 'f', 1)
                            .arg(st.bitrateMbps, 0, 'f', 1));
        }
        emit rtcStatsUpdated(st);
    } else if (ev == QLatin1String("hevcFallback")) {
        TR_LOG_WARN(QStringLiteral("RTC"), QStringLiteral("HEVC packets received with 0 decoded frames — triggering H.264 fallback"));
        emit hevcFallbackRequested();
    } else if (ev == QLatin1String("diagLog")) {
        const QString lvl = obj.value(QStringLiteral("level")).toString();
        const QString msg = obj.value(QStringLiteral("msg")).toString();
        if (lvl == QLatin1String("error")) {
            TR_LOG_ERROR(QStringLiteral("RTC-JS"), msg);
        } else if (lvl == QLatin1String("warn")) {
            TR_LOG_WARN(QStringLiteral("RTC-JS"), msg);
        } else {
            TR_LOG_INFO(QStringLiteral("RTC-JS"), msg);
        }
    } else if (ev == QLatin1String("error")) {
        const QString ctx = obj.value(QStringLiteral("context")).toString();
        const QString err = obj.value(QStringLiteral("error")).toString();
        TR_LOG_ERROR(QStringLiteral("RTC"), QStringLiteral("%1: %2").arg(ctx, err));
        emit engineError(ctx, err);
    }
}

QByteArray LocalRtcBridge::buildEngineHtml() const {
    return QByteArrayLiteral(R"HTML(<!doctype html>
<html>
<head>
<meta charset="utf-8"/>
<style>
  * { box-sizing: border-box; margin: 0; padding: 0; user-select: none; -webkit-user-select: none; }
  html, body {
    width: 100%; height: 100%; overflow: hidden;
    background: #07080b;
    display: flex; align-items: center; justify-content: center;
  }
  video#screen {
    width: 100%; height: 100%;
    object-fit: contain;
    background: #07080b;
    pointer-events: none;
  }
  body.scale-stretch video#screen { object-fit: fill; }
  body.scale-actual video#screen { object-fit: none; width: auto; height: auto; }
</style>
</head>
<body>
<video id="screen" autoplay playsinline></video>
<script>
(() => {
  const params = new URLSearchParams(location.search);
  const token = params.get("token") || "";
  const wsPort = params.get("ws") || "";
  const video = document.getElementById("screen");

  let ws = null;
  let pc = null;
  let inputCh = null;
  let mouseCh = null;
  let mediaStream = null;
  let videoReceiver = null;
  let firstFrameSent = false;
  let mutedPref = false;
  let scaleMode = "fit";
  let statsTimer = null;
  let jbTimer = null;
  let watchdogTimer = null;
  let prevStats = null;
  let activeCodecPref = "auto";
  let hostSupportsH264 = true;
  let zeroDecodeStreak = 0;

  const H264_LEVELS = [
    [31, 3600, 108000], [32, 5120, 216000], [40, 8192, 245760],
    [42, 8704, 522240], [50, 22080, 589824], [51, 36864, 983040], [52, 36864, 2073600]
  ];
  const HEVC_LEVELS = [
    [60, 122880, 3686400], [63, 245760, 7372800], [90, 552960, 16588800],
    [93, 983040, 33177600], [120, 2228224, 66846720], [123, 2228224, 133693440],
    [150, 8912896, 267386880], [153, 8912896, 534773760], [156, 8912896, 1069547520],
    [180, 35651584, 1069547520]
  ];

  function sendEvent(obj) {
    if (ws && ws.readyState === WebSocket.OPEN) {
      ws.send(JSON.stringify(obj));
    }
  }

  window.addEventListener("error", (ev) => {
    sendEvent({ event: "diagLog", level: "error", msg: `Uncaught JS error: ${ev.message} (${ev.filename}:${ev.lineno})` });
  });
  window.addEventListener("unhandledrejection", (ev) => {
    sendEvent({ event: "diagLog", level: "error", msg: `Unhandled promise rejection: ${String(ev.reason?.message || ev.reason)}` });
  });

  async function collectIceSummary(peer) {
    if (!peer) return "";
    try {
      const stats = await peer.getStats();
      const locals = new Set();
      const remotes = new Set();
      let rxBytes = 0, decFrames = 0;
      for (const s of stats.values()) {
        if (s.type === "local-candidate") locals.add(`${s.candidateType || "?"}/${s.protocol || "?"}`);
        else if (s.type === "remote-candidate") remotes.add(`${s.candidateType || "?"}/${s.protocol || "?"}`);
        else if (s.type === "inbound-rtp" && (s.kind === "video" || s.mediaType === "video")) {
          rxBytes = s.bytesReceived || 0;
          decFrames = s.framesDecoded || 0;
        }
      }
      return `rxBytes=${rxBytes}, decFrames=${decFrames}, local=[${[...locals].join("+")}], remote=[${[...remotes].join("+")}]`;
    } catch {
      return "";
    }
  }

  function applyActualSizing() {
    if (scaleMode === "actual" && video.videoWidth > 0 && video.videoHeight > 0) {
      const dpr = window.devicePixelRatio || 1;
      video.style.width = (video.videoWidth / dpr) + "px";
      video.style.height = (video.videoHeight / dpr) + "px";
    } else {
      video.style.width = "";
      video.style.height = "";
    }
  }

  function setScale(mode) {
    scaleMode = mode || "fit";
    document.body.classList.toggle("scale-stretch", scaleMode === "stretch");
    document.body.classList.toggle("scale-actual", scaleMode === "actual");
    applyActualSizing();
  }
  window.addEventListener("resize", applyActualSizing);

  function enhanceOpusStereo(sdp) {
    const lines = sdp.split("\r\n");
    const out = [];
    for (let i = 0; i < lines.length;) {
      if (!lines[i].startsWith("m=audio ")) { out.push(lines[i++]); continue; }
      let end = i + 1;
      while (end < lines.length && !lines[end].startsWith("m=")) end++;
      const sec = lines.slice(i, end);
      const opusPts = new Set();
      const fmtpPts = new Set();
      for (const l of sec) {
        const m = /^a=rtpmap:(\d+)\s+opus\/48000\/2\b/i.exec(l);
        if (m) opusPts.add(m[1]);
      }
      for (const l of sec) {
        const m = /^a=fmtp:(\d+)\s+/i.exec(l);
        if (m && opusPts.has(m[1])) fmtpPts.add(m[1]);
      }
      for (const l of sec) {
        const m = /^a=fmtp:(\d+)\s+(.*)$/i.exec(l);
        if (m && opusPts.has(m[1])) {
          const rest = m[2].trim();
          if (/(?:^|;)\s*stereo=/i.test(rest)) out.push(l);
          else out.push(`a=fmtp:${m[1]} ${rest}${rest.endsWith(";") || !rest ? "" : ";"}stereo=1`);
          continue;
        }
        out.push(l);
        const rm = /^a=rtpmap:(\d+)\s+opus\/48000\/2\b/i.exec(l);
        if (rm && !fmtpPts.has(rm[1])) out.push(`a=fmtp:${rm[1]} stereo=1`);
      }
      i = end;
    }
    return out.join("\r\n");
  }

  function upgradeVideoSdpLevels(sdp, pixelWidth, pixelHeight, fps) {
    const mbW = Math.ceil(pixelWidth / 16);
    const mbH = Math.ceil(pixelHeight / 16);
    const mbs = mbW * mbH;
    let h264Level = 52;
    for (const [lvl, maxFs, maxMbPs] of H264_LEVELS) {
      if (mbs <= maxFs && mbs * fps <= maxMbPs) { h264Level = lvl; break; }
    }
    const h264Hex = h264Level.toString(16).padStart(2, "0");

    const px = pixelWidth * pixelHeight;
    let hevcLevel = 153;
    for (const [lvl, maxLuma, maxLumaPs] of HEVC_LEVELS) {
      if (px <= maxLuma && px * fps <= maxLumaPs) { hevcLevel = lvl; break; }
    }

    let modified = sdp.split("\r\n").map(line => {
      if (line.startsWith("a=fmtp:") && line.includes("packetization-mode=1")) {
        return line.replace(/profile-level-id=((?:42e0|4d00|4d40|640c|6400))([0-9a-f]{2})\b/i,
          (full, prefix, curHex) => parseInt(curHex, 16) < h264Level ? `profile-level-id=${prefix}${h264Hex}` : full);
      }
      return line;
    }).join("\r\n");

    // Upgrade HEVC level-id if present
    const hevcPts = new Set([...modified.matchAll(/^a=rtpmap:(\d+)\s+(?:H265|HEVC)\/90000\b/gim)].map(m => m[1]));
    if (hevcPts.size > 0 && hevcLevel > 93) {
      const lines = modified.split("\r\n");
      const hasFmtp = new Set();
      for (const l of lines) {
        const m = /^a=fmtp:(\d+)\s+/.exec(l);
        if (m && hevcPts.has(m[1])) hasFmtp.add(m[1]);
      }
      const out = [];
      for (const l of lines) {
        const fm = /^a=fmtp:(\d+)\s+(.*)$/.exec(l);
        if (fm && hevcPts.has(fm[1])) {
          if (/\blevel-id=\d+\b/i.test(l)) {
            out.push(l.replace(/\blevel-id=(\d+)\b/i, (m, cur) => Number(cur) < hevcLevel ? `level-id=${hevcLevel}` : m));
          } else {
            out.push(`${l};level-id=${hevcLevel}`);
          }
          continue;
        }
        out.push(l);
        const rm = /^a=rtpmap:(\d+)\s+(?:H265|HEVC)\/90000\b/i.exec(l);
        if (rm && hevcPts.has(rm[1]) && !hasFmtp.has(rm[1])) {
          out.push(`a=fmtp:${rm[1]} level-id=${hevcLevel};tx-mode=SRST`);
        }
      }
      modified = out.join("\r\n");
    }

    return { sdp: enhanceOpusStereo(modified), hevcLevel: hevcPts.size > 0 ? hevcLevel : 0 };
  }

  async function hasHardwareOrSmoothHevc(w, h, fps) {
    const caps = RTCRtpReceiver.getCapabilities?.("video")?.codecs || [];
    const hasHevcCap = caps.some(c => c.mimeType.toLowerCase() === "video/h265");
    if (!hasHevcCap) return false;
    if (!navigator.mediaCapabilities?.decodingInfo) return true;
    try {
      const info = await navigator.mediaCapabilities.decodingInfo({
        type: "webrtc",
        video: {
          contentType: "video/H265;profile-id=1;tx-mode=SRST;level-id=123",
          width: Math.min(w, 1920),
          height: Math.min(h, 1080),
          framerate: Math.min(fps, 60),
          bitrate: 15000000
        }
      });
      return !!(info && info.supported && info.smooth);
    } catch {
      return false;
    }
  }

  function applyPlayoutDelay(delayMs) {
    if (!videoReceiver) return;
    if ("playoutDelayHint" in videoReceiver) {
      videoReceiver.playoutDelayHint = delayMs === null ? null : delayMs / 1000;
    }
    if ("jitterBufferTarget" in videoReceiver) {
      videoReceiver.jitterBufferTarget = delayMs;
    }
  }

  function notifyFirstFrameIfReady() {
    if (firstFrameSent) return;
    if (video.videoWidth > 0 && video.readyState >= 2) {
      firstFrameSent = true;
      applyActualSizing();
      const sendReady = () => {
        if (inputCh && inputCh.readyState === "open") {
          inputCh.send("video-ready");
        }
      };
      if (inputCh && inputCh.readyState === "open") sendReady();
      else if (inputCh) inputCh.addEventListener("open", sendReady, { once: true });
      sendEvent({ event: "firstFrame", width: video.videoWidth, height: video.videoHeight });
    }
  }

  video.addEventListener("loadeddata", notifyFirstFrameIfReady);
  video.addEventListener("playing", notifyFirstFrameIfReady);
  video.addEventListener("resize", () => {
    applyActualSizing();
    if (video.videoWidth > 0 && video.videoHeight > 0) {
      notifyFirstFrameIfReady();
      sendEvent({ event: "videoResize", width: video.videoWidth, height: video.videoHeight });
    }
  });

  function cleanupSession() {
    clearInterval(statsTimer); statsTimer = null;
    clearInterval(jbTimer); jbTimer = null;
    clearInterval(watchdogTimer); watchdogTimer = null;
    prevStats = null;
    videoReceiver = null;
    firstFrameSent = false;
    zeroDecodeStreak = 0;
    if (inputCh) { try { inputCh.onclose = null; inputCh.close(); } catch {} inputCh = null; }
    if (mouseCh) { try { mouseCh.onclose = null; mouseCh.close(); } catch {} mouseCh = null; }
    if (pc) { try { pc.onconnectionstatechange = null; pc.close(); } catch {} pc = null; }
    video.srcObject = null;
    mediaStream = null;
  }

  function startTelemetryAndJitterTuning() {
    clearInterval(statsTimer);
    statsTimer = setInterval(async () => {
      if (!pc) return;
      try {
        const report = await pc.getStats();
        let inbound = null;
        let pair = null;
        for (const s of report.values()) {
          if (s.type === "inbound-rtp" && (s.kind === "video" || s.mediaType === "video")) inbound = s;
          if (s.type === "candidate-pair" && (s.selected || (s.nominated && s.state === "succeeded"))) pair = s;
        }
        const rttMs = Number.isFinite(pair?.currentRoundTripTime) ? pair.currentRoundTripTime * 1000 : -1;
        if (rttMs >= 0) {
          if (rttMs < 3.5) applyPlayoutDelay(0);
          else if (rttMs < 15) applyPlayoutDelay(null);
          else if (rttMs < 80) applyPlayoutDelay(25);
          else applyPlayoutDelay(45);
        }

        if (!inbound) return;
        const codecMime = inbound.codecId ? (report.get(inbound.codecId)?.mimeType || "") : "";
        const codecShort = codecMime.includes("/") ? codecMime.split("/")[1].toUpperCase() : codecMime.toUpperCase();
        const now = inbound.timestamp || performance.now();
        const bytes = inbound.bytesReceived || 0;
        const recv = inbound.packetsReceived || 0;
        const lost = inbound.packetsLost || 0;

        let bitrateMbps = 0;
        let lossPct = 0;
        if (prevStats && now > prevStats.now) {
          const dt = (now - prevStats.now) / 1000;
          bitrateMbps = (8 * Math.max(0, bytes - prevStats.bytes)) / (1e6 * dt);
          const dRecv = Math.max(0, recv - prevStats.recv);
          const dLost = Math.max(0, lost - prevStats.lost);
          lossPct = (dRecv + dLost) > 0 ? (100 * dLost / (dRecv + dLost)) : 0;
        }
        prevStats = { now, bytes, recv, lost };

        const decoded = inbound.framesDecoded || 0;
        if (!firstFrameSent && recv > 25 && decoded === 0) {
          zeroDecodeStreak++;
          if (zeroDecodeStreak === 2 && inputCh && inputCh.readyState === "open") {
            inputCh.send("request-keyframe");
          } else if (zeroDecodeStreak >= 4 && /H265|HEVC/i.test(codecShort) && hostSupportsH264 && activeCodecPref === "auto") {
            zeroDecodeStreak = 0;
            sendEvent({ event: "hevcFallback" });
          }
        } else {
          zeroDecodeStreak = 0;
        }

        sendEvent({
          event: "rtcStats",
          codec: codecShort,
          decoder: inbound.decoderImplementation || "",
          hw: !!inbound.powerEfficientDecoder,
          width: inbound.frameWidth || video.videoWidth || 0,
          height: inbound.frameHeight || video.videoHeight || 0,
          fps: Number.isFinite(inbound.framesPerSecond) ? inbound.framesPerSecond : 0,
          rttMs: rttMs,
          bitrateMbps: bitrateMbps,
          lossPct: lossPct,
          framesDecoded: decoded,
          framesDropped: inbound.framesDropped || 0,
          ice: pc.iceConnectionState || "",
          conn: pc.connectionState || ""
        });
      } catch {}
    }, 1000);
  }

  async function handleCreateOffer(msg) {
    cleanupSession();

    const w = Math.max(2, 2 * Math.floor((msg.pixelWidth || 1920) / 2));
    const h = Math.max(2, 2 * Math.floor((msg.pixelHeight || 1080) / 2));
    const fps = msg.fps || 60;
    const hostCodecs = Array.isArray(msg.hostCodecs) ? msg.hostCodecs : [];
    hostSupportsH264 = hostCodecs.length === 0 || hostCodecs.includes("H264");
    activeCodecPref = msg.codec || "auto";

    pc = new RTCPeerConnection({ iceServers: [] });
    inputCh = pc.createDataChannel("input");
    inputCh.binaryType = "arraybuffer";
    mouseCh = pc.createDataChannel("mouse", { ordered: false, maxRetransmits: 0 });
    mouseCh.binaryType = "arraybuffer";

    inputCh.onmessage = (ev) => {
      if (ev.data instanceof ArrayBuffer) {
        if (ws && ws.readyState === WebSocket.OPEN) ws.send(ev.data);
      } else if (typeof ev.data === "string") {
        sendEvent({ event: "hostText", text: ev.data });
      }
    };

    mediaStream = new MediaStream();
    pc.ontrack = ({ track, receiver }) => {
      mediaStream.addTrack(track);
      if (track.kind === "video") {
        videoReceiver = receiver;
        applyPlayoutDelay(0);
        video.srcObject = mediaStream;
        video.muted = mutedPref;
        video.play().catch(() => {
          video.muted = true;
          video.play().catch(() => {});
        });
      }
    };

    pc.onconnectionstatechange = async () => {
      if (!pc) return;
      const st = pc.connectionState || "";
      const ice = pc.iceConnectionState || "";
      const diag = (st === "failed" || st === "disconnected" || ice === "failed") ? await collectIceSummary(pc) : "";
      sendEvent({ event: "connState", conn: st, ice: ice, diag: diag });
      if (st === "connected") {
        startTelemetryAndJitterTuning();
      }
    };
    pc.oniceconnectionstatechange = async () => {
      if (!pc) return;
      const st = pc.connectionState || "";
      const ice = pc.iceConnectionState || "";
      const diag = (ice === "failed" || ice === "disconnected") ? await collectIceSummary(pc) : "";
      sendEvent({ event: "connState", conn: st, ice: ice, diag: diag });
    };

    const videoTransceiver = pc.addTransceiver("video", { direction: "recvonly" });
    const caps = RTCRtpReceiver.getCapabilities?.("video")?.codecs || [];
    const hostHasHevc = hostCodecs.includes("H265");
    let targetCodec = "H264";
    if (activeCodecPref.toUpperCase() === "H265" && hostHasHevc) {
      targetCodec = "H265";
    } else if (activeCodecPref.toUpperCase() === "AUTO" && hostHasHevc) {
      if (await hasHardwareOrSmoothHevc(w, h, fps)) targetCodec = "H265";
    }

    if (caps.length && videoTransceiver.setCodecPreferences) {
      const wantHdr = !!msg.hdr && targetCodec === "H265";
      const rank = (c) => {
        const mime = c.mimeType.replace(/^video\//i, "").toUpperCase();
        const fmtp = (c.sdpFmtpLine || "").toLowerCase();
        if (mime !== targetCodec) return mime === "H264" ? 2 : 3;
        if (targetCodec === "H265" && wantHdr) return /(?:^|;)\s*profile-id=2(?:$|;)/.test(fmtp) ? 0 : 1;
        if (targetCodec === "H264") return (fmtp.includes("profile-level-id=6400") && fmtp.includes("packetization-mode=1")) ? 0 : 1;
        return 0;
      };
      videoTransceiver.setCodecPreferences([...caps].sort((a, b) => rank(a) - rank(b)));
    }

    if (msg.audio) {
      pc.addTransceiver("audio", { direction: "recvonly" });
    }

    const rawOffer = await pc.createOffer();
    const upgraded = upgradeVideoSdpLevels(rawOffer.sdp, w, h, fps);
    try {
      await pc.setLocalDescription({ type: "offer", sdp: upgraded.sdp });
    } catch {
      await pc.setLocalDescription(rawOffer);
    }

    sendEvent({
      event: "offerCreated",
      sdp: pc.localDescription.sdp,
      preferredCodec: targetCodec,
      hevcLevel: upgraded.hevcLevel || 0
    });
  }

  function connectBridge() {
    ws = new WebSocket(`ws://127.0.0.1:${wsPort}/?token=${encodeURIComponent(token)}`);
    ws.binaryType = "arraybuffer";

    ws.onmessage = async (ev) => {
      if (ev.data instanceof ArrayBuffer) {
        if (ev.data.byteLength < 2) return;
        const view = new Uint8Array(ev.data);
        const chan = view[0];
        const payload = ev.data.slice(1);
        if (chan === 0 && mouseCh && mouseCh.readyState === "open") {
          // Drop stale hover packet if kernel SCTP send buffer already has an unacked hover frame
          if ((mouseCh.bufferedAmount || 0) <= 64) {
            mouseCh.send(payload);
          }
        } else if (inputCh && inputCh.readyState === "open") {
          inputCh.send(payload);
        }
        return;
      }

      try {
        const msg = JSON.parse(ev.data);
        if (msg.cmd === "createOffer") {
          await handleCreateOffer(msg);
        } else if (msg.cmd === "setAnswer" && pc) {
          await pc.setRemoteDescription({ type: "answer", sdp: msg.sdp });
        } else if (msg.cmd === "sendControlText") {
          if (inputCh && inputCh.readyState === "open") inputCh.send(msg.text);
        } else if (msg.cmd === "setMuted") {
          mutedPref = !!msg.muted;
          video.muted = mutedPref;
          if (!mutedPref && video.paused && video.srcObject) video.play().catch(() => {});
        } else if (msg.cmd === "setScaleMode") {
          setScale(msg.mode);
        } else if (msg.cmd === "closeSession") {
          cleanupSession();
        }
      } catch (err) {
        sendEvent({ event: "error", context: "WebRTC Engine", error: String(err?.message || err) });
      }
    };

    ws.onclose = () => {
      setTimeout(connectBridge, 300);
    };
  }

  connectBridge();
})();
</script>
</body>
</html>
)HTML");
}
