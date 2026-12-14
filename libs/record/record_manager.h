#ifndef RECORD_MANAGER_H
#define RECORD_MANAGER_H

#include <QObject>
#include <QHash>
#include <QStringList>
#include <QTimer>
#include "camera.h"
#include "camera_event.h"
#include "recording_info.h"
#include "record_session.h"

class DeviceRegistry;
class StreamHub;

// 등록된 카메라마다 RecordSession 하나를 유지하고, 세션이 알려주는 세그먼트와 이벤트를 DB 에 쓴다.
// DeviceRegistry 의 cameraAdded/Updated/Removed 를 따라 세션을 만들고, 다시 만들고, 없앤다.
// 모든 슬롯과 DB 쓰기는 이 객체의 스레드(메인)에서 일어난다.
class RecordManager : public QObject {
    Q_OBJECT

public:
    struct Options {
        QString storageRoot;
        int segmentSeconds = 600;
        // 비어 있으면 등록된 카메라 전부. 있으면 id 나 이름이 일치하는 카메라만 (디버깅용).
        QStringList cameraFilter;
        bool dumpMetadata = false;   // RecordSession::Config::dumpMetadata 로 전달
        // 라이브 중계용 허브. 주면 세션마다 "<cameraId>/main" 스트림을 열고 받은 패킷을 넣는다.
        // 이 객체보다 오래 살아야 한다.
        StreamHub* hub = nullptr;
    };

    RecordManager(DeviceRegistry* registry, const Options& options, QObject* parent = nullptr);
    ~RecordManager();

    // 지난 실행이 닫지 못한 세그먼트 행을 정리하고, 등록된 카메라의 세션을 모두 시작한다.
    void start();
    // 모든 세션을 멈추고 기다린다. 열려 있던 세그먼트는 닫혀 DB 에 반영된다.
    void stopAll();

    int sessionCount() const { return m_sessions.size(); }
    // 이 카메라의 메인 스트림을 녹화 세션이 잡고 있는지. 있으면 메인 스트림 상태는 이 클래스가 기록한다.
    bool hasSession(const QString& id) const { return m_sessions.contains(id); }

signals:
    // DB 에 반영한 뒤에 낸다. 엔진이 API 의 이벤트 채널로 클라이언트에 알리는 데 쓴다.
    void segmentStarted(const RecordingInfo& info);
    void segmentFinished(const RecordingInfo& info);
    void cameraEventStored(const CameraEvent& event);
    // 이 카메라의 녹화 세션을 만들기 직전에 낸다 (허브에 메인 스트림을 열기 전). 녹화하지 않던 카메라의 메인 스트림을
    // 라이브용으로 열어 둔 쪽(LiveSessionManager)이 여기서 닫아야 한다: 카메라에 접속이 둘 생기고 허브에 두 번 들어간다.
    void sessionStarting(const QString& cameraId);

private slots:
    void onCameraAdded(const QString& id);
    void onCameraUpdated(const QString& id);
    void onCameraRemoved(const QString& id);

    void onConnected(const QString& cameraId, const QString& streams);
    void onDisconnected(const QString& cameraId, const QString& reason);
    void onSegmentStarted(const RecordingInfo& info);
    void onSegmentFinished(const RecordingInfo& info);
    void onCameraEvent(const CameraEvent& event);
    void onRecordingFailed(const QString& cameraId, const QString& reason);
    void onSegmentDiscarded(const RecordingInfo& info);
    void onRecordingResumed(const QString& cameraId);

private:
    bool accepts(const QString& id, const QString& name) const;
    // 지금 이 카메라를 녹화해야 하는가: 필터에 들고, 녹화가 켜져 있고(recordEnabled), 주간 일정이 지금을 허락한다.
    bool shouldRecord(const CameraInfo& camera) const;
    // 일정에 맞춰 세션을 시작하거나 멈춘다 (m_scheduleTimer 가 20초마다 부른다).
    void applySchedule();
    void startSession(const QString& id);
    void stopSession(const QString& id);
    void repairUnfinishedRecordings();
    QString displayName(const QString& cameraId) const;

    DeviceRegistry* m_registry;
    Options m_options;
    QHash<QString, RecordSession*> m_sessions;
    // 세션이 마지막으로 알린 접속 여부(true = 접속됨)와 끊긴 사유. 세션을 유지한 채 카메라가 수정되면
    // 등록부가 지운 스트림 상태를 이것으로 되살린다.
    struct LinkState { bool connected = false; QString reason; };
    QHash<QString, LinkState> m_linkStates;
    // 디스크에 쓰지 못하고 있는 카메라 → 실패가 시작된 시각(ms). 그동안 그 카메라의 recording 은 false 다.
    QHash<QString, qint64> m_writeFailedSince;
    QHash<QString, QString> m_writeFailReason;
    void storeSystemEvent(const QString& cameraId, const QString& topic, const QString& data);
    bool m_started = false;
    QTimer m_scheduleTimer;
    qint64 m_scheduleClockOffsetSeconds = 0;   // 시험용: 환경 변수 VMS_RECORD_SCHEDULE_OFFSET (일정을 볼 때의 시계를 민다)
};

#endif // RECORD_MANAGER_H
