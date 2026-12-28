#pragma once

#include "net/HostStore.h"
#include <QMainWindow>
#include <QStackedWidget>

class ClipboardFileSync;
class HostHubWidget;
class NativeInputGrabber;
class PersistentCookieJar;
class StreamInputFilter;
class StreamSessionWidget;
class TailRemoteApi;
class TailscaleDiscovery;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    void connectDirectlyToUrl(const QString &rawUrl, const QString &tokenOverride = QString());

protected:
    void closeEvent(QCloseEvent *event) override;
    void changeEvent(QEvent *event) override;

private slots:
    void startStreamingHost(HostEntry host);
    void returnToHub();
    void toggleStreamFullscreen();
    void openLogViewer();

private:
    HostStore *m_store = nullptr;
    PersistentCookieJar *m_cookieJar = nullptr;
    TailRemoteApi *m_api = nullptr;
    TailscaleDiscovery *m_discovery = nullptr;
    ClipboardFileSync *m_clipboardSync = nullptr;
    NativeInputGrabber *m_nativeGrabber = nullptr;
    StreamInputFilter *m_inputFilter = nullptr;

    QStackedWidget *m_stack = nullptr;
    HostHubWidget *m_hubWidget = nullptr;
    StreamSessionWidget *m_streamWidget = nullptr;

    QByteArray m_hubGeometry;
    bool m_wasMaximizedBeforeStream = false;
};
