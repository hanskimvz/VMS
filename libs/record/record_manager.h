#ifndef RECORD_MANAGER_H
#define RECORD_MANAGER_H

#include <QObject>
#include <QHash>
#include <QStringList>
#include "camera_event.h"
#include "recording_info.h"
#include "record_session.h"

class DeviceRegistry;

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
    };

    RecordManager(DeviceRegistry* registry, const Options& options, QObject* parent = nullptr);
    ~RecordManager();

    // 지난 실행이 닫지 못한 세그먼트 행을 정리하고, 등록된 카메라의 세션을 모두 시작한다.
    void start();
    // 모든 세션을 멈추고 기다린다. 열려 있던 세그먼트는 닫혀 DB 에 반영된다.
    void stopAll();

    int sessionCount() const { return m_sessions.size(); }

private slots:
    void onCameraAdded(const QString& id);
    void onCameraUpdated(const QString& id);
    void onCameraRemoved(const QString& id);

    void onConnected(const QString& cameraId, const QString& streams);
    void onDisconnected(const QString& cameraId, const QString& reason);
    void onSegmentStarted(const RecordingInfo& info);
    void onSegmentFinished(const RecordingInfo& info);
    void onCameraEvent(const CameraEvent& event);

private:
    bool accepts(const QString& id, const QString& name) const;
    void startSession(const QString& id);
    void stopSession(const QString& id);
    void repairUnfinishedRecordings();
    QString displayName(const QString& cameraId) const;

    DeviceRegistry* m_registry;
    Options m_options;
    QHash<QString, RecordSession*> m_sessions;
    bool m_started = false;
};

#endif // RECORD_MANAGER_H
