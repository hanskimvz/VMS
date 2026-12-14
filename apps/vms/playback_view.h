#ifndef PLAYBACK_VIEW_H
#define PLAYBACK_VIEW_H

#include <QDate>
#include <QDateTime>
#include <QList>
#include <QPointer>
#include <QTimer>
#include <QWidget>
#include <functional>
#include "camera_event.h"
#include "recording_info.h"

class CameraDirectory;
class EngineClient;
class MediaStream;
class StreamReceiver;
class TimelineWidget;
class VideoWidget;
class QComboBox;
class QDateEdit;
class QGridLayout;
class QLabel;
class QNetworkReply;
class QPushButton;
struct ApiResult;
struct VideoFrame;

// 녹화 재생 화면. 카메라와 날짜를 고르면 그날의 녹화 구간을 타임라인에 그리고(GET /recordings/timeline),
// 타임라인을 누르면 그 시각부터 엔진이 녹화를 읽어 보내 준다(WS /ws/playback, MediaStream).
// 이 화면은 파일을 직접 열지 않는다. 받은 패킷을 StreamReceiver(중계 입력)로 디코드해 보여 줄 뿐이다.
//
// 탐색·배속·일시 정지는 같은 연결에 제어 메시지로 보낸다. 현재 위치는 받은 그림의 실제 시각이다.
// 타임라인은 고른 날짜의 0시부터 24시(이 PC 의 지역 시각)이고, 위치 값은 그날 0시부터의 밀리초다.
class PlaybackView : public QWidget {
    Q_OBJECT

public:
    explicit PlaybackView(QWidget* parent = nullptr);
    ~PlaybackView();

    // 엔진 연결과 카메라 목록. 둘 다 이 화면보다 오래 살아야 한다.
    void setEngine(EngineClient* client, CameraDirectory* cameras);
    // 이 카메라를 고르고 오늘의 녹화 구간을 불러온다 (라이브 칸 메뉴의 Playback).
    void setCameraId(const QString& cameraId);
    // 이 카메라의 녹화를 이 시각부터 재생한다 (실행 옵션 --playback).
    void startAt(const QString& cameraId, const QDateTime& time);
    // 타임라인에 보이는 범위를 이 분 수로 (재생 위치를 가운데에). 실행 옵션 --timeline-minutes, 시험용.
    void setTimelineSpanMinutes(int minutes);
    // 이 카메라의 이 시각이 들어 있는 녹화 세그먼트를 파일로 받는다 (실행 옵션 --export. 화면의 Save Clip 과 같은 길).
    void exportAt(const QString& cameraId, const QDateTime& time, const QString& filePath);
    // 이 카메라의 from ~ to 구간을 파일 하나로 받는다 (화면의 Save Clip, 실행 옵션 --export-seconds).
    // filePath 가 비어 있으면 저장할 곳을 묻는다.
    // 지금 보이는 그림을 스냅샷 폴더에 JPEG 로 남긴다 ("스냅샷" 버튼, 실행 옵션 --snapshot-at). 결과는 상태 줄에 나온다.
    void saveSnapshot();
    // 지금 보이는 시각에 북마크를 남긴다 ("북마크" 버튼의 첫 항목, 실행 옵션 --bookmark). 그림이 아직 없으면 아무것도 하지 않는다.
    void addBookmark(const QString& text);
    // alsoCameras: 같은 구간을 함께 저장할 다른 카메라들 (함께 재생 중인 카메라). 첫 파일 옆에
    // "<첫 파일 이름>_<카메라 이름>.mkv" 로, 하나씩 차례로 받는다. 녹화가 없는 카메라는 건너뛴다.
    void exportRange(const QString& cameraId, const QDateTime& from, const QDateTime& to, const QString& filePath,
                     const QStringList& alsoCameras = QStringList());
    // 함께 재생할 카메라들 (많아야 MAX_COMPANIONS 대; 고른 카메라 자신과 모르는 id 는 뺀다). 재생 중이면 지금 위치에서 바로 붙는다.
    // "함께 보기" 버튼의 메뉴와 실행 옵션 --playback-with 가 부른다.
    void setCompanions(const QStringList& cameraIds);
    static constexpr int MAX_COMPANIONS = 3;

private slots:
    void onPlayPause();
    void onStop();
    void onStep();
    void onExport();
    void onEventStep(int direction);   // -1: 이전 이벤트, +1: 다음 이벤트
    void onSpeedChanged(int index);
    void onTimelineClicked(int64_t position);
    void onFrame(const VideoFrame& frame);

private:
    enum class State { Stopped, Playing, Paused, Ended };

    // 함께 재생하는 카메라 하나. 고른 카메라(주 화면)의 재생·탐색·배속·정지를 그대로 따라 한다.
    // 연결과 디코더는 카메라마다 따로이고, 엔진이 각자 실제 속도로 보내므로 같은 시각에서 시작하면 나란히 간다.
    // 녹화가 비어 건너뛰어 앞서 가면 주 화면이 따라올 때까지 세워 두고(held), 뒤처지면 주 화면의 위치로 옮긴다 (syncCompanions).
    struct Companion {
        QString cameraId;
        VideoWidget* widget = nullptr;
        MediaStream* media = nullptr;
        StreamReceiver* receiver = nullptr;
        qint64 positionMs = 0;      // 마지막으로 보여 준 그림의 시각 (UTC ms)
        qint64 lastSeekMs = 0;      // 위치를 옮긴 때 (이 PC 의 시계). 바로 뒤의 위치 값은 옛것일 수 있다
        bool held = false;          // 앞서 가서 세워 둔 상태
        bool ended = false;         // 이 뒤로 녹화가 없다
    };
    void companionPlayFrom(Companion* companion, const QDateTime& time);
    void closeCompanion(Companion* companion);
    void removeCompanion(Companion* companion);
    void arrangeVideos();
    void syncCompanions();
    void showCompanionMenu();
    void showBookmarkMenu();

