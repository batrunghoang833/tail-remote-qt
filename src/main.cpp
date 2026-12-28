#include "diag/DiagnosticLogger.h"
#include "net/HostStore.h"
#include "ui/MainWindow.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QIcon>
#include <QTimer>

int main(int argc, char *argv[]) {
    // Configure Chromium/libwebrtc flags BEFORE QApplication init:
    // 1. Disable WebRtcHideLocalIpsWithMdns so direct Tailscale (100.x.y.z) & LAN IPv4 ICE candidates connect instantly
    // 2. Enable platform hardware video decoding (D3D11 on Windows 11 x64/ARM64, VA-API/NVDEC on Linux) & HEVC WebRTC decode
    // 3. Allow low-latency audio playback without synthetic browser gesture prompts
    const QByteArray chromiumFlags = qgetenv("QTWEBENGINE_CHROMIUM_FLAGS");
#if defined(Q_OS_WIN)
    const QByteArray platformDecodeFlags =
        " --enable-features=D3D11VideoDecoder,PlatformHEVCDecoderSupport";
#else
    const QByteArray platformDecodeFlags =
        " --enable-features=VaapiVideoDecoder,VaapiVideoDecodeLinuxGL,AcceleratedVideoDecodeLinuxGL,PlatformHEVCDecoderSupport"
        " --disable-vulkan";
    if (qEnvironmentVariableIsEmpty("QTWEBENGINE_DISABLE_SANDBOX")) {
        // Ensures portable AppImage / unprivileged namespace Linux environments never fail spawning QtWebEngineProcess
        qputenv("QTWEBENGINE_DISABLE_SANDBOX", "1");
    }
#endif
    const QByteArray requiredFlags =
        " --autoplay-policy=no-user-gesture-required"
        " --ignore-gpu-blocklist"
        " --enable-gpu-rasterization" +
        platformDecodeFlags +
        " --disable-features=WebRtcHideLocalIpsWithMdns,HardwareMediaKeyHandling,GlobalMediaControls";
    qputenv("QTWEBENGINE_CHROMIUM_FLAGS", chromiumFlags + requiredFlags);

    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("tailremote-qt"));
    app.setApplicationDisplayName(QStringLiteral("TailRemote Qt"));
    app.setApplicationVersion(QStringLiteral("1.0.0"));
    app.setOrganizationName(QStringLiteral("TailRemoteQt"));
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral("tailremote-qt"),
                                       QIcon::fromTheme(QStringLiteral("tailremote"))));

    DiagnosticLogger::instance().initialize();

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Native Linux/Wayland/X11 Client for TailRemote with Moonlight-style Shortcut Grab & Low-Latency P2P Control"));
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption tokenOpt({QStringLiteral("t"), QStringLiteral("token")},
                                QStringLiteral("Access code or Direct Network token."),
                                QStringLiteral("token"));
    QCommandLineOption fullscreenOpt({QStringLiteral("f"), QStringLiteral("fullscreen")},
                                     QStringLiteral("Start stream immediately in fullscreen mode."));
    QCommandLineOption fpsOpt(QStringLiteral("fps"),
                              QStringLiteral("Target stream FPS (30, 60, 90, 120, 144)."),
                              QStringLiteral("fps"));
    QCommandLineOption bitrateOpt(QStringLiteral("bitrate"),
                                  QStringLiteral("Custom max bitrate in Mbps (1-150), or 0 for Auto Maxxing."),
                                  QStringLiteral("mbps"));
    QCommandLineOption codecOpt(QStringLiteral("codec"),
                                QStringLiteral("Preferred video codec (auto, H265, H264)."),
                                QStringLiteral("codec"));

    parser.addOption(tokenOpt);
    parser.addOption(fullscreenOpt);
    parser.addOption(fpsOpt);
    parser.addOption(bitrateOpt);
    parser.addOption(codecOpt);
    parser.addPositionalArgument(QStringLiteral("host"),
                                 QStringLiteral("Optional TailRemote host URL, MagicDNS hostname, or LAN IP to connect on startup."),
                                 QStringLiteral("[host]"));
    parser.process(app);

    // Apply any CLI overrides to StreamSettings prior to opening MainWindow
    {
        HostStore store;
        StreamSettings s = store.settings();
        bool changed = false;
        if (parser.isSet(fullscreenOpt)) {
            s.windowMode = QStringLiteral("fullscreen");
            changed = true;
        }
        if (parser.isSet(fpsOpt)) {
            const int fps = parser.value(fpsOpt).toInt();
            if (fps >= 15 && fps <= 240) {
                s.fps = fps;
                changed = true;
            }
        }
        if (parser.isSet(bitrateOpt)) {
            const int mbps = parser.value(bitrateOpt).toInt();
            if (mbps == 0) {
                s.bitrateMode = QStringLiteral("auto");
                changed = true;
            } else if (mbps > 0) {
                s.bitrateMode = QStringLiteral("custom");
                s.customBitrateMbps = qBound(1, mbps, 150);
                changed = true;
            }
        }
        if (parser.isSet(codecOpt)) {
            s.codec = parser.value(codecOpt);
            changed = true;
        }
        if (changed) {
            store.setSettings(s);
        }
    }

    MainWindow win;
    win.show();

    const QStringList posArgs = parser.positionalArguments();
    if (!posArgs.isEmpty()) {
        const QString hostArg = posArgs.first();
        const QString tokArg = parser.value(tokenOpt);
        QTimer::singleShot(50, &win, [&win, hostArg, tokArg]() {
            win.connectDirectlyToUrl(hostArg, tokArg);
        });
    }

    return app.exec();
}
