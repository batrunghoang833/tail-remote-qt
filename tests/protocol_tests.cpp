#include "diag/DiagnosticLogger.h"
#include "input/EvdevKeyMap.h"
#include "input/StreamInputFilter.h"
#include "input/TailRemoteProtocol.h"
#include "net/HostStore.h"
#include "net/TailRemoteApi.h"
#include "rtc/LocalRtcBridge.h"

#include <QApplication>
#include <QEventLoop>
#include <QFile>
#include <QKeyEvent>
#include <QTcpSocket>
#include <QTimer>
#include <QtEndian>
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
#if defined(Q_OS_LINUX)
#  include <linux/input-event-codes.h>
#endif

static void testBinaryInputEncoders() {
    // 1. Mouse Move (10 bytes)
    {
        const QByteArray pkt = TailRemoteProtocol::encodeMouseMove(0.5, 1.0, TailRemoteProtocol::ModCtrl, 42);
        assert(pkt.size() == 10);
        const auto *p = reinterpret_cast<const uint8_t *>(pkt.constData());
        assert(p[0] == 1);
        assert(p[1] == TailRemoteProtocol::ModCtrl);
        assert(qFromLittleEndian<uint16_t>(p + 2) == 32768);
        assert(qFromLittleEndian<uint16_t>(p + 4) == 65535);
        assert(qFromLittleEndian<uint32_t>(p + 6) == 42u);
    }

    // 2. Mouse Button Down/Up including Side Thumb buttons (11 bytes)
    {
        assert(TailRemoteProtocol::qtMouseButtonToDom(Qt::LeftButton) == 0);
        assert(TailRemoteProtocol::qtMouseButtonToDom(Qt::MiddleButton) == 1);
        assert(TailRemoteProtocol::qtMouseButtonToDom(Qt::RightButton) == 2);
        assert(TailRemoteProtocol::qtMouseButtonToDom(Qt::BackButton) == 3);
        assert(TailRemoteProtocol::qtMouseButtonToDom(Qt::ForwardButton) == 4);

        const QByteArray down = TailRemoteProtocol::encodeMouseButton(true, 3, 0.0, 0.25, TailRemoteProtocol::ModShift, 99);
        assert(down.size() == 11);
        const auto *p = reinterpret_cast<const uint8_t *>(down.constData());
        assert(p[0] == 2);
        assert(p[1] == TailRemoteProtocol::ModShift);
        assert(p[2] == 3);
        assert(qFromLittleEndian<uint16_t>(p + 3) == 0);
        assert(qFromLittleEndian<uint32_t>(p + 7) == 99u);
    }

    // 3. Wheel Scroll (15 bytes)
    {
        const QByteArray wheel = TailRemoteProtocol::encodeWheel(0.5, 0.5, -12.5f, 100.0f, 0, true);
        assert(wheel.size() == 15);
        const auto *p = reinterpret_cast<const uint8_t *>(wheel.constData());
        assert(p[0] == 4);
        assert(p[2] == 3); // pixel=1 | hasPos=2
        uint32_t dxBits = qFromLittleEndian<uint32_t>(p + 7);
        uint32_t dyBits = qFromLittleEndian<uint32_t>(p + 11);
        float dx = 0, dy = 0;
        std::memcpy(&dx, &dxBits, 4);
        std::memcpy(&dy, &dyBits, 4);
        assert(std::abs(dx - (-12.5f)) < 1e-4f);
        assert(std::abs(dy - 100.0f) < 1e-4f);
    }

    // 4. Key Down/Up (4 + len bytes)
    {
        const QByteArray keyPkt = TailRemoteProtocol::encodeKey(
            true, QByteArrayLiteral("MetaLeft"), TailRemoteProtocol::ModMeta, false);
        assert(keyPkt.size() == 12);
        const auto *p = reinterpret_cast<const uint8_t *>(keyPkt.constData());
        assert(p[0] == 5);
        assert(p[1] == TailRemoteProtocol::ModMeta);
        assert(p[2] == 0);
        assert(p[3] == 8);
        assert(keyPkt.mid(4) == QByteArrayLiteral("MetaLeft"));
    }

    // 5. Direct Unicode Text Injection (Vietnamese UTF-8)
    {
        const QString vn = QStringLiteral("Xin chào TailRemote Qt!");
        const QByteArray utf8 = vn.toUtf8();
        const QByteArray txtPkt = TailRemoteProtocol::encodeText(vn);
        assert(txtPkt.size() == 3 + utf8.size());
        const auto *p = reinterpret_cast<const uint8_t *>(txtPkt.constData());
        assert(p[0] == 7);
        assert(qFromLittleEndian<uint16_t>(p + 1) == static_cast<uint16_t>(utf8.size()));
        assert(txtPkt.mid(3) == utf8);
    }
}

