#include "main_window.h"
#include "video_grid.h"
#include "camera_tree.h"
#include "playback_view.h"
#include "ai_search_view.h"
#include "event_log_view.h"
#include "record_schedule_view.h"
#include "snapshot.h"
#include <QDesktopServices>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include "ptz_control.h"
#include "device_manage_widget.h"
#include "add_camera_dialog.h"
#include "stream_manager.h"
#include "app_theme.h"
#include "onvif_gateway.h"
#include "system_settings_widget.h"
#include "app_settings.h"
#include "user_account.h"
#include "engine_client.h"
#include "engine_connect_dialog.h"
#include "engine_settings_mirror.h"
#include "remote_device_registry.h"
#include "engine_camera_editor.h"
#include "remote_onvif_client.h"
#include "remote_device_discovery.h"
#include "discovery_gateway.h"
#include "api_json.h"
#include "camera_event.h"

#include <QMenuBar>
#include <QMenu>
#include <QAction>
#include <QActionGroup>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QSettings>
#include <QApplication>
#include <QStandardPaths>
#include <QDir>
#include <QPushButton>
#include <QFrame>
#include <QLabel>
#include <QListWidget>
#include <QResizeEvent>
#include <QSplitter>
#include <QLineEdit>
#include <QStatusBar>
#include <QPainter>
#include <QShortcut>
#include <QScopedValueRollback>
#include <QDebug>
#include <iostream>

MainWindow::MainWindow(const QString& engineUrl, QWidget* parent)
    : QMainWindow(parent)
    , m_engineClient(std::make_unique<EngineClient>())
    , m_remoteRegistry(std::make_unique<RemoteDeviceRegistry>(m_engineClient.get()))
    , m_streamManager(std::make_unique<StreamManager>(m_remoteRegistry.get(), m_engineClient.get(), this))
    , m_cameraEditor(std::make_unique<EngineCameraEditor>(m_engineClient.get()))
    , m_onvifClient(std::make_unique<RemoteOnvifClient>(m_engineClient.get()))
    , m_deviceDiscovery(std::make_unique<RemoteDeviceDiscovery>(m_engineClient.get()))
{
    setMinimumSize(1280, 720);
    resize(1600, 900);

    applyDarkTheme();
    setupUi();
    setupConnections();
    loadSettings();

    // 수정 대화상자의 미리보기(비밀번호를 다시 넣지 않았을 때)는 엔진의 중계를 쓴다.
    AddCameraDialog::setPreviewEngine(m_engineClient.get());
    AddCameraDialog::setGroupDirectory(m_remoteRegistry.get());

    m_cameraTree->setManagers(m_remoteRegistry.get(), m_cameraEditor.get(), m_streamManager.get());
    m_deviceManageWidget->setCameraEditor(m_cameraEditor.get());
    m_recordSchedulePage->setManagers(m_remoteRegistry.get(), m_cameraEditor.get());

    // 엔진에 붙는다. 인증은 아직 쓰지 않으므로 주소만으로 바로 붙고, 엔진이 아직 안 떠 있으면 뜰 때까지 시도한다.
    m_aiAlertButton = new QPushButton(this);
    m_aiAlertButton->setFlat(true);
    m_aiAlertButton->setCursor(Qt::PointingHandCursor);
    m_aiAlertButton->setToolTip(tr("main_window.ai_alert_hint"));
    m_aiAlertButton->hide();
    statusBar()->addPermanentWidget(m_aiAlertButton);
    connect(m_aiAlertButton, &QPushButton::clicked, this, &MainWindow::onAiAlertClicked);
    // 알림 목록: 상태 표시줄 바로 위, 오른쪽에 펼쳐진다.
    m_aiAlertPanel = new QFrame(this);
    m_aiAlertPanel->setObjectName("aiAlertPanel");
    m_aiAlertPanel->setStyleSheet("QFrame#aiAlertPanel { background: #2d2d30; border: 1px solid #ffaa00; }");
    auto* alertLayout = new QVBoxLayout(m_aiAlertPanel);
    alertLayout->setContentsMargins(8, 6, 8, 8);
    alertLayout->setSpacing(4);
    auto* alertTitle = new QLabel(tr("main_window.ai_alert_panel_title"), m_aiAlertPanel);
    alertTitle->setStyleSheet("color: #ffaa00; font-weight: bold;");
    alertLayout->addWidget(alertTitle);
    m_aiAlertList = new QListWidget(m_aiAlertPanel);
    m_aiAlertList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_aiAlertList->setTextElideMode(Qt::ElideRight);
    alertLayout->addWidget(m_aiAlertList);
    m_aiAlertPanel->hide();
    connect(m_aiAlertList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        playAiAlert(m_aiAlertList->row(item));
    });
    connect(m_aiAlertList, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
        playAiAlert(m_aiAlertList->row(item));
    });
    auto* alertEscape = new QShortcut(QKeySequence(Qt::Key_Escape), m_aiAlertPanel);
    alertEscape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(alertEscape, &QShortcut::activated, this, [this]() { showAiAlertPanel(false); });
    // 이상 상황(ai:Analysis/Anomaly)이 저장되면 엔진이 event.camera 로 알린다. 접속해 있는 동안의 것만 오므로
    // 접속할 때마다 최근 24시간의 것을 따로 읽는다 (loadAiAlerts).
    connect(m_engineClient.get(), &EngineClient::connected, this, &MainWindow::loadAiAlerts);
    connect(m_engineClient.get(), &EngineClient::eventReceived, this, [this](const QString& type, const QJsonObject& data) {
        if (type != "event.camera") {
            return;
        }
        const CameraEvent event = ApiJson::cameraEventFromJson(data);
        if (event.topic.startsWith("ai:Analysis/Anomaly") && event.time.isValid()) {
            onAiAlert(event);
        } else if (event.topic == "sys:Storage/Full") {
            statusBar()->showMessage(tr("main_window.storage_full").arg(event.data), 30000);
        } else if (event.topic == "sys:Recording/Failed" || event.topic == "sys:Recording/Resumed") {
            // 카메라는 연결되어 있는데 녹화 파일을 쓰지 못한다: 라이브는 멀쩡해 보이므로 꼭 알려야 한다.
            const CameraInfo camera = m_remoteRegistry->getCamera(event.cameraId);
            const QString name = camera.name.isEmpty() ? camera.ip : camera.name;
            if (!camera.id.isEmpty()) {
                statusBar()->showMessage(event.topic.endsWith("Failed")
                                             ? tr("main_window.recording_failed").arg(name, event.data)
                                             : tr("main_window.recording_resumed").arg(name), 30000);
            }
        } else if (event.topic == "sys:Camera/Disconnected" || event.topic == "sys:Camera/Connected") {
            // 녹화 중인 카메라가 끊기거나 다시 붙었다: 상태 표시줄에 잠깐 알린다 (기록은 이벤트 탭에 남는다).
            const CameraInfo camera = m_remoteRegistry->getCamera(event.cameraId);
            const QString name = camera.name.isEmpty() ? camera.ip : camera.name;
            if (!camera.id.isEmpty()) {
                statusBar()->showMessage(event.topic.endsWith("Disconnected")
                                             ? tr("main_window.camera_disconnected").arg(name, event.data)
                                             : tr("main_window.camera_reconnected").arg(name), 15000);
            }
        }
    });
    // PTZ 패널: 라이브 칸의 메뉴에서 연다. 카메라가 지워지면 닫고, 이름이 바뀌면 제목을 고친다.
    m_ptzPanel = new PtzControl(m_engineClient.get(), this);
    m_ptzPanel->hide();
    connect(m_ptzPanel, &PtzControl::closeRequested, this, &MainWindow::closePtz);
    connect(m_remoteRegistry.get(), &CameraDirectory::cameraRemoved, this, [this](const QString& id) {
        if (m_ptzPanel->cameraId() == id) {
            closePtz();
        }
    });
    connect(m_remoteRegistry.get(), &CameraDirectory::cameraUpdated, this, [this](const QString& id) {
        if (m_ptzPanel->cameraId() == id) {
            m_ptzPanel->setCameraName(m_remoteRegistry->getCamera(id).name);
        }
    });
    // 다른 탭으로 가면 닫는다 (라이브 화면을 보면서 쓰는 것이다).
    connect(m_stackedWidget, &QStackedWidget::currentChanged, this, [this]() {
        if (m_stackedWidget->currentWidget() != m_liveGrid) {
            closePtz();
        }
    });
    m_engineStatusLabel = new QPushButton(this);
    m_engineStatusLabel->setFlat(true);
    m_engineStatusLabel->setCursor(Qt::PointingHandCursor);
    statusBar()->addPermanentWidget(m_engineStatusLabel);
    connect(m_engineStatusLabel, &QPushButton::clicked, this, &MainWindow::onChangeEngine);
    // 엔진이 주인인 설정(시스템 이름, 검색 프로토콜, RTSP 전송 방식 등)은 엔진의 값을 쓴다. 엔진이 다른 PC 여도 맞는다.
    m_engineSettings = new EngineSettingsMirror(m_engineClient.get(), this);
    connect(m_engineSettings, &EngineSettingsMirror::updated, this, &MainWindow::updateWindowTitle);
    connect(m_engineClient.get(), &EngineClient::stateChanged, this, &MainWindow::updateEngineStatus);
    connect(m_engineClient.get(), &EngineClient::connectFailed, this, [this](const ApiResult& error) {
        // 다시 시도해도 소용없는 실패(버전 불일치 등)만 여기로 온다.
        m_engineStatusLabel->setToolTip(QString("%1: %2").arg(error.errorCode, error.errorMessage));
    });
    connect(m_cameraEditor.get(), &CameraEditor::failed, this, [this](const QString& code, const QString& message) {
        QMessageBox::warning(this, windowTitle(), tr("main_window.camera_change_failed").arg(code, message));
    });

    // 실행 옵션 --live: 목록을 처음 받았을 때 한 번만 연다.
    connect(m_remoteRegistry.get(), &RemoteDeviceRegistry::loaded, this, [this]() {
        refreshAiAlertButton();   // 알림이 카메라 목록보다 먼저 왔으면 이름 대신 id 가 적혀 있다
        // 지난번에 보던 라이브 배치를 되살린다 (엔진마다 한 번. 같은 엔진에 다시 붙은 것이면 그대로 둔다).
        if (m_liveViewEngine != m_engineClient->serverUrl().toString()) {
            restoreLiveView();
        }
        if (m_startupRecordSchedule) {
            m_startupRecordSchedule = false;
            onShowRecordSchedule();
            m_recordSchedulePage->showSampleForTesting();
        }
        if (m_startupEvents >= 0) {
            onShowEvents();
            m_eventLogView->saveCsvWhenLoaded(m_startupEventsCsv);
            m_eventLogView->showPeriod(m_startupEvents);
            m_startupEvents = -1;
        }
        if (m_startupSearch) {
            m_startupSearch = false;
            onShowAiSearch();
            m_aiSearchView->setSortByRelevance(m_startupSearchByRelevance);
            m_aiSearchView->setDetailCaptureAtStartup(m_startupSearchCapture);
            if (m_startupSearchIsQuestion) {
                m_aiSearchView->askNow(m_startupSearchKeyword);
            } else {
                m_aiSearchView->searchNow(m_startupSearchKeyword);
            }
        }
        const QString playbackSpec = m_startupPlayback;
        m_startupPlayback.clear();
        const int at = playbackSpec.lastIndexOf('@');
        if (at > 0) {
            const QString want = playbackSpec.left(at);
            const QDateTime time = QDateTime::fromString(playbackSpec.mid(at + 1), Qt::ISODateWithMs);
            const QList<CameraInfo> all = m_remoteRegistry->getAllCameras();
            for (const CameraInfo& camera : all) {
                if (camera.id == want || camera.name == want) {
                    onShowPlayback();
                    QStringList companions;
                    for (const QString& wantWith : std::as_const(m_startupCompanions)) {
                        for (const CameraInfo& other : all) {
                            if (other.id == wantWith || other.name == wantWith) {
                                companions.append(other.id);
                                break;
                            }
                        }
                    }
                    if (m_startupExport.isEmpty()) {
                        m_playbackView->startAt(camera.id, time);
                        m_playbackView->setCompanions(companions);
                        if (m_hasStartupBookmark) {
                            m_hasStartupBookmark = false;
                            QTimer::singleShot(4000, m_playbackView, [this]() { m_playbackView->addBookmark(m_startupBookmark); });
                        }
                        m_playbackView->setTimelineSpanMinutes(m_startupTimelineMinutes);
                    } else if (m_startupExportSeconds > 0) {
                        m_playbackView->exportRange(camera.id, time, time.addSecs(m_startupExportSeconds), m_startupExport,
                                                    companions);
                    } else {
                        m_playbackView->exportAt(camera.id, time, m_startupExport);
                    }
                    break;
                }
            }
        }
        if (m_hasStartupLiveGroup) {
            m_hasStartupLiveGroup = false;
            showGroupInLive(m_startupLiveGroup);
        }
        const QStringList wanted = m_startupLive;
        m_startupLive.clear();
        const QList<CameraInfo> cameras = m_remoteRegistry->getAllCameras();
        for (const QString& want : wanted) {
            for (const CameraInfo& camera : cameras) {
                if (camera.id == want || camera.name == want) {
                    startLiveStream(camera.id, -1);
                    break;
                }
            }
        }
        const QString ptzWanted = m_startupPtz;
        m_startupPtz.clear();
        for (const CameraInfo& camera : cameras) {
            if (!ptzWanted.isEmpty() && (camera.id == ptzWanted || camera.name == ptzWanted)) {
                if (!m_liveGrid->hasStream(camera.id)) {
                    startLiveStream(camera.id, -1);
                }
                m_ptzPanel->holdRightForTesting(m_startupPtzHold * 1000);
                openPtzFor(camera.id);
                break;
            }
        }
    });

    m_engineClient->setServerUrl(QUrl(engineUrl.isEmpty() ? AppSettings().engineUrl() : engineUrl));
    m_engineClient->setRetryFirstConnect(true);
    // 지금 화면이 쓰는 알림은 카메라 목록, 장치 검색 결과, 설정 변경, 카메라 이벤트(event.camera: 재생 탭의
    // 타임라인 표시와 이상 상황 알림)다. 나머지는 받지 않는다.
    m_engineClient->setEventTopics({"camera.*", "discovery.*", "settings.*", "event.*"});
    m_playbackView->setEngine(m_engineClient.get(), m_remoteRegistry.get());
    m_aiSearchView->setEngine(m_engineClient.get(), m_remoteRegistry.get());
    m_eventLogView->setEngine(m_engineClient.get(), m_remoteRegistry.get());
    connect(m_eventLogView, &EventLogView::playbackRequested, this, [this](const QString& cameraId, const QDateTime& time) {
        onShowPlayback();
        m_playbackView->startAt(cameraId, time);
    });
    // 검색 결과를 누르면 재생 탭에서 그 시각부터 본다.
    connect(m_aiSearchView, &AiSearchView::playbackRequested, this, [this](const QString& cameraId, const QDateTime& time) {
        onShowPlayback();
        m_playbackView->startAt(cameraId, time);
    });
    updateEngineStatus();
    m_engineClient->connectToEngine();

    // 설정과 사용자는 엔진에 있다. 붙어 있지 않으면 설정 화면이 알아서 잠근다.
    m_settingsWidget->setEngineClient(m_engineClient.get());
    updateWindowTitle();
}

