#ifndef MAIN_WINDOW_H
#define MAIN_WINDOW_H

#include <QMainWindow>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QToolButton>
#include <QLabel>
#include <QSplitter>
#include <QHash>
#include <memory>

class DeviceRegistry;
class StreamManager;
class OnvifClient;
class VideoGrid;
class CameraTree;
class PlaybackView;
class DeviceManageWidget;
class SystemSettingsWidget;
class Database;
struct UserAccount;

class MainWindow : public QMainWindow {
    Q_OBJECT
    
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow();

    // 로그인 대화상자가 사용자를 확인할 때 쓴다. DB 를 열지 못했으면 isOpen() 이 false 다.
    Database* database() const;
    // 로그인한 사용자를 알려 준다. 관리자가 아니면 Device Manage / Sys. Settings 탭과 카메라 편집을 막는다.
    // 로그인을 요구하지 않는 설정에서는 부르지 않으며, 그때는 제한이 없다.
    void setCurrentUser(const UserAccount& user);

private slots:
    void onAddCamera();
    void onDiscoverCameras();
    void onCameraSelected(const QString& cameraId);
    void onCameraDoubleClicked(const QString& cameraId);
    void onCameraDropped(const QString& cameraId, int slot);
    void onCameraEditRequested(const QString& cameraId);
    void onStreamStopped(const QString& cameraId);
    void onStreamError(const QString& cameraId, const QString& message);
    void onLayoutChanged(int layout);
    void onLiveContextMenu(int slot, const QString& cameraId, const QPoint& pos);
    void onShowLiveView();
    void onShowDeviceManage();
    void onShowPlayback();
    void onShowRecordSchedule();
    void onShowSettings();
    void onAbout();
    // 설정 탭에서 Apply 를 눌렀다. 실행 중에 바로 반영할 수 있는 값(창 제목)을 다시 읽는다.
    void onSettingsApplied();

private:
    void setupUi();
    void setupHeaderBar();
    void setupSidePanel();
    void setupCentralArea();
    void setupLayoutButtons();
    void setupConnections();
    void loadSettings();
    void saveSettings();
    void setActiveTab(QToolButton* button);
    void updateWindowTitle();
    bool shouldUseSubStream() const;
    // 라이브 칸의 팝업 메뉴에서 고르는 스트림. Auto 는 분할 수에 따라(1분할 메인, 그 밖은 서브).
    enum class StreamChoice { Auto, Main, Sub };
    // 그 카메라를 서브 스트림으로 받아야 하는가. 사용자가 고른 값이 있으면 그것, 없으면 shouldUseSubStream().
    bool useSubStreamFor(const QString& cameraId) const;
    void openPlaybackFor(const QString& cameraId);
    // 그리드에서 지금 보이는 카메라의 스트림을 켜고(메인/서브도 맞추고) 나머지 라이브 스트림은 끈다.
    void syncLiveStreams();

    // 선언 순서가 곧 파괴 역순이다. StreamManager 는 DeviceRegistry 를 참조하므로 뒤에 선언한다.
    std::unique_ptr<DeviceRegistry> m_deviceRegistry;
    std::unique_ptr<StreamManager> m_streamManager;
    std::unique_ptr<OnvifClient> m_onvifClient;
    
    // Header buttons
    QToolButton* m_liveBtn = nullptr;
    QToolButton* m_deviceManageBtn = nullptr;
    QToolButton* m_playbackBtn = nullptr;
    QToolButton* m_recordScheduleBtn = nullptr;
    QToolButton* m_settingsBtn = nullptr;
    QVector<QToolButton*> m_tabButtons;
    
    // Main areas
    QStackedWidget* m_stackedWidget = nullptr;
    VideoGrid* m_liveGrid = nullptr;
    PlaybackView* m_playbackView = nullptr;
    DeviceManageWidget* m_deviceManageWidget = nullptr;
    QWidget* m_recordSchedulePage = nullptr;
    SystemSettingsWidget* m_settingsWidget = nullptr;

    // 로그인한 사용자가 관리자가 아니면 false. 로그인 없이 쓰면 true.
    bool m_adminAccess = true;
    QString m_currentUserName;
    
    // Side panel
    CameraTree* m_cameraTree = nullptr;
    
    // Layout buttons
    QWidget* m_layoutBar = nullptr;
    
    // Status
    QLabel* m_statusLabel = nullptr;
    
    QString m_selectedCameraId;

    // 카메라 id → 사용자가 고른 스트림. 없으면 Auto. 그리드에서 빠지면 지운다. 저장하지 않는다.
    QHash<QString, StreamChoice> m_streamChoice;

    // syncLiveStreams 가 스트림을 끄고 켜는 동안 true. 이때 오는 streamStopped 는 그리드의 배정을 유지한다.
    bool m_restartingStreams = false;

    // 카메라를 그리드의 채널 칸에 배정하고 라이브를 시작한다. slot 이 -1 이면 첫 빈 칸.
    void startLiveStream(const QString& cameraId, int slot);
};

#endif // MAIN_WINDOW_H
