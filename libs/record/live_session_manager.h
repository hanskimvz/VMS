#ifndef LIVE_SESSION_MANAGER_H
#define LIVE_SESSION_MANAGER_H

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QString>
#include <QTimer>

class DeviceRegistry;
class RecordManager;
class RecordSession;
class StreamHub;

// 라이브로 보는 사람이 있을 때만 여는 카메라 세션을 관리한다 (doc/engine-architecture.md 4.3절).
//
//   - 서브 스트림: 첫 구독자가 생길 때 열고, 마지막 구독자가 떠난 뒤 IDLE_CLOSE_MS 가 지나면 닫는다
//     (페이지를 넘길 때마다 카메라에 붙었다 떨어지지 않도록).
//   - 메인 스트림: 녹화 세션이 있으면 그 세션의 패킷을 함께 쓰므로 여기서는 아무것도 열지 않는다.
//     녹화하지 않는 카메라(--no-record, --camera 로 걸러진 것)만 서브와 같은 방식으로 연다.
//
// 세션은 녹화하지 않는 RecordSession(Config::record = false)이다. 받은 패킷을 StreamHub 에 넣기만 한다.
// 세션의 접속 여부는 등록부의 스트림 상태로 기록한다(camera.status 로 나간다).
// 메인 스레드에서만 쓴다. registry, recorder, hub 는 이 객체보다 오래 살아야 한다.
class LiveSessionManager : public QObject {
    Q_OBJECT

public:
    static constexpr int IDLE_CLOSE_MS = 10 * 1000;

    // recorder 는 nullptr 이어도 된다.
    LiveSessionManager(DeviceRegistry* registry, RecordManager* recorder, StreamHub* hub, QObject* parent = nullptr);
    ~LiveSessionManager();

    // 그 스트림이 허브에 있게 한다. 이미 있으면(녹화 세션의 것 포함) 그대로 true. 카메라가 없으면 false.
    // 돌아온 직후 허브에 구독을 걸면 된다. 접속은 그 뒤에 이루어지고 상태는 stream.state 로 전해진다.
    bool ensureStream(const QString& cameraId, bool subStream);

    // 이 스트림을 여기서 연 세션이 잡고 있는지. 헬스 체크가 같은 스트림을 또 열어 보지 않게 하는 데 쓴다.
    bool ownsStream(const QString& cameraId, bool subStream) const;

    void stopAll();
    int sessionCount() const { return m_entries.size(); }

private:
    struct Entry {
        RecordSession* session = nullptr;
        QString cameraId;
        bool subStream = false;
        bool idle = false;
        QElapsedTimer idleSince;
    };

    void stopEntry(const QString& key, const QString& reason);
    void onIdleTimer();
    void onCameraUpdated(const QString& id);
    void onCameraRemoved(const QString& id);

    DeviceRegistry* m_registry;
    RecordManager* m_recorder;
    StreamHub* m_hub;
    QHash<QString, Entry> m_entries;   // 허브의 스트림 키 → 세션
    QTimer m_idleTimer;
};

#endif // LIVE_SESSION_MANAGER_H
