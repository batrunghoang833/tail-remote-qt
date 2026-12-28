#include "ui/MainWindow.h"
#include "input/StreamInputFilter.h"
#include "net/ClipboardFileSync.h"
#include "net/PersistentCookieJar.h"
#include "net/TailRemoteApi.h"
#include "net/TailscaleDiscovery.h"
#include "platform/NativeInputGrabber.h"
#include "ui/HostHubWidget.h"
#include "ui/LogViewerDialog.h"
#include "ui/StreamSessionWidget.h"

#include <QApplication>
#include <QCloseEvent>
#include <QTimer>

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent) {
    setWindowTitle(QStringLiteral("TailRemote Qt"));
    resize(1160, 720);
    setMinimumSize(860, 560);

    m_store = new HostStore(this);
    m_cookieJar = new PersistentCookieJar(HostStore::configDirPath() + QStringLiteral("/cookies.txt"), this);
    m_api = new TailRemoteApi(m_cookieJar, this);
    m_api->setAllowSelfSignedTls(m_store->settings().allowSelfSignedTls);

    m_discovery = new TailscaleDiscovery(m_store, m_api, this);
    m_clipboardSync = new ClipboardFileSync(m_api, this);
    m_nativeGrabber = new NativeInputGrabber(this);
    m_inputFilter = new StreamInputFilter(this);

    qApp->installEventFilter(m_inputFilter);

    m_stack = new QStackedWidget(this);
    setCentralWidget(m_stack);

    m_hubWidget = new HostHubWidget(m_store, m_api, m_discovery, m_nativeGrabber->backendSummary(), m_stack);
    m_streamWidget = new StreamSessionWidget(m_store, m_api, m_clipboardSync, m_nativeGrabber, m_inputFilter, m_stack);

    m_stack->addWidget(m_hubWidget);
    m_stack->addWidget(m_streamWidget);
    m_stack->setCurrentWidget(m_hubWidget);

    connect(m_hubWidget, &HostHubWidget::connectToHostRequested, this, &MainWindow::startStreamingHost);
    connect(m_hubWidget, &HostHubWidget::openLogsRequested, this, &MainWindow::openLogViewer);
    connect(m_streamWidget, &StreamSessionWidget::sessionEnded, this, &MainWindow::returnToHub);
    connect(m_streamWidget, &StreamSessionWidget::requestToggleFullscreen, this, &MainWindow::toggleStreamFullscreen);
    connect(m_streamWidget, &StreamSessionWidget::requestOpenLogViewer, this, &MainWindow::openLogViewer);
    connect(m_streamWidget, &StreamSessionWidget::windowTitleUpdated, this, &QWidget::setWindowTitle);

    QTimer::singleShot(150, m_discovery, &TailscaleDiscovery::refreshAll);
}

MainWindow::~MainWindow() {
    qApp->removeEventFilter(m_inputFilter);
}

void MainWindow::connectDirectlyToUrl(const QString &rawUrl, const QString &tokenOverride) {
    HostEntry entry = m_store->upsertManualHost(rawUrl);
    if (entry.baseUrl.isEmpty()) {
        return;
    }
    if (!tokenOverride.isEmpty()) {
        entry.savedToken = tokenOverride;
        m_store->setHostSavedToken(entry.baseUrl, tokenOverride);
    }
    startStreamingHost(entry);
}

void MainWindow::startStreamingHost(HostEntry host) {
    m_hubGeometry = saveGeometry();
    m_wasMaximizedBeforeStream = isMaximized();

    m_stack->setCurrentWidget(m_streamWidget);

    const QString winMode = m_store->settings().windowMode;
    if (winMode == QLatin1String("fullscreen")) {
        showFullScreen();
        m_streamWidget->syncFullscreenUi(true);
    } else if (winMode == QLatin1String("borderless")) {
        showMaximized();
        m_streamWidget->syncFullscreenUi(false);
    } else {
        m_streamWidget->syncFullscreenUi(isFullScreen());
    }

    m_streamWidget->startSession(host);
}

void MainWindow::returnToHub() {
    m_nativeGrabber->releaseAll();
    setWindowTitle(QStringLiteral("TailRemote Qt"));
    m_stack->setCurrentWidget(m_hubWidget);

    if (isFullScreen()) {
        if (m_wasMaximizedBeforeStream) {
            showMaximized();
        } else {
            showNormal();
            if (!m_hubGeometry.isEmpty()) {
                restoreGeometry(m_hubGeometry);
            }
        }
    }
    m_discovery->refreshAll();
}

void MainWindow::toggleStreamFullscreen() {
    if (isFullScreen()) {
        showNormal();
        m_streamWidget->syncFullscreenUi(false);
    } else {
        showFullScreen();
        m_streamWidget->syncFullscreenUi(true);
    }
    QTimer::singleShot(80, m_streamWidget, &StreamSessionWidget::reapplyNativeGrabIfNeeded);
}

void MainWindow::openLogViewer() {
    if (m_inputFilter) {
        m_inputFilter->releaseAllRemoteInputs();
    }
    if (m_nativeGrabber) {
        m_nativeGrabber->releaseAll();
    }

    LogViewerDialog dlg(this);
    dlg.exec();

    if (m_streamWidget && m_streamWidget->isSessionActive()) {
        QTimer::singleShot(40, m_streamWidget, &StreamSessionWidget::reapplyNativeGrabIfNeeded);
    }
}

void MainWindow::changeEvent(QEvent *event) {
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::ActivationChange && isActiveWindow() && m_streamWidget && m_streamWidget->isSessionActive()) {
        QTimer::singleShot(30, m_streamWidget, &StreamSessionWidget::reapplyNativeGrabIfNeeded);
    }
}

void MainWindow::closeEvent(QCloseEvent *event) {
    if (m_streamWidget && m_streamWidget->isSessionActive()) {
        m_streamWidget->stopSession(false);
    }
    QMainWindow::closeEvent(event);
}