void MainWindow::setCurrentUser(const UserAccount& user) {
    m_currentUserName = user.username;
    m_adminAccess = user.isAdministrator();

    m_settingsWidget->setCurrentUser(user);
    m_deviceManageBtn->setEnabled(m_adminAccess);
    m_settingsBtn->setEnabled(m_adminAccess);
    m_cameraTree->setDeviceEditingAllowed(m_adminAccess);
    m_recordSchedulePage->setEditingAllowed(m_adminAccess);
    if (!m_adminAccess) {
        const QString tip = tr("main_window.administrator_only_tab");
        m_deviceManageBtn->setToolTip(tip);
        m_settingsBtn->setToolTip(tip);
    }
    updateWindowTitle();
    qInfo() << "MainWindow: current user" << user.username << "admin access:" << m_adminAccess;
}

void MainWindow::updateWindowTitle() {
    QString title = "VMS - Video Management System";
    const QString systemName = AppSettings().systemName();
    if (!systemName.isEmpty()) {
        title = systemName + " - " + title;
    }
    if (!m_currentUserName.isEmpty()) {
        title += QString(" [%1]").arg(m_currentUserName);
    }
    setWindowTitle(title);
}

void MainWindow::onSettingsApplied() {
    updateWindowTitle();
    statusBar()->showMessage(tr("main_window.system_settings_saved"), 3000);
}

MainWindow::~MainWindow() {
    saveLiveView();
    m_closing = true;
    saveSettings();
    m_engineClient->disconnectFromEngine();
}

void MainWindow::updateEngineStatus() {
    const QString address = QString("%1:%2").arg(m_engineClient->serverUrl().host())
                                            .arg(m_engineClient->serverUrl().port(80));
    QString text;
    QString color;
    switch (m_engineClient->state()) {
    case EngineClient::State::Connected:
        text = tr("main_window.engine_connected").arg(address);
        color = "#00c853";
        break;
    case EngineClient::State::Connecting:
    case EngineClient::State::Reconnecting:
        text = tr("main_window.engine_connecting").arg(address);
        color = "#ffb300";
        break;
    case EngineClient::State::Disconnected:
        text = tr("main_window.engine_disconnected").arg(address);
        color = "#f44336";
        break;
    }
    m_engineStatusLabel->setText(text);
    m_engineStatusLabel->setStyleSheet(QString("QPushButton { color: %1; padding: 0 8px; border: none; }").arg(color));
    if (m_engineClient->state() != EngineClient::State::Disconnected) {
        m_engineStatusLabel->setToolTip(tr("main_window.engine_change_hint"));
    }
}