static void testHostBinaryDecoders() {
    // Opcode 16: cursor-embedded
    {
        QByteArray raw(2, '\0');
        raw[0] = 16;
        raw[1] = 1;
        const auto m = TailRemoteProtocol::decodeHostBinaryMessage(raw);
        assert(m.type == TailRemoteProtocol::HostMessage::Type::CursorEmbedded);
        assert(m.flag == true);
    }

    // Opcode 17: cursor-shape
    {
        const QByteArray name("pointer");
        QByteArray raw;
        raw.append(static_cast<char>(17));
        raw.append(static_cast<char>(name.size()));
        raw.append(name);
        const auto m = TailRemoteProtocol::decodeHostBinaryMessage(raw);
        assert(m.type == TailRemoteProtocol::HostMessage::Type::CursorShape);
        assert(m.text == QStringLiteral("pointer"));
        assert(TailRemoteProtocol::cursorNameToQtShape(m.text) == Qt::PointingHandCursor);
    }

    // Opcode 18: inline clipboard text
    {
        const QByteArray txt = QStringLiteral("Copied từ máy từ xa").toUtf8();
        QByteArray raw(6, '\0');
        auto *p = reinterpret_cast<uint8_t *>(raw.data());
        p[0] = 18;
        p[1] = 0;
        qToLittleEndian<uint32_t>(static_cast<uint32_t>(txt.size()), p + 2);
        raw.append(txt);
        const auto m = TailRemoteProtocol::decodeHostBinaryMessage(raw);
        assert(m.type == TailRemoteProtocol::HostMessage::Type::ClipboardText);
        assert(m.flag == false);
        assert(m.text == QStringLiteral("Copied từ máy từ xa"));
    }

    // Opcode 19: clipboard-file
    {
        QByteArray raw(3 + 8 + 2 + 6 + 2 + 8, '\0');
        auto *p = reinterpret_cast<uint8_t *>(raw.data());
        p[0] = 19;
        qToLittleEndian<uint16_t>(1, p + 1);
        qToLittleEndian<uint32_t>(1048576u, p + 3);
        qToLittleEndian<uint32_t>(0u, p + 7);
        qToLittleEndian<uint16_t>(6, p + 11);
        std::memcpy(p + 13, "tok123", 6);
        qToLittleEndian<uint16_t>(8, p + 19);
        std::memcpy(p + 21, "demo.zip", 8);

        const auto m = TailRemoteProtocol::decodeHostBinaryMessage(raw);
        assert(m.type == TailRemoteProtocol::HostMessage::Type::ClipboardFiles);
        assert(m.files.size() == 1);
        assert(m.files[0].size == 1048576ull);
        assert(m.files[0].token == QStringLiteral("tok123"));
        assert(m.files[0].name == QStringLiteral("demo.zip"));
    }
}

