#ifndef MAIN_WINDOW_H
#define MAIN_WINDOW_H

#include <QDateTime>
#include <QTimer>
#include <QList>
#include "camera_event.h"
#include <QMainWindow>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QToolButton>
#include <QLabel>
#include <QSplitter>
#include <QHash>
#include <QStringList>
#include <memory>

class EngineClient;
class EngineSettingsMirror;
class QPushButton;
class QComboBox;
class QShortcut;
class QFrame;
class QListWidget;
class QLineEdit;
class EngineCameraEditor;
class RemoteDeviceRegistry;
class StreamManager;
class OnvifGateway;
class DiscoveryGateway;
class VideoGrid;
class CameraTree;
class AiSearchView;
class EventLogView;
class PlaybackView;
class RecordScheduleView;
class PtzControl;
class DeviceManageWidget;
class SystemSettingsWidget;
struct UserAccount;

class MainWindow : public QMainWindow {
    Q_OBJECT
    
public:
    // engineUrl 이 비어 있으면 설정(AppSettings::engineUrl)의 주소에 붙는다.
    explicit MainWindow(const QString& engineUrl = QString(), QWidget* parent = nullptr);
    ~MainWindow();

    // 로그인 대화상자가 사용자를 확인할 때 쓴다. DB 를 열지 못했으면 isOpen() 이 false 다.
    // 로그인한 사용자를 알려 준다. 관리자가 아니면 Device Manage / Sys. Settings 탭과 카메라 편집을 막는다.
    // 로그인을 요구하지 않는 설정에서는 부르지 않으며, 그때는 제한이 없다.
    void setCurrentUser(const UserAccount& user);
    // 엔진에서 카메라 목록을 처음 받으면 이 카메라들(id 또는 이름)을 라이브에 올린다. 실행 옵션 --live 용.
    void openLiveAtStartup(const QStringList& cameras) { m_startupLive = cameras; }
    // 목록을 받으면 이 그룹의 카메라들로 라이브 화면을 채운다 (--live-group, 빈 글자 = 기본 그룹; 시험용).
    void openLiveGroupAtStartup(const QString& group) { m_startupLiveGroup = group; m_hasStartupLiveGroup = true; }
    // 엔진에 붙으면 AI 검색 탭을 열고 이 키워드(비어 있어도 된다)로 최근 30일을 찾는다. 실행 옵션 --ai-search 용.
    void openAiSearchAtStartup(const QString& keyword) { m_startupSearch = true; m_startupSearchKeyword = keyword; }
    // 같은 일을 문장으로 한다 (자연어 검색). 실행 옵션 --ai-query 용.
    void setAiSearchSortAtStartup(bool byRelevance) { m_startupSearchByRelevance = byRelevance; }
    void setAiSearchCaptureAtStartup(int number) { m_startupSearchCapture = number; }
    void openAiQueryAtStartup(const QString& question) { m_startupSearch = true; m_startupSearchIsQuestion = true; m_startupSearchKeyword = question; }
    // 엔진에서 알림 목록을 받으면 그 목록을 펼쳐 둔다. 실행 옵션 --ai-alerts 용 (시험용).
    void openAiAlertsAtStartup() { m_startupAlerts = true; }
    // 카메라 목록을 받으면 녹화 일정 탭을 연다. 실행 옵션 --record-schedule 용 (시험용).
    void openRecordScheduleAtStartup() { m_startupRecordSchedule = true; }
    // 카메라 목록을 받으면 이 카메라(id 또는 이름)를 라이브에 올리고 PTZ 패널을 연다. 실행 옵션 --ptz 용 (시험용).
    // holdSeconds 를 주면 "오른쪽" 버튼을 그만큼 누른 것처럼 한다 (--ptz-hold).
    // 시작하고 seconds 초 뒤에, 보이는 라이브 칸 전부(재생 탭이 열려 있으면 그 그림)의 스냅샷을 남긴다 (--snapshot-at, 시험용).
    void snapshotAtStartup(int seconds);
    // 시작하고 4초 뒤에, 보이는 라이브 칸마다 왼쪽 위 1/4 지점에서 휠을 steps 칸 굴린다 (--live-zoom, 시험용).
    void zoomLiveAtStartup(int steps);
    // 전체 화면: 머리 줄, 카메라 트리, 레이아웃 줄, 상태 표시줄을 숨기고 보던 탭만 화면 가득 보여 준다 (F11, Esc 로 나온다).
    // 실행 옵션 --fullscreen 은 창을 띄운 뒤 이것을 부른다.
    void setFullScreenView(bool on);
    bool isFullScreenView() const { return m_fullScreenView; }
    // 이번 실행 동안 라이브 페이지를 seconds 초마다 넘긴다. 저장하지 않는다 (--live-sequence, 시험용).
    void startLiveSequenceForThisRun(int seconds) { setLiveSequence(true, seconds); }
    void openPtzAtStartup(const QString& camera, int holdSeconds = 0) { m_startupPtz = camera; m_startupPtzHold = holdSeconds; }
    // --playback 으로 연 타임라인에 보일 범위(분). 0 = 하루 전체. 실행 옵션 --timeline-minutes 용.
    void setTimelineMinutesAtStartup(int minutes) { m_startupTimelineMinutes = minutes; }
    // --playback 과 함께: 재생을 시작하고 4초 뒤에 그 위치에 이 글의 북마크를 남긴다. 실행 옵션 --bookmark 용 (시험용).
    // 카메라 목록을 받으면 이벤트 탭을 열고 기간 목록의 period 번째(0: 1시간 ~ 3: 30일)를 읽는다. 실행 옵션 --events 용 (시험용).
    void openEventsAtStartup(int period, const QString& csvFile = QString()) { m_startupEvents = period; m_startupEventsCsv = csvFile; }
    void addBookmarkAtStartup(const QString& text) { m_startupBookmark = text; m_hasStartupBookmark = true; }
    // --playback 과 함께: 이 카메라들(id 또는 이름)을 함께 재생한다. 실행 옵션 --playback-with 용 (시험용).
    void setPlaybackCompanionsAtStartup(const QStringList& cameras) { m_startupCompanions = cameras; }
    // 카메라 트리의 검색 상자에 이 글자를 넣어 둔다. 실행 옵션 --tree-filter 용 (시험용).
    void setTreeFilterAtStartup(const QString& text);
    // "<id|name>@<ISO 시각>". 목록을 처음 받으면 Playback 탭에서 그 시각부터 재생한다 (시험용).
    // exportFile 을 주면 재생 대신 저장한다: exportSeconds 가 0 이면 그 시각의 세그먼트, 아니면 그 길이의 구간.
    void openPlaybackAtStartup(const QString& spec, const QString& exportFile = QString(), int exportSeconds = 0) {
        m_startupPlayback = spec;
        m_startupExport = exportFile;
        m_startupExportSeconds = exportSeconds;
    }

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
    void onShowAiSearch();
    void onShowEvents();
    void onShowSettings();
    void onAbout();
    // 설정 탭에서 Apply 를 눌렀다. 실행 중에 바로 반영할 수 있는 값(창 제목)을 다시 읽는다.
    void onSettingsApplied();
    // 엔진과의 연결 상태가 바뀌었다. 상태 표시줄의 표시를 고친다.
    void updateEngineStatus();
    void onAiAlert(const CameraEvent& event);
    void onAiAlertClicked();
    void onChangeEngine();

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    // 최근 24시간의 이상 상황을 엔진에서 읽는다 (접속할 때마다). 끊겨 있던 동안의 것은 새 알림으로 센다.
    void loadAiAlerts();
    void refreshAiAlertButton();
    void showAiAlertPanel(bool show);
    void placeAiAlertPanel();
    void playAiAlert(int row);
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
    // 라이브 화면의 배치(어느 채널 칸에 어느 카메라, 보고 있던 페이지)를 엔진 주소별로 기억한다
    // (QSettings 의 liveView/<주소>). 카메라 목록을 받으면 되살리고, 배치가 바뀔 때마다 저장한다.
    void restoreLiveView();
    void saveLiveView();
    QString liveViewKey() const;
    // 라이브 화면의 오른쪽 아래에 그 카메라의 PTZ 패널을 연다 (이미 열려 있으면 카메라만 바꾼다).
    void saveLiveSnapshot(const QString& cameraId);
    // 라이브 화면을 비우고 그 그룹의 카메라들로 채운다. 대수에 맞는 분할(1 / 4 / 9 / 16)로 바꾸고, 16대가 넘으면 앞의 16대만.
    void showGroupInLive(const QString& group);
    void openPtzFor(const QString& cameraId);
    void closePtz();
    void placePtzPanel();
    // 순환 보기: 켜 두면 라이브 화면이 seconds 초마다 카메라가 있는 다음 페이지로 넘어간다 (레이아웃 줄의 버튼).
    // 한 칸을 크게 보는 중, PTZ 패널이 열린 동안, 다른 탭을 보는 동안, 마우스를 누르고 있는 동안에는 넘기지 않는다.
    void setLiveSequence(bool on, int seconds);
    void onSequenceTick();
    // 지금 페이지를 자동으로 넘겨도 되는가 (라이브 탭을 보고 있고 사용자가 무언가를 하는 중이 아니다).
    bool sequenceMayTurn() const;
    // 그리드에서 지금 보이는 카메라의 스트림을 켜고(메인/서브도 맞추고) 나머지 라이브 스트림은 끈다.
    void syncLiveStreams();