namespace {
const char kAiAlertTopic[] = "ai:Analysis/Anomaly";
const int kMaxAiAlerts = 50;          // 목록에 두는 수
const int kAiAlertHours = 24;         // 목록에 두는 기간
const int kAiAlertCellSeconds = 30;          // 라이브 칸에 빨갛게 표시해 두는 시간
const int kAiAlertTurnHoldSeconds = 10;      // 알림으로 넘긴 페이지는 적어도 이만큼 보여 준다 (그사이의 다른 알림은 칸 표시만)
const int kAiAlertCellMaxAgeSeconds = 300;   // 이보다 오래된 알림은 칸에 표시하지 않는다
}

// 이상 상황 알림. 상태 표시줄의 단추는 새 알림이 있으면 "⚠ 카메라  시각  이유 (외 N건)" (주황), 없으면
// "AI 알림 N" (회색)이고, 누르면 최근 24시간의 목록이 펼쳐진다. 같은 상황이 이어지는 동안에는 엔진이 한 번만
// 보낸다 (analysis/eventRepeatSeconds).
// TODO(analyzer): 실제 모델의 이상 상황 판정이 얼마나 잦고 정확한지 본 뒤에 소리, 카메라별 끄기를 정한다.
void MainWindow::onAiAlert(const CameraEvent& event) {
    for (const CameraEvent& known : m_aiAlerts) {
        if (known.id == event.id) {
            return;
        }
    }
    // 최근 것부터 둔다. 분석이 밀려 있으면 늦게 온 알림의 시각이 더 이를 수 있다.
    int at = 0;
    while (at < m_aiAlerts.size() && m_aiAlerts.at(at).time > event.time) {
        ++at;
    }
    m_aiAlerts.insert(at, event);
    while (m_aiAlerts.size() > kMaxAiAlerts) {
        m_aiAlerts.removeLast();
    }
    ++m_aiAlertCount;
    refreshAiAlertButton();
    // 그 카메라가 라이브에 올라 있으면 칸에도 잠깐 표시한다 (전체 화면에서는 상태 표시줄이 보이지 않는다).
    // 오래된 것(분석이 밀렸거나 다시 붙으면서 온 것)은 목록에만 둔다.
    if (event.time.secsTo(QDateTime::currentDateTimeUtc()) < kAiAlertCellMaxAgeSeconds) {
        m_liveGrid->setAlert(event.cameraId,
                             QString("\u26A0 %1  %2").arg(event.time.toLocalTime().toString("HH:mm:ss"), event.data.simplified()),
                             kAiAlertCellSeconds);
        // 순환 보기 중(감시 화면으로 쓰는 중)이면 알림이 난 카메라의 페이지를 바로 보여 준다.
        // 페이지가 바뀌면 순환은 그 페이지를 처음부터 다시 세므로 한 번의 시간만큼 머문다.
        const int slot = m_liveGrid->slotOf(event.cameraId);
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        if (slot >= 0 && m_sequenceTimer.isActive() && sequenceMayTurn()
            && slot / m_liveGrid->layout() != m_liveGrid->page()
            && nowMs - m_lastAlertTurnMs >= kAiAlertTurnHoldSeconds * 1000LL) {
            m_lastAlertTurnMs = nowMs;
            qDebug() << "Live sequence: page" << slot / m_liveGrid->layout() + 1 << "for an alert";
            m_liveGrid->showSlot(slot);
        }
    }
    qInfo().noquote() << "AI alert:" << m_remoteRegistry->getCamera(event.cameraId).name
                      << event.time.toLocalTime().toString("HH:mm:ss") << event.data;
}

void MainWindow::loadAiAlerts() {
    const QString engine = m_engineClient->serverUrl().toString();
    const QDateTime now = QDateTime::currentDateTimeUtc();
    // to 는 조금 뒤로: 엔진 PC 의 시계가 조금 앞서 있어도 방금 것이 빠지지 않는다.
    m_engineClient->fetchRecentEvents(kAiAlertTopic, now.addSecs(-kAiAlertHours * 3600), now.addSecs(300), kMaxAiAlerts,
                                      this, [this, engine](const ApiResult& result, const QList<CameraEvent>& events) {
        if (!result.ok) {
            qWarning().noquote() << "Cannot read the AI alerts:" << result.errorCode << result.errorMessage;
            return;
        }
        // 같은 엔진에 다시 붙었으면, 끊겨 있던 동안 생긴 것(목록에 없던 것)은 새 알림이다.
        // 처음 붙었거나 엔진을 바꿨으면 지난 것일 뿐이다.
        const bool again = (engine == m_aiAlertsEngine);
        int added = 0;
        if (again) {
            for (const CameraEvent& event : events) {
                bool known = false;
                for (const CameraEvent& old : std::as_const(m_aiAlerts)) {
                    known = known || old.id == event.id;
                }
                added += known ? 0 : 1;
            }
        }
        m_aiAlerts = events;
        m_aiAlertCount = again ? m_aiAlertCount + added : 0;
        m_aiAlertsEngine = engine;
        qInfo() << "AI alerts of the last" << kAiAlertHours << "hours:" << events.size() << "new:" << m_aiAlertCount;
        refreshAiAlertButton();
        if (m_startupAlerts) {
            m_startupAlerts = false;
            showAiAlertPanel(true);
        }
    });
}

void MainWindow::refreshAiAlertButton() {
    if (m_aiAlerts.isEmpty()) {
        m_aiAlertButton->hide();
        showAiAlertPanel(false);
        return;
    }
    if (m_aiAlertPanel->isVisible()) {
        m_aiAlertCount = 0;       // 목록이 열려 있으면 보고 있는 것이다
    }
    if (m_aiAlertCount > 0) {
        const CameraEvent& latest = m_aiAlerts.first();
        const CameraInfo camera = m_remoteRegistry->getCamera(latest.cameraId);
        QString shortReason = latest.data.simplified();
        if (shortReason.size() > 60) {
            shortReason = shortReason.left(57) + "...";
        }
        QString text = tr("main_window.ai_alert").arg(camera.name.isEmpty() ? latest.cameraId.left(8) : camera.name,
                                                      latest.time.toLocalTime().toString("HH:mm:ss"), shortReason);
        if (m_aiAlertCount > 1) {
            text += tr("main_window.ai_alert_more").arg(m_aiAlertCount - 1);
        }
        m_aiAlertButton->setText(text);
        m_aiAlertButton->setStyleSheet("QPushButton { color: #ffaa00; font-weight: bold; padding: 0 8px; border: none; }");
    } else {
        m_aiAlertButton->setText(tr("main_window.ai_alert_list").arg(m_aiAlerts.size()));
        m_aiAlertButton->setStyleSheet("QPushButton { color: #aaaaaa; padding: 0 8px; border: none; }");
    }
    m_aiAlertButton->show();
    if (m_aiAlertPanel->isVisible()) {
        showAiAlertPanel(true);   // 목록을 다시 채운다
    }
}

// 단추를 눌렀다: 목록을 펼치거나 접는다.
void MainWindow::onAiAlertClicked() {
    showAiAlertPanel(!m_aiAlertPanel->isVisible());
}

void MainWindow::showAiAlertPanel(bool show) {
    if (!show || m_aiAlerts.isEmpty()) {
        m_aiAlertPanel->hide();
        return;
    }
    // 열려 있는 동안 새 알림이 와서 다시 채울 때는 고른 줄을 그대로 둔다.
    const int oldRow = m_aiAlertList->currentRow();
    const QString chosen = m_aiAlertPanel->isVisible() && oldRow >= 0 ? m_aiAlertList->item(oldRow)->data(Qt::UserRole).toString()
                                                                      : QString();
    m_aiAlertList->clear();
    const QDate today = QDate::currentDate();
    for (const CameraEvent& event : std::as_const(m_aiAlerts)) {
        const CameraInfo camera = m_remoteRegistry->getCamera(event.cameraId);
        const QDateTime local = event.time.toLocalTime();
        const QString line = QString("%1   %2   %3")
                                 .arg(local.toString(local.date() == today ? "HH:mm:ss" : "MM-dd HH:mm:ss"),
                                      camera.name.isEmpty() ? event.cameraId.left(8) : camera.name,
                                      event.data.simplified());
        auto* item = new QListWidgetItem(line, m_aiAlertList);
        item->setToolTip(event.data);
        item->setData(Qt::UserRole, event.id);
        if (!chosen.isEmpty() && event.id == chosen) {
            m_aiAlertList->setCurrentItem(item);
        }
    }
    const bool wasVisible = m_aiAlertPanel->isVisible();
    placeAiAlertPanel();
    m_aiAlertPanel->show();
    m_aiAlertPanel->raise();
    if (!wasVisible) {
        m_aiAlertList->setCurrentRow(0);
        m_aiAlertList->setFocus();
        if (m_aiAlertCount > 0) {
            m_aiAlertCount = 0;       // 열어 봤다
            refreshAiAlertButton();
        }
    }
}

// 상태 표시줄 바로 위, 오른쪽 끝에 붙인다. 높이는 줄 수만큼 (많아야 열두 줄, 그 뒤는 스크롤).
void MainWindow::placeAiAlertPanel() {
    const int rowHeight = qMax(14, m_aiAlertList->sizeHintForRow(0));
    const int rows = qBound(1, m_aiAlertList->count(), 12);
    const int width = qMin(640, this->width() - 20);
    const int height = qMin(rows * rowHeight + 2 * m_aiAlertList->frameWidth() + 40, this->height() - statusBar()->height() - 20);
    m_aiAlertPanel->setGeometry(this->width() - width - 8, this->height() - statusBar()->height() - height - 2,
                                width, height);
}

