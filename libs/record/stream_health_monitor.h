#ifndef STREAM_HEALTH_MONITOR_H
#define STREAM_HEALTH_MONITOR_H

#include <QHash>
#include <QObject>
#include <QString>
#include <QTimer>
#include <functional>
#include <memory>

class DeviceRegistry;
class RecordManager;
class StreamHealthChecker;

// 엔진에서 카메라 스트림이 살아 있는지 주기적으로 확인해 DeviceRegistry::setStreamState 로 써 넣는다.
// 등록부가 cameraStatusChanged 를 내고, API 서버가 그것을 camera.status 로 클라이언트에 알린다.
//
//   - 서브 스트림: 항상 여기서 열어 본다 (엔진에는 아직 서브 스트림 세션이 없다).
//   - 메인 스트림: 녹화 세션이 있는 카메라는 건드리지 않는다. 세션의 접속 여부가 더 정확하고
//     (RecordManager 가 기록한다), 녹화 중인 카메라에 접속을 하나 더 여는 일도 피한다.
//     녹화하지 않는 카메라(--no-record, --camera 로 걸러진 것)만 여기서 확인한다.
//
// 프로브는 StreamHealthChecker 의 스레드 풀(동시 4개)에서 돌고, 결과 처리는 이 객체의 스레드(메인)에서 한다.
// registry 와 recorder 는 이 객체보다 오래 살아야 한다.
class StreamHealthMonitor : public QObject {
    Q_OBJECT

public:
    // recorder 는 nullptr 이어도 된다 (그러면 메인 스트림도 전부 여기서 확인한다).
    StreamHealthMonitor(DeviceRegistry* registry, RecordManager* recorder, QObject* parent = nullptr);
    ~StreamHealthMonitor();

    // true 를 돌려주는 스트림은 열어 보지 않는다. 라이브 세션이 이미 붙어 있어 상태를 직접 기록하는
    // 스트림(LiveSessionManager::ownsStream)을 또 열지 않기 위한 것이다.
    void setBusyCheck(std::function<bool(const QString& cameraId, bool subStream)> check) { m_busy = std::move(check); }

    // 모든 카메라를 한 번 확인하고 intervalSeconds 마다 반복한다.
    void start(int intervalSeconds = DEFAULT_INTERVAL_SECONDS);

    void checkCamera(const QString& id);
    void checkAll();

    static constexpr int DEFAULT_INTERVAL_SECONDS = 60;

private:
    void onStreamChecked(const QString& id, bool subStream, bool ok, const QString& error);
    // 다른 세션(녹화, 라이브)이 그 스트림에 붙어 있어 상태를 직접 기록하는지.
    bool ownedElsewhere(const QString& id, bool subStream) const;
    // 프로브를 시작할 때의 접속 정보. 결과가 왔을 때 그사이 카메라가 수정됐는지 가리는 데 쓴다.
    static QString signature(const QString& url, const QString& username, const QString& password);

    DeviceRegistry* m_registry;
    RecordManager* m_recorder;
    std::unique_ptr<StreamHealthChecker> m_checker;
    QTimer m_timer;
    std::function<bool(const QString&, bool)> m_busy;
    QHash<QString, QString> m_inFlight;   // "<id>/main|sub" → signature
};

#endif // STREAM_HEALTH_MONITOR_H
