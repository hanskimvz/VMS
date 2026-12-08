#ifndef STREAM_MANAGER_H
#define STREAM_MANAGER_H

#include <QObject>
#include <QHash>
#include <QTimer>
#include <memory>
#include "camera.h"

class DeviceRegistry;
class StreamReceiver;
class StreamHealthChecker;

// 카메라별 라이브 세션(StreamReceiver)과 스트림 헬스 체크를 맡는다.
// 카메라 목록은 DeviceRegistry 에서 읽고, 확인한 스트림 상태는 DeviceRegistry::setStreamState 로 써 넣는다.
// registry 는 이 객체보다 오래 살아야 한다.
class StreamManager : public QObject {
    Q_OBJECT

public:
    explicit StreamManager(DeviceRegistry* registry, QObject* parent = nullptr);
    ~StreamManager();

    bool startStream(const QString& id, bool useSubStream = false);
    bool stopStream(const QString& id);
    bool restartStream(const QString& id, bool useSubStream);

    StreamReceiver* getStreamReceiver(const QString& id) const;
    bool isUsingSubStream(const QString& id) const;

    // 모든 카메라를 한 번 확인하고 HEALTH_CHECK_INTERVAL_MS 마다 반복한다.
    void startHealthMonitoring();

    // 메인/서브 스트림을 백그라운드에서 열어 보고 DeviceRegistry 의 스트림 상태를 갱신한다.
    // 이미 라이브로 열려 있는 스트림은 다시 열지 않는다.
    void checkCameraHealth(const QString& id);
    void checkAllCamerasHealth();

    static constexpr int HEALTH_CHECK_INTERVAL_MS = 60000;

signals:
    void streamStarted(const QString& id);
    void streamStopped(const QString& id);
    void streamError(const QString& id, const QString& message);

private:
    void onReceiverDisconnected(const QString& id, StreamReceiver* receiver);
    void onStreamChecked(const QString& id, bool subStream, bool ok, const QString& error);

    DeviceRegistry* m_registry;
    QHash<QString, StreamReceiver*> m_streamReceivers;
    QHash<QString, bool> m_useSubStream;
    std::unique_ptr<StreamHealthChecker> m_healthChecker;
    QTimer m_healthTimer;
};

#endif // STREAM_MANAGER_H