// 목록의 줄을 골랐다: 그 카메라의 그 시각 조금 앞부터 재생한다.
void MainWindow::playAiAlert(int row) {
    if (row < 0 || row >= m_aiAlerts.size()) {
        return;
    }
    const CameraEvent event = m_aiAlerts.at(row);
    showAiAlertPanel(false);
    onShowPlayback();
    m_playbackView->startAt(event.cameraId, event.time.toLocalTime().addSecs(-3));
}

void MainWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    if (m_aiAlertPanel && m_aiAlertPanel->isVisible()) {
        placeAiAlertPanel();
    }
    if (m_ptzPanel && m_ptzPanel->isVisible()) {
        placePtzPanel();
    }
}

void MainWindow::openPtzFor(const QString& cameraId) {
    if (!m_remoteRegistry->contains(cameraId)) {
        return;
    }
    onShowLiveView();
    m_ptzPanel->setCamera(cameraId, m_remoteRegistry->getCamera(cameraId).name);
    m_ptzPanel->adjustSize();
    placePtzPanel();
    m_ptzPanel->show();
    m_ptzPanel->raise();
}

void MainWindow::closePtz() {
    if (m_ptzPanel->isVisible()) {
        m_ptzPanel->hide();                    // 움직이던 것은 패널이 멈춘다
        m_ptzPanel->setCamera(QString(), QString());
    }
}

// 라이브 화면의 오른쪽 아래 구석.
void MainWindow::placePtzPanel() {
    const QPoint corner = m_liveGrid->mapTo(this, QPoint(m_liveGrid->width(), m_liveGrid->height()));
    m_ptzPanel->move(corner.x() - m_ptzPanel->width() - 12, corner.y() - m_ptzPanel->height() - 12);
}

void MainWindow::onChangeEngine() {
    const QUrl localDefault(AppSettings().defaultEngineUrl());   // 주소를 정하지 않았을 때 쓰는 값: 이 PC 의 엔진

    EngineConnectDialog dialog(m_engineClient->serverUrl(), localDefault, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const QUrl entered = dialog.enteredUrl();
    const QUrl target = entered.isEmpty() ? localDefault : entered;
    {
        AppSettings settings;
        settings.setEngineUrl(entered.isEmpty() || entered == localDefault ? QString() : entered.toString());
        settings.sync();
    }
    if (target == m_engineClient->serverUrl()) {
        return;
    }
    qInfo().noquote() << "MainWindow: switching to the engine at" << target.toString();
    // 옛 엔진의 카메라와 영상은 새 엔진의 목록을 받으면서 정리된다(RemoteDeviceRegistry 가 차이를 알린다).
    m_engineClient->disconnectFromEngine();
    m_engineClient->setServerUrl(target);
    updateEngineStatus();
    m_engineClient->connectToEngine();
}

void MainWindow::setupUi() {
    QWidget* centralWidget = new QWidget(this);
    QVBoxLayout* mainLayout = new QVBoxLayout(centralWidget);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);
    
    setupHeaderBar();
    mainLayout->addWidget(findChild<QWidget*>("headerBar"));
    
    QSplitter* splitter = new QSplitter(Qt::Horizontal, centralWidget);
    splitter->setHandleWidth(1);
    
    setupSidePanel();
    splitter->addWidget(findChild<QWidget*>("sidePanel"));
    
    QWidget* rightArea = new QWidget(splitter);
    QVBoxLayout* rightLayout = new QVBoxLayout(rightArea);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(0);
    
    setupCentralArea();
    rightLayout->addWidget(m_stackedWidget, 1);
    
    setupLayoutButtons();
    rightLayout->addWidget(m_layoutBar);
    
    splitter->addWidget(rightArea);
    splitter->setSizes({200, 1000});
    
    mainLayout->addWidget(splitter, 1);
    
    setCentralWidget(centralWidget);
    
    // 메뉴바 숨기기 (헤더바로 대체)
    menuBar()->hide();
}