static void testEvdevScancodesAndMoonlightChords() {
#if defined(Q_OS_LINUX)
    // Linux XKB native scancode = evdev + 8
    assert(EvdevKeyMap::xkbScanCodeToDomCode(KEY_ESC + 8) == QByteArrayLiteral("Escape"));
    assert(EvdevKeyMap::xkbScanCodeToDomCode(KEY_LEFTMETA + 8) == QByteArrayLiteral("MetaLeft"));
    assert(EvdevKeyMap::xkbScanCodeToDomCode(KEY_LEFTALT + 8) == QByteArrayLiteral("AltLeft"));
    assert(EvdevKeyMap::xkbScanCodeToDomCode(KEY_TAB + 8) == QByteArrayLiteral("Tab"));
    assert(EvdevKeyMap::xkbScanCodeToDomCode(KEY_W + 8) == QByteArrayLiteral("KeyW"));
    assert(EvdevKeyMap::xkbScanCodeToDomCode(KEY_F11 + 8) == QByteArrayLiteral("F11"));
#endif
    assert(EvdevKeyMap::applyCtrlSuperSwap(QByteArrayLiteral("ControlLeft"), true) == QByteArrayLiteral("MetaLeft"));
    assert(EvdevKeyMap::applyCtrlSuperSwap(QByteArrayLiteral("MetaRight"), true) == QByteArrayLiteral("ControlRight"));

    // Test Windows 11 PS/2 Set 1 scancode + VK mapping (x64 & ARM64)
    assert(EvdevKeyMap::winScanCodeToDomCode(0x5B, true, 0x5B) == QByteArrayLiteral("MetaLeft"));
    assert(EvdevKeyMap::winScanCodeToDomCode(0x5C, true, 0x5C) == QByteArrayLiteral("MetaRight"));
    assert(EvdevKeyMap::winScanCodeToDomCode(0x0F, false, 0x09) == QByteArrayLiteral("Tab"));
    assert(EvdevKeyMap::winScanCodeToDomCode(0x1C, true, 0x0D) == QByteArrayLiteral("NumpadEnter"));
    assert(EvdevKeyMap::winScanCodeToDomCode(0x1D, true, 0xA3) == QByteArrayLiteral("ControlRight"));
    assert(EvdevKeyMap::winScanCodeToDomCode(0x57, false, 0x7A) == QByteArrayLiteral("F11"));

    // Test StreamInputFilter forwarding Ctrl+W & Alt+Tab while triggering Moonlight Ctrl+Alt+Shift+Z cleanly
    QWidget dummyViewport;
    dummyViewport.resize(1920, 1080);

    StreamInputFilter filter;
    filter.setTargetViewport(&dummyViewport);
    filter.setStreamingActive(true);
    filter.setInputCaptured(true);

    QList<QByteArray> sentPackets;
    QList<StreamInputFilter::MoonlightAction> actions;
    QObject::connect(&filter, &StreamInputFilter::sendReliablePacket, [&sentPackets](const QByteArray &pkt) {
        sentPackets.append(pkt);
    });
    QObject::connect(&filter, &StreamInputFilter::moonlightActionTriggered,
                     [&actions](StreamInputFilter::MoonlightAction act) { actions.append(act); });

    // Verify Windows shell hook raw injection (Win key down/up)
    filter.injectRawDomKey(QByteArrayLiteral("MetaLeft"), true);
    filter.injectRawDomKey(QByteArrayLiteral("MetaLeft"), false);
    assert(sentPackets.size() == 2);
    assert(static_cast<uint8_t>(sentPackets[0][0]) == 5);
    assert(sentPackets[0].mid(4) == QByteArrayLiteral("MetaLeft"));
    assert(static_cast<uint8_t>(sentPackets[1][0]) == 6);
    sentPackets.clear();

    qApp->installEventFilter(&filter);

#if defined(Q_OS_LINUX)
    const quint32 scCtrl = KEY_LEFTCTRL + 8, scAlt = KEY_LEFTALT + 8, scShift = KEY_LEFTSHIFT + 8, scW = KEY_W + 8, scZ = KEY_Z + 8;
    const quint32 vkCtrl = 0, vkAlt = 0, vkShift = 0, vkW = 0, vkZ = 0;
#else
    const quint32 scCtrl = 0x1D, scAlt = 0x38, scShift = 0x2A, scW = 0x11, scZ = 0x2C;
    const quint32 vkCtrl = 0xA2, vkAlt = 0xA4, vkShift = 0xA0, vkW = 'W', vkZ = 'Z';
#endif

    // Send Ctrl+W -> should be forwarded to remote as ControlLeft down + KeyW down (NOT swallowed locally!)
    QKeyEvent ctrlDown(QEvent::KeyPress, Qt::Key_Control, Qt::ControlModifier, scCtrl, vkCtrl, 0);
    QKeyEvent wDown(QEvent::KeyPress, Qt::Key_W, Qt::ControlModifier, scW, vkW, 0);
    QKeyEvent wUp(QEvent::KeyRelease, Qt::Key_W, Qt::ControlModifier, scW, vkW, 0);
    QKeyEvent ctrlUp(QEvent::KeyRelease, Qt::Key_Control, Qt::NoModifier, scCtrl, vkCtrl, 0);
    QApplication::sendEvent(&dummyViewport, &ctrlDown);
    QApplication::sendEvent(&dummyViewport, &wDown);
    QApplication::sendEvent(&dummyViewport, &wUp);
    QApplication::sendEvent(&dummyViewport, &ctrlUp);

    assert(sentPackets.size() == 4);
    assert(sentPackets[1].mid(4) == QByteArrayLiteral("KeyW"));
    assert(actions.isEmpty());

    // Now press Ctrl + Alt + Shift + Z -> should release held remote modifiers and trigger ToggleGrab!
    sentPackets.clear();
    QKeyEvent cDown(QEvent::KeyPress, Qt::Key_Control, Qt::ControlModifier, scCtrl, vkCtrl, 0);
    QKeyEvent aDown(QEvent::KeyPress, Qt::Key_Alt, Qt::ControlModifier | Qt::AltModifier, scAlt, vkAlt, 0);
    QKeyEvent sDown(QEvent::KeyPress, Qt::Key_Shift, Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier, scShift, vkShift, 0);
    QKeyEvent zDown(QEvent::KeyPress, Qt::Key_Z, Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier, scZ, vkZ, 0);
    QApplication::sendEvent(&dummyViewport, &cDown);
    QApplication::sendEvent(&dummyViewport, &aDown);
    QApplication::sendEvent(&dummyViewport, &sDown);
    QApplication::sendEvent(&dummyViewport, &zDown);

    assert(actions.size() == 1);
    assert(actions[0] == StreamInputFilter::MoonlightAction::ToggleGrab);
    // 3 modifier downs + 3 automatic modifier ups (opcode 6) so remote host never has stuck Ctrl+Alt+Shift!
    assert(sentPackets.size() == 6);
    assert(static_cast<uint8_t>(sentPackets[3][0]) == 6);
    assert(static_cast<uint8_t>(sentPackets[4][0]) == 6);
    assert(static_cast<uint8_t>(sentPackets[5][0]) == 6);

    qApp->removeEventFilter(&filter);
}

