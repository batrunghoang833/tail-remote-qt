#pragma once

#include "net/HostStore.h"
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QVBoxLayout>
#include <QWidget>

class TailRemoteApi;
class TailscaleDiscovery;

class HostHubWidget : public QWidget {
    Q_OBJECT

public:
    explicit HostHubWidget(HostStore *store, TailRemoteApi *api, TailscaleDiscovery *discovery,
                           const QString &inputBackendSummary, QWidget *parent = nullptr);

signals:
    void connectToHostRequested(const HostEntry &host);
    void openLogsRequested();

private slots:
    void rebuildHostCards();
    void onAddHostSubmitted();
    void saveUiToSettings();
    void updateLogsButtonBadge(int errorCount, int warningCount);

private:
    void loadSettingsToUi();

    HostStore *m_store = nullptr;
    TailRemoteApi *m_api = nullptr;
    TailscaleDiscovery *m_discovery = nullptr;

    QLineEdit *m_urlInput = nullptr;
    QLineEdit *m_nameInput = nullptr;
    QPushButton *m_logsBtn = nullptr;
    QPushButton *m_scanBtn = nullptr;
    QLabel *m_statusBanner = nullptr;
    QWidget *m_cardsContainer = nullptr;
    QVBoxLayout *m_cardsLayout = nullptr;

    // Settings controls (Moonlight-Qt style)
    QComboBox *m_codecCombo = nullptr;
    QComboBox *m_fpsCombo = nullptr;
    QComboBox *m_bitrateModeCombo = nullptr;
    QSlider *m_customBitrateSlider = nullptr;
    QLabel *m_customBitrateLabel = nullptr;
    QComboBox *m_windowModeCombo = nullptr;
    QComboBox *m_scaleModeCombo = nullptr;

    QCheckBox *m_hdrCheck = nullptr;
    QCheckBox *m_audioCheck = nullptr;
    QCheckBox *m_autoGrabCheck = nullptr;
    QCheckBox *m_confineCursorCheck = nullptr;
    QCheckBox *m_swapCtrlSuperCheck = nullptr;
    QCheckBox *m_clipboardSyncCheck = nullptr;
    QCheckBox *m_statsHudCheck = nullptr;
    QCheckBox *m_selfSignedTlsCheck = nullptr;

    bool m_loadingSettings = false;
};