void MainWindow::setupHeaderBar() {
    QWidget* headerBar = new QWidget(this);
    headerBar->setObjectName("headerBar");
    headerBar->setFixedHeight(70);
    headerBar->setStyleSheet(
        "QWidget#headerBar { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, "
        "stop:0 #1a1a2e, stop:1 #16213e); }"
    );
    
    QHBoxLayout* headerLayout = new QHBoxLayout(headerBar);
    headerLayout->setContentsMargins(15, 5, 15, 5);
    headerLayout->setSpacing(10);
    
    // Logo
    QLabel* logoLabel = new QLabel(headerBar);
    QPixmap logoPixmap(":/images/logo.png");
    if (!logoPixmap.isNull()) {
        logoLabel->setPixmap(logoPixmap.scaled(120, 50, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    } else {
        logoLabel->setText("VMS");
        logoLabel->setStyleSheet("color: #4da6ff; font-size: 24px; font-weight: bold;");
    }
    headerLayout->addWidget(logoLabel);
    
    headerLayout->addSpacing(30);
    
    // Tab buttons
    auto createTabButton = [this, headerBar](const QString& text, const QString& iconText) -> QToolButton* {
        Q_UNUSED(iconText);
        QToolButton* btn = new QToolButton(headerBar);
        btn->setText(text);
        btn->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        btn->setFixedSize(90, 60);
        btn->setCheckable(true);
        btn->setAutoExclusive(true);
        btn->setStyleSheet(
            "QToolButton { "
            "   background: transparent; "
            "   border: none; "
            "   color: #aaaaaa; "
            "   font-size: 11px; "
            "   padding: 5px; "
            "} "
            "QToolButton:hover { "
            "   color: #ffffff; "
            "   background: rgba(255, 255, 255, 0.1); "
            "} "
            "QToolButton:checked { "
            "   color: #4da6ff; "
            "   border-bottom: 3px solid #4da6ff; "
            "}"
        );
        m_tabButtons.append(btn);
        return btn;
    };
    
    m_liveBtn = createTabButton(tr("main_window.main_view"), "▶");
    m_deviceManageBtn = createTabButton(tr("main_window.device_manage"), "⚙");
    m_playbackBtn = createTabButton(tr("main_window.playback"), "⏪");
    m_aiSearchBtn = createTabButton(tr("main_window.ai_search"), "🔍");
    m_eventsBtn = createTabButton(tr("main_window.events"), "🔔");
    m_recordScheduleBtn = createTabButton(tr("main_window.record_schedule"), "📅");
    m_settingsBtn = createTabButton(tr("main_window.sys_settings"), "⚙");
    
    headerLayout->addWidget(m_liveBtn);
    headerLayout->addWidget(m_deviceManageBtn);
    headerLayout->addWidget(m_playbackBtn);
    headerLayout->addWidget(m_aiSearchBtn);
    headerLayout->addWidget(m_eventsBtn);
    headerLayout->addWidget(m_recordScheduleBtn);
    headerLayout->addWidget(m_settingsBtn);
    
    headerLayout->addStretch();
    
    // Info button (오른쪽)
    QToolButton* infoBtn = new QToolButton(headerBar);
    infoBtn->setText("ℹ");
    infoBtn->setFixedSize(30, 30);
    infoBtn->setStyleSheet(
        "QToolButton { "
        "   background: transparent; "
        "   border: 1px solid #555; "
        "   border-radius: 15px; "
        "   color: #aaa; "
        "   font-size: 16px; "
        "}"
        "QToolButton:hover { background: rgba(255,255,255,0.1); }"
    );
    connect(infoBtn, &QToolButton::clicked, this, &MainWindow::onAbout);
    headerLayout->addWidget(infoBtn);
    
    m_liveBtn->setChecked(true);
}

void MainWindow::setupSidePanel() {
    QWidget* sidePanel = new QWidget(this);
    sidePanel->setObjectName("sidePanel");
    sidePanel->setMinimumWidth(180);
    sidePanel->setMaximumWidth(300);
    sidePanel->setStyleSheet("background-color: #252526;");
    
    QVBoxLayout* sideLayout = new QVBoxLayout(sidePanel);
    sideLayout->setContentsMargins(5, 5, 5, 5);
    sideLayout->setSpacing(5);
    
    // 카메라 트리의 검색 상자: 이름이나 주소에 그 글자가 든 카메라만 남긴다.
    QLineEdit* searchBox = new QLineEdit(sidePanel);
    searchBox->setClearButtonEnabled(true);
    m_treeSearchBox = searchBox;
    searchBox->setPlaceholderText(tr("main_window.search_placeholder"));
    searchBox->setStyleSheet(
        "QLineEdit { "
        "   background: #3c3c3c; "
        "   border: 1px solid #555; "
        "   border-radius: 3px; "
        "   padding: 5px; "
        "   color: white; "
        "}"
    );
    sideLayout->addWidget(searchBox);
    
    // Camera tree
    m_cameraTree = new CameraTree(sidePanel);
    sideLayout->addWidget(m_cameraTree, 1);
    connect(searchBox, &QLineEdit::textChanged, m_cameraTree, &CameraTree::setFilter);
}

void MainWindow::setupCentralArea() {
    m_stackedWidget = new QStackedWidget(this);
    
    // Live View page
    m_liveGrid = new VideoGrid(m_stackedWidget);
    m_stackedWidget->addWidget(m_liveGrid);
    
    // Device Manage page
    m_deviceManageWidget = new DeviceManageWidget(m_stackedWidget);
    // 표(목록과 스트림 상태)와 수정 대화상자는 엔진의 목록을 쓴다.
    m_deviceManageWidget->setCameraDirectory(m_remoteRegistry.get());
    m_deviceManageWidget->setOnvifClient(m_onvifClient.get());
    m_deviceManageWidget->setDiscoveryGateway(m_deviceDiscovery.get());
    m_stackedWidget->addWidget(m_deviceManageWidget);
    
    // Playback page
    m_playbackView = new PlaybackView(m_stackedWidget);
    m_stackedWidget->addWidget(m_playbackView);
    
    // AI Search page
    m_aiSearchView = new AiSearchView(m_stackedWidget);
    m_stackedWidget->addWidget(m_aiSearchView);

    // Events page
    m_eventLogView = new EventLogView(m_stackedWidget);
    m_stackedWidget->addWidget(m_eventLogView);

    // Record Schedule page
    m_recordSchedulePage = new RecordScheduleView(m_stackedWidget);
    m_stackedWidget->addWidget(m_recordSchedulePage);
    
    // Settings page. DB 는 생성자에서 연 뒤에 setDatabase 로 넘긴다.
    m_settingsWidget = new SystemSettingsWidget(m_stackedWidget);
    m_stackedWidget->addWidget(m_settingsWidget);
}

void MainWindow::setupLayoutButtons() {
    m_layoutBar = new QWidget(this);
    m_layoutBar->setFixedHeight(40);
    m_layoutBar->setStyleSheet("background-color: #1e1e1e;");
    
    QHBoxLayout* layoutBarLayout = new QHBoxLayout(m_layoutBar);
    layoutBarLayout->setContentsMargins(10, 5, 10, 5);
    layoutBarLayout->setSpacing(3);
    
    layoutBarLayout->addStretch();
    
    // 그리드 아이콘을 그리는 커스텀 버튼 생성
    auto createGridIcon = [](int rows, int cols) -> QPixmap {
        int size = 24;
        int padding = 3;
        int cellSpacing = 1;
        
        QPixmap pixmap(size, size);
        pixmap.fill(Qt::transparent);
        
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        
        int availableSize = size - 2 * padding;
        int cellWidth = (availableSize - (cols - 1) * cellSpacing) / cols;
        int cellHeight = (availableSize - (rows - 1) * cellSpacing) / rows;
        
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(150, 150, 150));
        
        for (int r = 0; r < rows; ++r) {
            for (int c = 0; c < cols; ++c) {
                int x = padding + c * (cellWidth + cellSpacing);
                int y = padding + r * (cellHeight + cellSpacing);
                painter.drawRect(x, y, cellWidth, cellHeight);
            }
        }
        
        return pixmap;
    };
    
    // 1+7 레이아웃 아이콘 (큰 화면 + 오른쪽 작은 화면들)
    auto createMainPlusIcon = []() -> QPixmap {
        int size = 24;
        int padding = 3;
        int cellSpacing = 1;
        
        QPixmap pixmap(size, size);
        pixmap.fill(Qt::transparent);
        
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        
        int availableSize = size - 2 * padding;
        
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(150, 150, 150));
        
        // 왼쪽 큰 화면 (3/4 너비, 전체 높이)
        int mainWidth = availableSize * 3 / 4 - cellSpacing;
        int mainHeight = availableSize;
        painter.drawRect(padding, padding, mainWidth, mainHeight);
        
        // 오른쪽 작은 화면들 (4개)
        int smallWidth = availableSize / 4;
        int smallHeight = (availableSize - 3 * cellSpacing) / 4;
        int smallX = padding + mainWidth + cellSpacing;
        
        for (int i = 0; i < 4; ++i) {
            int smallY = padding + i * (smallHeight + cellSpacing);
            painter.drawRect(smallX, smallY, smallWidth, smallHeight);
        }
        
        return pixmap;
    };
    
    auto createLayoutBtn = [this, createGridIcon](int rows, int cols, int layout) -> QPushButton* {
        QPushButton* btn = new QPushButton(m_layoutBar);
        btn->setFixedSize(32, 32);
        btn->setIcon(QIcon(createGridIcon(rows, cols)));
        btn->setIconSize(QSize(24, 24));
        btn->setStyleSheet(
            "QPushButton { "
            "   background: #3c3c3c; "
            "   border: 1px solid #555; "
            "   border-radius: 3px; "
            "}"
            "QPushButton:hover { background: #4a4a4a; border-color: #7a7a7a; }"
            "QPushButton:pressed { background: #007acc; }"
        );
        btn->setObjectName(QString("layout%1").arg(layout));   // 시험 스크립트(--ui-script)가 이 이름으로 찾는다
        connect(btn, &QPushButton::clicked, [this, layout]() { onLayoutChanged(layout); });
        return btn;
    };
    
    auto createSpecialLayoutBtn = [this](const QPixmap& icon, int layout) -> QPushButton* {
        QPushButton* btn = new QPushButton(m_layoutBar);
        btn->setFixedSize(32, 32);
        btn->setIcon(QIcon(icon));
        btn->setIconSize(QSize(24, 24));
        btn->setStyleSheet(
            "QPushButton { "
            "   background: #3c3c3c; "
            "   border: 1px solid #555; "
            "   border-radius: 3px; "
            "}"
            "QPushButton:hover { background: #4a4a4a; border-color: #7a7a7a; }"
            "QPushButton:pressed { background: #007acc; }"
        );
        btn->setObjectName(QString("layout%1").arg(layout));   // 시험 스크립트(--ui-script)가 이 이름으로 찾는다
        connect(btn, &QPushButton::clicked, [this, layout]() { onLayoutChanged(layout); });
        return btn;
    };
    
    // 순환 보기: 켜 두면 카메라가 있는 페이지를 차례로 넘긴다. 켜짐과 시간은 이 PC 에 기억한다.
    m_sequenceButton = new QPushButton(tr("main_window.sequence"), m_layoutBar);
    m_sequenceButton->setCheckable(true);
    m_sequenceButton->setFixedHeight(32);
    m_sequenceButton->setToolTip(tr("main_window.sequence_tooltip"));
    m_sequenceButton->setStyleSheet(
        "QPushButton { background: #3c3c3c; border: 1px solid #555; border-radius: 3px; padding: 0 12px; color: #ddd; }"
        "QPushButton:hover { background: #4a4a4a; border-color: #7a7a7a; }"
        "QPushButton:checked { background: #007acc; border-color: #3399dd; color: white; }");
    m_sequenceCombo = new QComboBox(m_layoutBar);
    m_sequenceCombo->setFixedHeight(32);
    m_sequenceCombo->setToolTip(tr("main_window.sequence_tooltip"));
    for (int seconds : {5, 10, 15, 30, 60}) {
        m_sequenceCombo->addItem(tr("main_window.sequence_seconds").arg(seconds), seconds);
    }
    layoutBarLayout->addWidget(m_sequenceButton);
    layoutBarLayout->addWidget(m_sequenceCombo);
    layoutBarLayout->addSpacing(14);
    connect(&m_sequenceTimer, &QTimer::timeout, this, &MainWindow::onSequenceTick);
    {
        QSettings settings("VMS", "VMS");
        setLiveSequence(settings.value("liveSequence/enabled", false).toBool(),
                        settings.value("liveSequence/seconds", 10).toInt());
    }
    // 사용자가 바꿨을 때만 저장한다 (실행 옵션으로 켠 것은 남기지 않는다).
    auto sequenceEdited = [this]() {
        setLiveSequence(m_sequenceButton->isChecked(), m_sequenceCombo->currentData().toInt());
        QSettings settings("VMS", "VMS");
        settings.setValue("liveSequence/enabled", m_sequenceButton->isChecked());
        settings.setValue("liveSequence/seconds", m_sequenceCombo->currentData().toInt());
    };
    connect(m_sequenceButton, &QPushButton::clicked, this, sequenceEdited);
    connect(m_sequenceCombo, &QComboBox::activated, this, sequenceEdited);

    layoutBarLayout->addWidget(createLayoutBtn(1, 1, 1));                  // 1x1
    layoutBarLayout->addWidget(createLayoutBtn(2, 2, 4));                  // 2x2
    layoutBarLayout->addWidget(createSpecialLayoutBtn(createMainPlusIcon(), 8));  // 1+7
    layoutBarLayout->addWidget(createLayoutBtn(3, 3, 9));                  // 3x3
    layoutBarLayout->addWidget(createLayoutBtn(4, 4, 16));                 // 4x4

    // 전체 화면 (F11)
    layoutBarLayout->addSpacing(14);
    QPushButton* fullScreenButton = new QPushButton(tr("main_window.full_screen"), m_layoutBar);
    fullScreenButton->setFixedHeight(32);
    fullScreenButton->setToolTip(tr("main_window.full_screen_tooltip"));
    fullScreenButton->setStyleSheet(
        "QPushButton { background: #3c3c3c; border: 1px solid #555; border-radius: 3px; padding: 0 12px; color: #ddd; }"
        "QPushButton:hover { background: #4a4a4a; border-color: #7a7a7a; }"
        "QPushButton:pressed { background: #007acc; }");
    layoutBarLayout->addWidget(fullScreenButton);
    connect(fullScreenButton, &QPushButton::clicked, this, [this]() { setFullScreenView(true); });
}