static void testUrlNormalizationAndWol() {
    QString tok;
    const QString norm1 = HostStore::normalizeHostUrl(QStringLiteral("https://My-PC.tail123.ts.net:7443/?token=AB12CD"), &tok);
    assert(norm1 == QStringLiteral("https://my-pc.tail123.ts.net:7443"));
    assert(tok == QStringLiteral("AB12CD"));

    const QString norm2 = HostStore::normalizeHostUrl(QStringLiteral("192.168.1.88"));
    assert(norm2 == QStringLiteral("http://192.168.1.88:7442"));

    const QString norm3 = HostStore::normalizeHostUrl(QStringLiteral("workstation.tail99.ts.net"));
    assert(norm3 == QStringLiteral("https://workstation.tail99.ts.net:7443"));

    const QByteArray wol = TailRemoteApi::buildMagicPacket(QStringLiteral("AA:BB:CC:DD:EE:FF"));
    assert(wol.size() == 102);
    for (int i = 0; i < 6; ++i) {
        assert(static_cast<uint8_t>(wol[i]) == 0xFF);
    }
    assert(static_cast<uint8_t>(wol[6]) == 0xAA);
    assert(static_cast<uint8_t>(wol[11]) == 0xFF);
    assert(static_cast<uint8_t>(wol[96]) == 0xAA);
    assert(static_cast<uint8_t>(wol[101]) == 0xFF);
}