    void setupUi();
    void refreshCameraList();
    void loadTimeline();
    void loadEvents();
    void showEventMarkers();
    // 종류 선택에 맞는 이벤트(시각 순). 선택이 없으면 전부.
    QList<CameraEvent> visibleEvents() const;
    void refreshEventFilter();
    void playFrom(const QDateTime& time);
    void closeStream();
    void setState(State state);
    void showStatus(const QString& text);
    // 내려받기 하나를 시작하고 진행·끝을 화면에 알린다. start 는 EngineClient 의 내려받기 함수를 부른다.
    void beginDownload(const QString& range, const QString& target, const QString& firstStatus,
                       const std::function<QNetworkReply*(std::function<void(qint64, qint64)>,
                                                          std::function<void(const ApiResult&)>)>& start);
    double currentSpeed() const;
    QString selectedCameraId() const;
    QDateTime dayStart() const;          // 고른 날짜의 0시 (지역 시각)
    QDateTime firstRecordedTime() const; // 그날 첫 녹화의 시작. 없으면 invalid

    EngineClient* m_client = nullptr;
    CameraDirectory* m_cameras = nullptr;

    MediaStream* m_media = nullptr;         // 재생 연결. 이 위젯의 자식
    StreamReceiver* m_receiver = nullptr;   // 디코드 스레드. 재생하는 동안만 있다

    VideoWidget* m_videoWidget = nullptr;
    QWidget* m_videoArea = nullptr;         // 주 화면과 함께 보는 화면들을 담는다
    QGridLayout* m_videoLayout = nullptr;
    QPushButton* m_companionButton = nullptr;
    QList<Companion*> m_companions;
    QTimer m_syncTimer;                     // 재생 중 1초마다 함께 보는 화면의 위치를 주 화면에 맞춘다
    TimelineWidget* m_timeline = nullptr;
    QComboBox* m_cameraCombo = nullptr;
    QDateEdit* m_dateEdit = nullptr;
    QPushButton* m_playButton = nullptr;
    QPushButton* m_stopButton = nullptr;
    QPushButton* m_stepButton = nullptr;
    QPushButton* m_exportButton = nullptr;
    QPushButton* m_snapshotButton = nullptr;
    QPushButton* m_bookmarkButton = nullptr;
    QPushButton* m_prevEventButton = nullptr;
    QPushButton* m_nextEventButton = nullptr;
    QComboBox* m_eventFilterCombo = nullptr;   // 이벤트 종류(topic). 첫 항목은 "전체"
    QLabel* m_timeLabel = nullptr;
    QLabel* m_statusLabel = nullptr;
    QComboBox* m_speedCombo = nullptr;
    QComboBox* m_spanCombo = nullptr;          // 타임라인에 보이는 범위 (하루 ~ 2분). 휠로 바꾸면 그 길이를 글로 보여 준다

    State m_state = State::Stopped;
    QString m_playingCameraId;
    QList<RecordedRange> m_ranges;      // 타임라인에 그린 구간 (UTC)
    QList<CameraEvent> m_events;        // 고른 카메라·날짜의 이벤트 (시각 순)
    int m_eventSerial = 0;
    qint64 m_positionMs = 0;            // 마지막으로 보여 준 그림의 실제 시각 (UTC ms). 0 이면 아직 없음
    QTimer m_reloadTimer;               // 녹화 중인 날을 보고 있을 때 구간을 주기적으로 다시 읽는다
    int m_timelineSerial = 0;
    bool m_firstPictureLogged = false;
    QPointer<QNetworkReply> m_download;  // 받는 중인 클립. 없으면 null
    struct ClipJob {
        QString cameraId;
        QDateTime from;
        QDateTime to;
        QString target;
    };
    void startClipJob(const ClipJob& job);
    QList<ClipJob> m_clipQueue;          // 아직 받지 않은 클립 (여러 카메라를 함께 저장할 때)
    int m_clipTotal = 0;                 // 이번에 저장하는 클립 수 (1 이면 카메라 하나)
    int m_clipIndex = 0;                 // 지금 받는 것이 몇 번째인지 (1부터)
    int m_clipSaved = 0;                 // 저장에 성공한 수
    QString m_clipFolder;                // 첫 파일의 폴더 (끝났을 때 알려 준다)
    bool m_clipWithCompanions = true;    // Save Clip 대화상자의 "함께 재생 중인 카메라도"
    int m_clipSeconds = 60;              // Save Clip 대화상자에서 마지막으로 고른 길이
    bool m_exportLookup = false;         // 어느 세그먼트인지 엔진에 묻는 중
};

#endif // PLAYBACK_VIEW_H