void MainWindow::setupConnections() {
    connect(m_liveBtn, &QToolButton::clicked, this, &MainWindow::onShowLiveView);
    connect(m_deviceManageBtn, &QToolButton::clicked, this, &MainWindow::onShowDeviceManage);
    connect(m_playbackBtn, &QToolButton::clicked, this, &MainWindow::onShowPlayback);
    connect(m_recordScheduleBtn, &QToolButton::clicked, this, &MainWindow::onShowRecordSchedule);
    connect(m_aiSearchBtn, &QToolButton::clicked, this, &MainWindow::onShowAiSearch);
    connect(m_eventsBtn, &QToolButton::clicked, this, &MainWindow::onShowEvents);
    connect(m_settingsBtn, &QToolButton::clicked, this, &MainWindow::onShowSettings);
    connect(m_settingsWidget, &SystemSettingsWidget::settingsApplied, this, &MainWindow::onSettingsApplied);

    connect(m_cameraTree, &CameraTree::cameraSelected,
            this, &MainWindow::onCameraSelected);
    connect(m_cameraTree, &CameraTree::cameraDoubleClicked,
            this, &MainWindow::onCameraDoubleClicked);
    connect(m_cameraTree, &CameraTree::streamStartRequested,
            this, &MainWindow::onCameraDoubleClicked);
    connect(m_cameraTree, &CameraTree::groupLiveRequested, this, &MainWindow::showGroupInLive);
    connect(m_cameraTree, &CameraTree::cameraEditRequested,
            this, &MainWindow::onCameraEditRequested);
    connect(m_liveGrid, &VideoGrid::cameraDropped,
            this, &MainWindow::onCameraDropped);
    connect(m_liveGrid, &VideoGrid::contextMenuRequested,
            this, &MainWindow::onLiveContextMenu);
    connect(m_liveGrid, &VideoGrid::visibleSlotsChanged,
            this, &MainWindow::syncLiveStreams);
    // 페이지가 넘어가면(손으로 넘긴 것도) 순환 보기는 그 페이지를 처음부터 다시 센다.
    connect(m_liveGrid, &VideoGrid::visibleSlotsChanged, this, [this]() {
        if (m_sequenceTimer.isActive()) {
            m_sequenceTimer.start();
        }
    });

    // 리시버가 삭제될 때 그리드가 알아야 한다. 그렇지 않으면 위젯이 죽은 포인터를 들고 있게 된다.
    connect(m_streamManager.get(), &StreamManager::streamStopped,
            this, &MainWindow::onStreamStopped);
    connect(m_streamManager.get(), &StreamManager::streamError,
            this, &MainWindow::onStreamError);
    // 칸마다 영상이 안 나오는 까닭을 보여 준다.
    connect(m_streamManager.get(), &StreamManager::streamStateChanged, this,
            [this](const QString& cameraId, StreamManager::LiveState state, const QString& detail) {
        QString text;
        switch (state) {
        case StreamManager::LiveState::Connecting:         text = tr("video_widget.state_connecting"); break;
        case StreamManager::LiveState::Streaming:          break;
        case StreamManager::LiveState::CameraReconnecting: text = tr("video_widget.state_camera_reconnecting"); break;
        case StreamManager::LiveState::EngineOffline:      text = tr("video_widget.state_engine_offline"); break;
        case StreamManager::LiveState::Failed:             text = tr("video_widget.state_failed").arg(detail); break;
        }
        if (state != StreamManager::LiveState::Streaming) {
            qInfo().noquote() << "Live:" << cameraId << "state" << static_cast<int>(state) << detail;
        }
        if (m_liveGrid) {
            m_liveGrid->setStatusText(cameraId, text);
        }
    });
    
    connect(m_onvifClient.get(), &OnvifGateway::deviceDiscovered,
            [this](const OnvifDevice& device) {
                statusBar()->showMessage(tr("common.found_device").arg(device.name).arg(device.address), 3000);
            });
    
    QShortcut* fullScreenShortcut = new QShortcut(QKeySequence(Qt::Key_F11), this);
    connect(fullScreenShortcut, &QShortcut::activated, this, [this]() { setFullScreenView(!m_fullScreenView); });
    m_fullScreenEscape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    m_fullScreenEscape->setEnabled(false);
    connect(m_fullScreenEscape, &QShortcut::activated, this, [this]() { setFullScreenView(false); });

    QShortcut* statsShortcut = new QShortcut(QKeySequence("F2"), this);
    connect(statsShortcut, &QShortcut::activated, [this]() {
        if (m_liveGrid) {
            m_liveGrid->toggleStats();
            statusBar()->showMessage(tr("main_window.stats_toggled"), 2000);
        }
    });
}

void MainWindow::setActiveTab(QToolButton* button) {
    for (QToolButton* btn : m_tabButtons) {
        btn->setChecked(btn == button);
    }
    // 분할·순환 버튼 줄은 라이브 화면의 것이다: 다른 탭에서는 감춘다.
    if (m_layoutBar && !m_fullScreenView) {
        m_layoutBar->setVisible(button == m_liveBtn);
    }
}

void MainWindow::onAddCamera() {
    AddCameraDialog dialog(m_onvifClient.get(), this);
    
    if (dialog.exec() == QDialog::Accepted) {
        CameraInfo info = dialog.getCameraInfo();
        m_cameraEditor->addCamera(info);
        statusBar()->showMessage(tr("main_window.camera_added").arg(info.name), 3000);
    }
}

void MainWindow::onDiscoverCameras() {
    statusBar()->showMessage(tr("main_window.discovering_cameras"));
    m_onvifClient->discover(5000);
}

void MainWindow::onCameraSelected(const QString& cameraId) {
    m_selectedCameraId = cameraId;
    CameraInfo info = m_remoteRegistry->getCamera(cameraId);
    statusBar()->showMessage(tr("main_window.selected").arg(info.name), 2000);
}

void MainWindow::onCameraDoubleClicked(const QString& cameraId) {
    // 빈 칸을 선택해 둔 상태면 거기에 넣는다. 아니면 첫 빈 칸.
    int slot = -1;
    const int selected = m_liveGrid->selectedSlot();
    if (selected >= 0 && !m_liveGrid->hasStream(cameraId) && m_liveGrid->cameraIdAt(selected).isEmpty()) {
        slot = selected;
    }
    m_liveGrid->setPaused(cameraId, false);   // 정지해 둔 카메라를 트리에서 다시 켜면 재생한다
    startLiveStream(cameraId, slot);
}

// 카메라 트리나 다른 칸에서 끌어와 그리드의 slot 번 채널 칸에 놓았다.
void MainWindow::onCameraDropped(const QString& cameraId, int slot) {
    // 이미 배정된 카메라면 assignCamera 가 칸만 옮긴다(자리 맞바꿈). 새 카메라인데 그 칸에 다른 카메라가
    // 있으면 그 카메라는 그리드에서 뺀다. 스트림은 syncLiveStreams 가 멈춘다.
    if (!m_liveGrid->hasStream(cameraId)) {
        const QString occupant = m_liveGrid->cameraIdAt(slot);
        if (!occupant.isEmpty()) {
            m_liveGrid->removeStream(occupant);
        }
    }
    startLiveStream(cameraId, slot);
}

void MainWindow::showGroupInLive(const QString& group) {
    QList<CameraInfo> cameras = m_remoteRegistry->getAllCameras();
    cameras.removeIf([&group](const CameraInfo& camera) { return camera.group != group; });
    if (cameras.isEmpty()) {
        return;
    }
    const int total = cameras.size();
    const int shown = qMin(total, int(VideoGrid::MAX_CHANNELS));
    const QString title = group.isEmpty() ? tr("camera_tree.default_group") : group;
    qInfo().noquote() << "Live view: showing group" << title << shown << "of" << total << "camera(s)";

    // 보던 것은 모두 내린다. 스트림은 syncLiveStreams 가 끄고 켠다 (새 그룹에도 있는 카메라는 끊기지 않는다).
    closePtz();
    m_liveGrid->removeAllStreams();
    m_liveGrid->setLayout(shown <= 1 ? 1 : shown <= 4 ? 4 : shown <= 9 ? 9 : 16);
    m_liveGrid->setPage(0);
    for (int i = 0; i < shown; ++i) {
        m_liveGrid->assignCamera(cameras[i].id, cameras[i].name, i);
    }
    onShowLiveView();
    syncLiveStreams();
    statusBar()->showMessage(shown < total ? tr("main_window.group_shown_partial").arg(title).arg(shown).arg(total)
                                           : tr("main_window.group_shown").arg(title).arg(shown), 5000);
}