    // 선언 순서가 곧 파괴 역순이다. 엔진 연결 → 카메라 목록 → 그것들을 참조하는 StreamManager 순으로 둔다.
    // 엔진(vms_engine.exe)과의 연결과, 엔진에서 받은 카메라 목록. 이 프로그램은 DB 도 카메라도 직접 건드리지 않는다
    // (예외: 장치 추가 대화상자의 미리보기, 로그인 대화상자).
    std::unique_ptr<EngineClient> m_engineClient;
    std::unique_ptr<RemoteDeviceRegistry> m_remoteRegistry;
    std::unique_ptr<StreamManager> m_streamManager;
    // 카메라 추가·수정·삭제는 모두 이것으로 엔진에 요청한다. 화면 코드가 DB 에 카메라를 직접 쓰지 않는다.
    std::unique_ptr<EngineCameraEditor> m_cameraEditor;
    // ONVIF 조회·설정과 장치 검색도 엔진에 시킨다. 화면 코드는 이 둘의 시그널을 예전 OnvifClient 처럼 쓴다.
    std::unique_ptr<OnvifGateway> m_onvifClient;
    std::unique_ptr<DiscoveryGateway> m_deviceDiscovery;
    // AI 분석이 찾은 이상 상황 알림 (상태 표시줄, 엔진 상태의 왼쪽). 누르면 최근 24시간의 목록(m_aiAlertPanel)이
    // 그 위에 펼쳐지고, 목록의 줄을 누르면 그 시각의 재생으로 간다. 목록이 비어 있으면 숨겨져 있다.
    QPushButton* m_aiAlertButton = nullptr;
    QFrame* m_aiAlertPanel = nullptr;         // 창의 자식(따로 뜨는 창이 아니다): --screenshot 에도 찍힌다
    QListWidget* m_aiAlertList = nullptr;
    QList<CameraEvent> m_aiAlerts;            // 최근 것부터, 많아야 kMaxAiAlerts 개
    int m_aiAlertCount = 0;                   // 아직 목록을 열어 보지 않은 알림의 수
    QString m_aiAlertsEngine;                 // m_aiAlerts 를 읽어 온 엔진의 주소 (엔진을 바꾸면 처음부터)
    bool m_startupAlerts = false;             // --ai-alerts
    bool m_startupRecordSchedule = false;     // --record-schedule
    QString m_liveViewEngine;                 // 배치를 되살린 엔진의 주소. 비어 있으면 아직 되살리지 않았다 (저장하지 않는다)
    QString m_liveViewSaved;                  // 마지막으로 저장한 값 (같으면 다시 쓰지 않는다)
    bool m_closing = false;                   // 끝내는 중: 스트림이 닫히며 배치가 비워지는 것을 저장하지 않는다
    QString m_startupPtz;                     // --ptz
    int m_startupPtzHold = 0;                 // --ptz-hold
    PtzControl* m_ptzPanel = nullptr;         // 창의 자식. 라이브 탭에서만 보인다
    QPushButton* m_engineStatusLabel = nullptr;   // 누르면 접속할 엔진을 바꾸는 대화상자가 열린다
    EngineSettingsMirror* m_engineSettings = nullptr;
    
