#include "main_window.h"
#include "video_grid.h"
#include "camera_tree.h"
#include "playback_view.h"
#include "device_manage_widget.h"
#include "add_camera_dialog.h"
#include "device_registry.h"
#include "stream_manager.h"
#include "app_theme.h"
#include "onvif_client.h"
#include "system_settings_widget.h"
#include "app_settings.h"
#include "database.h"
#include "user_account.h"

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
#include <QSplitter>
#include <QLineEdit>
#include <QStatusBar>
#include <QPainter>
#include <QShortcut>
#include <QScopedValueRollback>
#include <QDebug>
#include <iostream>

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
    , m_deviceRegistry(std::make_unique<DeviceRegistry>(this))
    , m_streamManager(std::make_unique<StreamManager>(m_deviceRegistry.get(), this))
    , m_onvifClient(std::make_unique<OnvifClient>(this))
{
    setMinimumSize(1280, 720);
    resize(1600, 900);

    applyDarkTheme();
    setupUi();
    setupConnections();
    loadSettings();

    if (m_deviceRegistry->initialize(DeviceRegistry::defaultDatabasePath())) {
        m_streamManager->startHealthMonitoring();
    } else {
        qCritical() << "Failed to open device database:" << DeviceRegistry::defaultDatabasePath();
        statusBar()->showMessage(tr("Failed to open the device database. Cameras will not be saved."));
    }

    m_cameraTree->setManagers(m_deviceRegistry.get(), m_streamManager.get());

    // 사용자 목록과 녹화 인덱스 합계는 같은 DB 연결에서 읽는다. 열지 못했으면 설정 화면이 알아서 막는다.
    m_settingsWidget->setDatabase(m_deviceRegistry->database());
    updateWindowTitle();
}

Database* MainWindow::database() const {
    return m_deviceRegistry->database();
}

void MainWindow::setCurrentUser(const UserAccount& user) {
    m_currentUserName = user.username;
    m_adminAccess = user.isAdministrator();

    m_settingsWidget->setCurrentUser(user);
    m_deviceManageBtn->setEnabled(m_adminAccess);
    m_settingsBtn->setEnabled(m_adminAccess);
    m_cameraTree->setDeviceEditingAllowed(m_adminAccess);
    if (!m_adminAccess) {
        const QString tip = tr("Only an Administrator can open this tab.");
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
    statusBar()->showMessage(tr("System settings saved."), 3000);
}

MainWindow::~MainWindow() {
    saveSettings();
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
    
    m_liveBtn = createTabButton(tr("Main View"), "▶");
    m_deviceManageBtn = createTabButton(tr("Device Manage"), "⚙");
    m_playbackBtn = createTabButton(tr("Playback"), "⏪");
    m_recordScheduleBtn = createTabButton(tr("Record Schedule"), "📅");
    m_settingsBtn = createTabButton(tr("Sys. Settings"), "⚙");
    
    headerLayout->addWidget(m_liveBtn);
    headerLayout->addWidget(m_deviceManageBtn);
    headerLayout->addWidget(m_playbackBtn);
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
    
    // Search box (placeholder)
    QLineEdit* searchBox = new QLineEdit(sidePanel);
    searchBox->setPlaceholderText(tr("Search..."));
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
}

void MainWindow::setupCentralArea() {
    m_stackedWidget = new QStackedWidget(this);
    
    // Live View page
    m_liveGrid = new VideoGrid(m_stackedWidget);
    m_stackedWidget->addWidget(m_liveGrid);
    
    // Device Manage page
    m_deviceManageWidget = new DeviceManageWidget(m_stackedWidget);
    m_deviceManageWidget->setDeviceRegistry(m_deviceRegistry.get());
    m_deviceManageWidget->setOnvifClient(m_onvifClient.get());
    m_stackedWidget->addWidget(m_deviceManageWidget);
    
    // Playback page
    m_playbackView = new PlaybackView(m_stackedWidget);
    m_stackedWidget->addWidget(m_playbackView);
    
    // Record Schedule page
    m_recordSchedulePage = new QWidget(m_stackedWidget);
    QLabel* recordLabel = new QLabel(tr("Record Schedule\n\nConfigure recording schedules here."), m_recordSchedulePage);
    recordLabel->setAlignment(Qt::AlignCenter);
    recordLabel->setStyleSheet("color: #888; font-size: 16px;");
    QVBoxLayout* recordLayout = new QVBoxLayout(m_recordSchedulePage);
    recordLayout->addWidget(recordLabel);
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
        connect(btn, &QPushButton::clicked, [this, layout]() { onLayoutChanged(layout); });
        return btn;
    };
    
    layoutBarLayout->addWidget(createLayoutBtn(1, 1, 1));                  // 1x1
    layoutBarLayout->addWidget(createLayoutBtn(2, 2, 4));                  // 2x2
    layoutBarLayout->addWidget(createSpecialLayoutBtn(createMainPlusIcon(), 8));  // 1+7
    layoutBarLayout->addWidget(createLayoutBtn(3, 3, 9));                  // 3x3
    layoutBarLayout->addWidget(createLayoutBtn(4, 4, 16));                 // 4x4
}