void MainWindow::startLiveStream(const QString& cameraId, int slot) {
    CameraInfo info = m_remoteRegistry->getCamera(cameraId);
    if (info.id.isEmpty()) {
        return;
    }

    const int placed = m_liveGrid->assignCamera(cameraId, info.name, slot);
    if (placed < 0) {
        statusBar()->showMessage(tr("main_window.no_free_channel"), 4000);
        return;
    }

    onShowLiveView();
    m_liveGrid->showSlot(placed);   // 다른 페이지의 칸에 들어갔으면 그 페이지로 넘긴다
    syncLiveStreams();

    if (m_streamManager->getStreamReceiver(cameraId)) {
        QString streamType = useSubStreamFor(cameraId) ? tr("main_window.sub_stream_name") : tr("main_window.main_stream_name");
        statusBar()->showMessage(tr("main_window.connected_channel").arg(info.name, streamType).arg(placed + 1), 3000);
    }
}

void MainWindow::onCameraEditRequested

(const QString& cameraId) {
    if (!m_adminAccess) {
        return;
    }
    CameraInfo info = m_remoteRegistry->getCamera(cameraId);
    if (info.id.isEmpty()) {
        return;
    }

    AddCameraDialog dialog(m_onvifClient.get(), this);
    dialog.setCameraInfo(info);

    if (dialog.exec() == QDialog::Accepted) {
        CameraInfo updated = dialog.getCameraInfo();
        updated.id = cameraId;
        m_cameraEditor->updateCamera(updated);
        statusBar()->showMessage(tr("main_window.camera_updated").arg(updated.name), 3000);
    }
}

void MainWindow::onStreamStopped(const QString& cameraId) {
    if (m_restartingStreams) {
        return;   // syncLiveStreams 가 끄는 중(페이지 넘김, 메인/서브 전환). 그리드의 배정은 유지한다.
    }
    if (m_liveGrid) {
        m_liveGrid->removeStream(cameraId);
    }
    saveLiveView();
}

void MainWindow::setTreeFilterAtStartup(const QString& text) {
    m_treeSearchBox->setText(text);
}

QString MainWindow::liveViewKey() const {
    // QSettings 는 '/' 를 그룹 구분으로 읽으므로 주소를 퍼센트 인코딩한다.
    return QString("liveView/%1").arg(QString::fromLatin1(QUrl::toPercentEncoding(m_liveViewEngine)));
}

// 저장된 배치를 그리드에 올린다. 그사이 지워진 카메라는 빼고, 이미 올라와 있는 카메라는 건드리지 않는다.
void MainWindow::restoreLiveView() {
    m_liveViewEngine = m_engineClient->serverUrl().toString();
    QSettings settings("VMS", "VMS");
    // 값은 "id,,id,..." 한 줄이다 (QStringList 로 두면 레지스트리의 빈 항목에서 목록이 끊긴다).
    m_liveViewSaved = settings.value(liveViewKey() + "/slots").toString();
    const QStringList ids = m_liveViewSaved.split(',');
    const int page = settings.value(liveViewKey() + "/page", 0).toInt();
    int restored = 0;
    for (int slot = 0; slot < ids.size(); ++slot) {
        const QString id = ids.at(slot);
        if (id.isEmpty() || !m_remoteRegistry->contains(id) || m_liveGrid->hasStream(id)
            || !m_liveGrid->cameraIdAt(slot).isEmpty()) {
            continue;
        }
        if (m_liveGrid->assignCamera(id, m_remoteRegistry->getCamera(id).name, slot) >= 0) {
            ++restored;
        }
    }
    if (restored > 0) {
        qInfo().noquote() << QString("Live view: %1 camera(s) put back where they were").arg(restored);
        m_liveGrid->setPage(page);
    }
    syncLiveStreams();
}

void MainWindow::saveLiveView() {
    if (m_closing || !m_liveGrid || m_liveViewEngine.isEmpty()
        || m_liveViewEngine != m_engineClient->serverUrl().toString()) {
        return;   // 되살리기 전이거나, 엔진을 바꿔 예전 카메라가 빠지는 중이다
    }
    const QString value = m_liveGrid->slotCameras().join(',');
    QSettings settings("VMS", "VMS");
    if (value != m_liveViewSaved) {
        m_liveViewSaved = value;
        settings.setValue(liveViewKey() + "/slots", value);
    }
    if (settings.value(liveViewKey() + "/page", 0).toInt() != m_liveGrid->page()) {
        settings.setValue(liveViewKey() + "/page", m_liveGrid->page());
    }
}

void MainWindow::onStreamError(const QString& cameraId, const QString& message) {
    CameraInfo info = m_remoteRegistry->getCamera(cameraId);
    QString name = info.name.isEmpty() ? cameraId : info.name;
    statusBar()->showMessage(tr("main_window.name_and_message").arg(name, message), 5000);
}

void MainWindow::onLayoutChanged(int layout) {
    m_liveGrid->setLayout(layout);
    
    syncLiveStreams();
    
    statusBar()->showMessage(tr("main_window.layout_cells").arg(layout), 2000);
}

void MainWindow::setFullScreenView(bool on) {
    if (on == m_fullScreenView) {
        return;
    }
    m_fullScreenView = on;
    if (on) {
        m_maximizedBeforeFullScreen = isMaximized();
    }
    // 보던 탭(라이브, 재생...)만 남긴다. 탭을 바꾸려면 전체 화면에서 나와야 한다.
    if (QWidget* header = findChild<QWidget*>("headerBar")) {
        header->setVisible(!on);
    }
    if (QWidget* side = findChild<QWidget*>("sidePanel")) {
        side->setVisible(!on);
    }
    m_layoutBar->setVisible(!on && m_liveBtn->isChecked());
    statusBar()->setVisible(!on);
    m_fullScreenEscape->setEnabled(on);
    if (on) {
        showAiAlertPanel(false);   // 상태 표시줄에 붙어 있는 목록
        showFullScreen();
    } else if (m_maximizedBeforeFullScreen) {
        showMaximized();
    } else {
        showNormal();
    }
    qDebug() << "Full screen view" << (on ? "on" : "off");
}

void MainWindow::setLiveSequence(bool on, int seconds) {
    seconds = qBound(1, seconds, 3600);
    int index = m_sequenceCombo->findData(seconds);
    if (index < 0) {
        m_sequenceCombo->addItem(tr("main_window.sequence_seconds").arg(seconds), seconds);
        index = m_sequenceCombo->count() - 1;
    }
    m_sequenceCombo->setCurrentIndex(index);
    m_sequenceButton->setChecked(on);
    m_sequenceTimer.setInterval(seconds * 1000);
    if (on) {
        m_sequenceTimer.start();
    } else {
        m_sequenceTimer.stop();
    }
    qDebug() << "Live sequence" << (on ? "on" : "off") << seconds << "s";
}

bool MainWindow::sequenceMayTurn() const {
    return !m_closing && m_stackedWidget->currentWidget() == m_liveGrid && !m_liveGrid->isMaximized()
        && !(m_ptzPanel && m_ptzPanel->isVisible())
        && QGuiApplication::mouseButtons() == Qt::NoButton
        && !QApplication::activePopupWidget() && !QApplication::activeModalWidget();
}

void MainWindow::onSequenceTick() {
    // 사용자가 무언가를 하고 있거나 라이브를 보고 있지 않으면 이번에는 넘기지 않는다.
    if (!sequenceMayTurn()) {
        return;
    }
    const int page = m_liveGrid->nextOccupiedPage();
    if (page < 0) {
        return;   // 카메라가 있는 페이지가 지금 페이지뿐이다
    }
    qDebug() << "Live sequence: page" << page + 1 << "of" << m_liveGrid->pageCount();
    m_liveGrid->setPage(page);   // visibleSlotsChanged → syncLiveStreams
}

void MainWindow::onShowLiveView() {
    setActiveTab(m_liveBtn);
    m_stackedWidget->setCurrentWidget(m_liveGrid);
}

void MainWindow::onShowDeviceManage() {
    if (!m_adminAccess) {
        return;
    }
    setActiveTab(m_deviceManageBtn);
    m_stackedWidget->setCurrentWidget(m_deviceManageWidget);
}

void MainWindow::onShowPlayback() {
    setActiveTab(m_playbackBtn);
    m_stackedWidget->setCurrentWidget(m_playbackView);
}

void MainWindow::onShowEvents() {
    setActiveTab(m_eventsBtn);
    m_stackedWidget->setCurrentWidget(m_eventLogView);
}

void MainWindow::onShowAiSearch() {
    setActiveTab(m_aiSearchBtn);
    m_stackedWidget->setCurrentWidget(m_aiSearchView);
}

void MainWindow::onShowRecordSchedule() {
    setActiveTab(m_recordScheduleBtn);
    m_stackedWidget->setCurrentWidget(m_recordSchedulePage);
}

void MainWindow::onShowSettings() {
    if (!m_adminAccess) {
        return;
    }
    setActiveTab(m_settingsBtn);
    m_stackedWidget->setCurrentWidget(m_settingsWidget);
}

void MainWindow::onAbout() {
    QMessageBox::about(this, tr("main_window.about_vms"),
        tr("main_window.about_text"));
}