    // Header buttons
    QToolButton* m_liveBtn = nullptr;
    QToolButton* m_deviceManageBtn = nullptr;
    QToolButton* m_playbackBtn = nullptr;
    QToolButton* m_recordScheduleBtn = nullptr;
    QToolButton* m_settingsBtn = nullptr;
    QToolButton* m_aiSearchBtn = nullptr;
    QToolButton* m_eventsBtn = nullptr;
    QVector<QToolButton*> m_tabButtons;
    
    // Main areas
    QStackedWidget* m_stackedWidget = nullptr;
    VideoGrid* m_liveGrid = nullptr;
    PlaybackView* m_playbackView = nullptr;
    AiSearchView* m_aiSearchView = nullptr;
    EventLogView* m_eventLogView = nullptr;
    DeviceManageWidget* m_deviceManageWidget = nullptr;
    RecordScheduleView* m_recordSchedulePage = nullptr;
    SystemSettingsWidget* m_settingsWidget = nullptr;

    // 로그인한 사용자가 관리자가 아니면 false. 로그인 없이 쓰면 true.
    bool m_adminAccess = true;
    QString m_currentUserName;
    
    // Side panel
    CameraTree* m_cameraTree = nullptr;
    QLineEdit* m_treeSearchBox = nullptr;
    