void MainWindow::setupConnections() {
    connect(m_liveBtn, &QToolButton::clicked, this, &MainWindow::onShowLiveView);
    connect(m_deviceManageBtn, &QToolButton::clicked, this, &MainWindow::onShowDeviceManage);
    connect(m_playbackBtn, &QToolButton::clicked, this, &MainWindow::onShowPlayback);
    connect(m_recordScheduleBtn, &QToolButton::clicked, this, &MainWindow::onShowRecordSchedule);
    connect(m_settingsBtn, &QToolButton::clicked, this, &MainWindow::onShowSettings);
    connect(m_settingsWidget, &SystemSettingsWidget::settingsApplied, this, &MainWindow::onSettingsApplied);

    connect(m_cameraTree, &CameraTree::cameraSelected,
            this, &MainWindow::onCameraSelected);
    connect(m_cameraTree, &CameraTree::cameraDoubleClicked,
            this, &MainWindow::onCameraDoubleClicked);
    connect(m_cameraTree, &CameraTree::streamStartRequested,
            this, &MainWindow::onCameraDoubleClicked);
    connect(m_cameraTree, &CameraTree::cameraEditRequested,
            this, &MainWindow::onCameraEditRequested);
    connect(m_liveGrid, &VideoGrid::cameraDropped,
            this, &MainWindow::onCameraDropped);
    connect(m_liveGrid, &VideoGrid::contextMenuRequested,
            this, &MainWindow::onLiveContextMenu);
    connect(m_liveGrid, &VideoGrid::visibleSlotsChanged,
            this, &MainWindow::syncLiveStreams);

    // 리시버가 삭제될 때 그리드가 알아야 한다. 그렇지 않으면 위젯이 죽은 포인터를 들고 있게 된다.
    connect(m_streamManager.get(), &StreamManager::streamStopped,
            this, &MainWindow::onStreamStopped);
    connect(m_streamManager.get(), &StreamManager::streamError,
            this, &MainWindow::onStreamError);
    
    connect(m_onvifClient.get(), &OnvifClient::deviceDiscovered,
            [this](const OnvifDevice& device) {
                statusBar()->showMessage(tr("Found: %1 (%2)").arg(device.name).arg(device.address), 3000);
            });
    
    QShortcut* statsShortcut = new QShortcut(QKeySequence("F2"), this);
    connect(statsShortcut, &QShortcut::activated, [this]() {
        if (m_liveGrid) {
            m_liveGrid->toggleStats();
            statusBar()->showMessage(tr("Stream statistics toggled (F2)"), 2000);
        }
    });
}

void MainWindow::setActiveTab(QToolButton* button) {
    for (QToolButton* btn : m_tabButtons) {
        btn->setChecked(btn == button);
    }
}

void MainWindow::onAddCamera() {
    AddCameraDialog dialog(m_onvifClient.get(), this);
    
    if (dialog.exec() == QDialog::Accepted) {
        CameraInfo info = dialog.getCameraInfo();
        QString id = m_deviceRegistry->addCamera(info);
        statusBar()->showMessage(tr("Camera added: %1").arg(info.name), 3000);
    }
}

void MainWindow::onDiscoverCameras() {
    statusBar()->showMessage(tr("Discovering cameras..."));
    m_onvifClient->discover(5000);
}