void MainWindow::loadSettings() {
    QSettings settings("VMS", "VMS");
    
    QByteArray geometry = settings.value("geometry").toByteArray();
    if (!geometry.isEmpty()) {
        restoreGeometry(geometry);
    }
    
    int gridLayout = settings.value("gridLayout", 4).toInt();
    if (m_liveGrid) {
        m_liveGrid->setLayout(gridLayout);
    }
}

void MainWindow::saveSettings() {
    QSettings settings("VMS", "VMS");
    if (!m_fullScreenView) {   // 전체 화면인 채로 끝나면 그 전의 창 크기를 그대로 둔다
        settings.setValue("geometry", saveGeometry());
    }
    
    if (m_liveGrid) {
        settings.setValue("gridLayout", m_liveGrid->layout());
    }
}

bool MainWindow::shouldUseSubStream() const {
    if (!m_liveGrid) {
        return false;
    }
    
    int layout = m_liveGrid->layout();
    return layout > 1;
}

bool MainWindow::useSubStreamFor(const QString& cameraId) const {
    switch (m_streamChoice.value(cameraId, StreamChoice::Auto)) {
    case StreamChoice::Main: return false;
    case StreamChoice::Sub:  return true;
    case StreamChoice::Auto: break;
    }
    return shouldUseSubStream();
}

// 라이브 칸을 오른쪽 클릭했을 때의 팝업 메뉴. 메뉴 항목은 여기에만 추가하면 된다.
// 항목은 그리드의 상태(정지 여부)나 m_streamChoice 만 바꾸고, 실제 스트림은 syncLiveStreams 가 맞춘다.
void MainWindow::onLiveContextMenu(int slot, const QString& cameraId, const QPoint& pos) {
    Q_UNUSED(slot);
    if (cameraId.isEmpty() || !m_liveGrid->hasStream(cameraId)) {
        return;   // 빈 칸에는 아직 보여줄 항목이 없다
    }

    QMenu menu(this);
    menu.setStyleSheet(
        "QMenu { background-color: #2d2d30; border: 1px solid #3f3f46; color: #cccccc; } "
        "QMenu::item:selected { background-color: #094771; } "
        "QMenu::item:disabled { color: #6d6d6d; } "
        "QMenu::separator { background-color: #3f3f46; height: 1px; margin: 4px 10px; }"
    );

    const bool paused = m_liveGrid->isPaused(cameraId);

    QAction* playAction = menu.addAction(tr("common.play"), this, [this, cameraId]() {
        m_liveGrid->setPaused(cameraId, false);
        syncLiveStreams();
    });
    playAction->setEnabled(paused);

    QAction* stopAction = menu.addAction(tr("common.stop"), this, [this, cameraId]() {
        m_liveGrid->setPaused(cameraId, true);
        syncLiveStreams();
    });
    stopAction->setEnabled(!paused);

    QMenu* streamMenu = menu.addMenu(tr("main_window.stream_menu"));
    QActionGroup* streamGroup = new QActionGroup(streamMenu);
    const StreamChoice current = m_streamChoice.value(cameraId, StreamChoice::Auto);
    const auto addStreamAction = [&](const QString& text, StreamChoice choice) {
        QAction* action = streamMenu->addAction(text, this, [this, cameraId, choice]() {
            if (choice == StreamChoice::Auto) {
                m_streamChoice.remove(cameraId);
            } else {
                m_streamChoice.insert(cameraId, choice);
            }
            syncLiveStreams();   // 정지 중이면 다음 재생 때 적용된다
        });
        action->setCheckable(true);
        action->setChecked(choice == current);
        streamGroup->addAction(action);
    };
    addStreamAction(tr("main_window.stream_auto"), StreamChoice::Auto);
    addStreamAction(tr("main_window.stream_main"), StreamChoice::Main);
    addStreamAction(tr("main_window.stream_sub"), StreamChoice::Sub);

    menu.addSeparator();
    menu.addAction(tr("main_window.open_playback"), this, [this, cameraId]() { openPlaybackFor(cameraId); });
    // PTZ 를 할 수 있는 카메라인지는 패널이 엔진에 물어 알려 준다 (메뉴를 열 때마다 카메라에 묻지 않으려고).
    menu.addAction(tr("main_window.ptz_control"), this, [this, cameraId]() { openPtzFor(cameraId); });

    menu.addSeparator();
    QAction* snapshotAction = menu.addAction(tr("main_window.save_snapshot"), this, [this, cameraId]() { saveLiveSnapshot(cameraId); });
    snapshotAction->setEnabled(!m_liveGrid->currentFrame(cameraId).isNull());
    menu.addAction(tr("main_window.open_snapshot_folder"), this, []() {
        QDir().mkpath(Snapshot::folder());
        QDesktopServices::openUrl(QUrl::fromLocalFile(Snapshot::folder()));
    });

    menu.addSeparator();
    menu.addAction(tr("main_window.remove_from_view"), this, [this, cameraId]() {
        m_liveGrid->removeStream(cameraId);
        syncLiveStreams();
    });

    menu.exec(pos);
}

// 라이브 칸에 지금 나와 있는 그림을 스냅샷 폴더에 남긴다. 멈춘 칸이면 멈춘 그림이 저장된다.
void MainWindow::saveLiveSnapshot(const QString& cameraId) {
    qint64 timeMs = 0;
    const QImage image = m_liveGrid->currentFrame(cameraId, &timeMs);
    if (image.isNull()) {
        statusBar()->showMessage(tr("common.snapshot_no_picture"), 5000);
        return;
    }
    QString path, error;
    const QDateTime time = timeMs > 0 ? QDateTime::fromMSecsSinceEpoch(timeMs) : QDateTime();
    if (Snapshot::save(image, m_remoteRegistry->getCamera(cameraId).name, time, &path, &error)) {
        statusBar()->showMessage(tr("common.snapshot_saved").arg(path), 8000);
    } else {
        qWarning().noquote() << "Snapshot failed:" << error;
        statusBar()->showMessage(tr("common.snapshot_failed").arg(error), 8000);
    }
}

void MainWindow::zoomLiveAtStartup(int steps) {
    QTimer::singleShot(4000, this, [this, steps]() {
        m_liveGrid->wheelForTesting(steps, QPointF(0.25, 0.25));
    });
}

void MainWindow::snapshotAtStartup(int seconds) {
    QTimer::singleShot(qMax(1, seconds) * 1000, this, [this]() {
        if (m_stackedWidget->currentWidget() == m_playbackView) {
            m_playbackView->saveSnapshot();
            return;
        }
        const QStringList cameras = m_liveGrid->visibleCameras();
        for (const QString& cameraId : cameras) {
            saveLiveSnapshot(cameraId);
        }
    });
}

// 그 카메라의 녹화를 보러 Playback 탭으로 간다. 녹화 목록을 불러오는 UI 는 아직 없어서
// 지금은 탭을 열고 카메라만 넘겨 둔다.
void MainWindow::openPlaybackFor(const QString& cameraId) {
    m_playbackView->setCameraId(cameraId);
    onShowPlayback();
}

void MainWindow::syncLiveStreams() {
    if (!m_liveGrid || !m_streamManager) {
        return;
    }

    // 그리드에서 빠진 카메라의 스트림 선택은 버린다.
    for (auto it = m_streamChoice.begin(); it != m_streamChoice.end(); ) {
        it = m_liveGrid->hasStream(it.key()) ? std::next(it) : m_streamChoice.erase(it);
    }

    // 여기서 끄고 켜며 나오는 streamStopped 로 그리드의 배정이 지워지지 않도록 표시한다.
    QScopedValueRollback<bool> syncing(m_restartingStreams, true);

    // 1. 보이지 않게 된(다른 페이지이거나 그리드에서 빠진) 카메라와 사용자가 정지시킨 카메라의 스트림을 먼저 끈다.
    //    보이지 않는 채널까지 디코드하면 1분할에서 메인 스트림 16개를 동시에 풀게 된다.
    const QList<CameraInfo> cameras = m_remoteRegistry->getAllCameras();
    for (const CameraInfo& camera : cameras) {
        if (m_streamManager->getStreamReceiver(camera.id)
            && (!m_liveGrid->isCameraVisible(camera.id) || m_liveGrid->isPaused(camera.id))) {
            m_liveGrid->setReceiver(camera.id, nullptr);
            m_streamManager->stopStream(camera.id);
        }
    }

    // 2. 보이는 카메라는 켠다. 이미 켜져 있고 메인/서브가 맞으면 startStream 은 아무것도 하지 않는다.
    const QStringList visible = m_liveGrid->visibleCameras();
    for (const QString& id : visible) {
        if (!m_remoteRegistry->contains(id)) {
            m_liveGrid->removeStream(id);   // 그사이 삭제된 카메라
            continue;
        }
        if (m_liveGrid->isPaused(id)) {
            continue;
        }
        if (m_streamManager->startStream(id, useSubStreamFor(id))) {
            m_liveGrid->setReceiver(id, m_streamManager->getStreamReceiver(id));
        } else {
            m_liveGrid->setReceiver(id, nullptr);
            statusBar()->showMessage(tr("main_window.failed_to_connect_to").arg(m_remoteRegistry->getCamera(id).name), 3000);
        }
    }

    saveLiveView();   // 배치를 바꾸는 일(놓기, 빼기, 페이지 넘김)은 모두 여기를 지난다
}