    // Layout buttons
    QWidget* m_layoutBar = nullptr;
    QPushButton* m_sequenceButton = nullptr;  // 순환 보기 켜기/끄기
    QComboBox* m_sequenceCombo = nullptr;     // 한 페이지를 보여 주는 시간(초)
    QTimer m_sequenceTimer;
    qint64 m_lastAlertTurnMs = 0;             // 알림 때문에 페이지를 넘긴 마지막 시각 (잦은 알림에 화면이 오가지 않게)
    bool m_fullScreenView = false;
    bool m_maximizedBeforeFullScreen = false;  // 전체 화면에서 나올 때 되돌릴 창 상태
    QShortcut* m_fullScreenEscape = nullptr;   // 전체 화면인 동안에만 켜 둔다 (다른 Esc 와 겹치지 않게)
    
    // Status
    QLabel* m_statusLabel = nullptr;
    
    QString m_selectedCameraId;

    // 카메라 id → 사용자가 고른 스트림. 없으면 Auto. 그리드에서 빠지면 지운다. 저장하지 않는다.
    QHash<QString, StreamChoice> m_streamChoice;

    // syncLiveStreams 가 스트림을 끄고 켜는 동안 true. 이때 오는 streamStopped 는 그리드의 배정을 유지한다.
    bool m_restartingStreams = false;

    // 카메라를 그리드의 채널 칸에 배정하고 라이브를 시작한다. slot 이 -1 이면 첫 빈 칸.
    void startLiveStream(const QString& cameraId, int slot);
    QString m_startupPlayback;
    int m_startupTimelineMinutes = 0;
    QStringList m_startupCompanions;   // --playback-with
    int m_startupEvents = -1;          // --events
    QString m_startupEventsCsv;        // --events-csv
    QString m_startupBookmark;         // --bookmark
    bool m_hasStartupBookmark = false;
    int m_startupExportSeconds = 0;   // --export-seconds: 0 이면 세그먼트 하나, 아니면 그 길이의 구간
    QString m_startupExport;     // --export: 재생 대신 그 시각의 세그먼트를 이 파일로 받는다
    bool m_startupSearch = false;       // --ai-search / --ai-query
    bool m_startupSearchIsQuestion = false;
    bool m_startupSearchByRelevance = false;   // --ai-sort relevance
    int m_startupSearchCapture = 0;            // --ai-capture <n>
    QString m_startupSearchKeyword;
    QString m_startupLiveGroup;               // --live-group
    bool m_hasStartupLiveGroup = false;
    QStringList m_startupLive;   // --live 로 받은 카메라(id 또는 이름). 엔진에서 목록을 받으면 한 번 연다
};

#endif // MAIN_WINDOW_H