void MainWindow::onCameraSelected(const QString& cameraId) {
    m_selectedCameraId = cameraId;
    CameraInfo info = m_deviceRegistry->getCamera(cameraId);
    statusBar()->showMessage(tr("Selected: %1").arg(info.name), 2000);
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

void MainWindow::startLiveStream(const QString& cameraId, int slot) {
    CameraInfo info = m_deviceRegistry->getCamera(cameraId);
    if (info.id.isEmpty()) {
        return;
    }

    const int placed = m_liveGrid->assignCamera(cameraId, info.name, slot);
    if (placed < 0) {
        statusBar()->showMessage(tr("No free channel. Remove a camera from the live view first."), 4000);
        return;
    }

    onShowLiveView();
    m_liveGrid->showSlot(placed);   // 다른 페이지의 칸에 들어갔으면 그 페이지로 넘긴다
    syncLiveStreams();

    if (m_streamManager->getStreamReceiver(cameraId)) {
        QString streamType = useSubStreamFor(cameraId) ? tr("sub-stream") : tr("main-stream");
        statusBar()->showMessage(tr("Connected: %1 (%2), CH %3").arg(info.name, streamType).arg(placed + 1), 3000);
    }
}

void MainWindow::onCameraEditRequested

(const QString& cameraId) {
    if (!m_adminAccess) {
        return;
    }
    CameraInfo info = m_deviceRegistry->getCamera(cameraId);
    if (info.id.isEmpty()) {
        return;
    }

    AddCameraDialog dialog(m_onvifClient.get(), this);
    dialog.setCameraInfo(info);

    if (dialog.exec() == QDialog::Accepted) {
        CameraInfo updated = dialog.getCameraInfo();
        updated.id = cameraId;
        m_deviceRegistry->updateCamera(updated);
        statusBar()->showMessage(tr("Camera updated: %1").arg(updated.name), 3000);
    }
}

void MainWindow::onStreamStopped(const QString& cameraId) {
    if (m_restartingStreams) {
        return;   // syncLiveStreams 가 끄는 중(페이지 넘김, 메인/서브 전환). 그리드의 배정은 유지한다.
    }
    if (m_liveGrid) {
        m_liveGrid->removeStream(cameraId);
    }
}

void MainWindow::onStreamError(const QString& cameraId, const QString& message) {
    CameraInfo info = m_deviceRegistry->getCamera(cameraId);
    QString name = info.name.isEmpty() ? cameraId : info.name;
    statusBar()->showMessage(tr("%1: %2").arg(name, message), 5000);
}

void MainWindow::onLayoutChanged(int layout) {
    m_liveGrid->setLayout(layout);
    
    syncLiveStreams();
    
    statusBar()->showMessage(tr("Layout: %1 cells").arg(layout), 2000);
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
    QMessageBox::about(this, tr("About VMS"),
        tr("<h3>VMS - Video Management System</h3>"
           "<p>Version 1.0.0</p>"
           "<p>A modern IP camera management system built with Qt6 and FFmpeg.</p>"));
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
    settings.setValue("geometry", saveGeometry());
    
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

    QAction* playAction = menu.addAction(tr("Play"), this, [this, cameraId]() {
        m_liveGrid->setPaused(cameraId, false);
        syncLiveStreams();
    });
    playAction->setEnabled(paused);

    QAction* stopAction = menu.addAction(tr("Stop"), this, [this, cameraId]() {
        m_liveGrid->setPaused(cameraId, true);
        syncLiveStreams();
    });
    stopAction->setEnabled(!paused);

    QMenu* streamMenu = menu.addMenu(tr("Stream"));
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
    addStreamAction(tr("Auto (by layout)"), StreamChoice::Auto);
    addStreamAction(tr("Main"), StreamChoice::Main);
    addStreamAction(tr("Sub"), StreamChoice::Sub);

    menu.addSeparator();
    menu.addAction(tr("Playback"), this, [this, cameraId]() { openPlaybackFor(cameraId); });

    menu.addSeparator();
    menu.addAction(tr("Remove from View"), this, [this, cameraId]() {
        m_liveGrid->removeStream(cameraId);
        syncLiveStreams();
    });

    menu.exec(pos);
}

// 그 카메라의 녹화를 보러 Playback 탭으로 간다. 녹화 목록을 불러오는 UI 는 아직 없어서
// 지금은 탭을 열고 카메라만 넘겨 둔다.
void MainWindow::openPlaybackFor(const QString& cameraId) {
    m_playbackView->setCameraId(cameraId);
    onShowPlayback();
    const QString name = m_deviceRegistry->getCamera(cameraId).name;
    statusBar()->showMessage(tr("Playback: %1 (recording browser is not implemented yet)").arg(name), 5000);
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
    const QList<CameraInfo> cameras = m_deviceRegistry->getAllCameras();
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
        if (!m_deviceRegistry->contains(id)) {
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
            statusBar()->showMessage(tr("Failed to connect to %1").arg(m_deviceRegistry->getCamera(id).name), 3000);
        }
    }
}