static void testLocalRtcBridgeHttpSecurity() {
    LocalRtcBridge bridge;
    assert(bridge.start());
    const QUrl url = bridge.enginePageUrl();
    assert(url.host() == QStringLiteral("127.0.0.1"));
    assert(url.port() > 0);

    // 1. Valid secret token -> HTTP 200 OK
    {
        QTcpSocket sock;
        QByteArray resp;
        QEventLoop loop;
        QObject::connect(&sock, &QTcpSocket::connected, [&]() {
            const QByteArray req = "GET " + url.path().toUtf8() + "?" + url.query().toUtf8() + " HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n";
            sock.write(req);
        });
        QObject::connect(&sock, &QTcpSocket::readyRead, [&]() {
            resp.append(sock.readAll());
        });
        QObject::connect(&sock, &QTcpSocket::disconnected, &loop, &QEventLoop::quit);
        QTimer::singleShot(2000, &loop, &QEventLoop::quit);
        sock.connectToHost(QStringLiteral("127.0.0.1"), static_cast<quint16>(url.port()));
        loop.exec();

        assert(resp.startsWith("HTTP/1.1 200 OK"));
        assert(resp.contains("RTCPeerConnection"));
    }

    // 2. Missing token -> HTTP 403 Forbidden
    {
        QTcpSocket sock;
        QByteArray resp;
        QEventLoop loop;
        QObject::connect(&sock, &QTcpSocket::connected, [&]() {
            sock.write("GET /engine.html HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
        });
        QObject::connect(&sock, &QTcpSocket::readyRead, [&]() {
            resp.append(sock.readAll());
        });
        QObject::connect(&sock, &QTcpSocket::disconnected, &loop, &QEventLoop::quit);
        QTimer::singleShot(2000, &loop, &QEventLoop::quit);
        sock.connectToHost(QStringLiteral("127.0.0.1"), static_cast<quint16>(url.port()));
        loop.exec();

        assert(resp.startsWith("HTTP/1.1 403 Forbidden"));
    }
}

static void testDiagnosticLoggerAndRedaction() {
    DiagnosticLogger &logger = DiagnosticLogger::instance();
    logger.initialize();

    // Verify secret redaction in URLs, JSON bodies, and cookies
    const QString dirty = QStringLiteral(
        "POST https://pc.ts.net:7443/api/auth?token=SECRET123 body={\"password\":\"myPass!\",\"token\":\"ABCDEF\"} Set-Cookie: tr_auth=xyz987; HttpOnly");
    const QString clean = DiagnosticLogger::redactSensitive(dirty);
    assert(!clean.contains(QLatin1String("SECRET123")));
    assert(!clean.contains(QLatin1String("myPass!")));
    assert(!clean.contains(QLatin1String("ABCDEF")));
    assert(!clean.contains(QLatin1String("xyz987")));
    assert(clean.contains(QLatin1String("<REDACTED>")));

    logger.setSessionContext(QStringLiteral("https://pc.ts.net:7443/?token=HIDE_ME"), QStringLiteral("linux"), QStringLiteral("connected"));
    logger.warn(QStringLiteral("TEST"), QStringLiteral("Sample warning with token=SHOULD_NOT_LEAK"));
    logger.error(QStringLiteral("TEST"), QStringLiteral("Sample error for feedback report"));

    // Verify log file was written on disk and contains no leaked secrets
    QFile latestFile(logger.latestLogPath());
    assert(latestFile.exists());
    assert(latestFile.open(QIODevice::ReadOnly));
    const QString diskLog = QString::fromUtf8(latestFile.readAll());
    assert(!diskLog.contains(QLatin1String("SHOULD_NOT_LEAK")));
    assert(diskLog.contains(QLatin1String("Sample error for feedback report")));

    // Verify Markdown feedback report generation
    const QString report = logger.buildFeedbackReport(50);
    assert(report.contains(QLatin1String("### TailRemote Qt — Diagnostic Feedback Report")));
    assert(report.contains(QLatin1String("#### Warnings & Errors")));
    assert(!report.contains(QLatin1String("HIDE_ME")));
    assert(!report.contains(QLatin1String("SHOULD_NOT_LEAK")));
}

int main(int argc, char *argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);

    testBinaryInputEncoders();
    testHostBinaryDecoders();
    testEvdevScancodesAndMoonlightChords();
    testUrlNormalizationAndWol();
    testLocalRtcBridgeHttpSecurity();
    testDiagnosticLoggerAndRedaction();

    std::cout << "ALL TAILREMOTE-QT PROTOCOL & INPUT SELF-TESTS PASSED!" << std::endl;
    return 0;
}
