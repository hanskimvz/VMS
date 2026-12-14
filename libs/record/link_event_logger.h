#ifndef LINK_EVENT_LOGGER_H
#define LINK_EVENT_LOGGER_H

#include <QHash>
#include <QObject>
#include <QString>
#include "camera_event.h"

class DeviceRegistry;

// 카메라의 메인 스트림이 끊기거나 다시 붙은 것을 camera_events 에 남긴다 (엔진에서 돈다).
//   끊김:      topic "sys:Camera/Disconnected", data = 사유
//   다시 붙음: topic "sys:Camera/Connected",    data = "Reconnected after N s"
//
// 상태는 등록부(DeviceRegistry)에서 본다. 메인 스트림의 상태는 녹화 세션(RecordManager), 보기 전용 세션
// (LiveSessionManager), 주기 검사(StreamHealthMonitor) 가운데 그 카메라를 맡은 쪽이 써 넣으므로, 녹화하지 않는
// 카메라도 여기서는 똑같이 잡힌다 (주기 검사는 기본 60초마다이므로 그만큼 늦게).
//
// 바뀔 때만 남긴다:
//   - 마지막으로 "알려진" 상태(붙음 / 끊김)와 다를 때만. Unknown(카메라를 수정하면 잠깐 이 값이 된다)은 건너뛴다.
//   - 엔진을 켠 뒤 처음 알게 된 상태가 "붙음"이면 남기지 않고, "끊김"이면 한 번 남긴다.
// 서브 스트림은 남기지 않는다 (필요할 때만 여는 것이라 끊김의 뜻이 다르다).
class LinkEventLogger : public QObject {
    Q_OBJECT

public:
    explicit LinkEventLogger(DeviceRegistry* registry, QObject* parent = nullptr);

    quint64 storedCount() const { return m_stored; }

signals:
    // 저장한 뒤의 값 (id 포함). 엔진이 event.camera 로 클라이언트에 알린다.
    void cameraEventStored(const CameraEvent& event);

private:
    void onStatusChanged(const QString& cameraId);

    struct Known {
        bool connected = false;
        qint64 sinceMs = 0;   // 끊긴 때 (UTC ms)
    };

    DeviceRegistry* m_registry;
    QHash<QString, Known> m_known;
    quint64 m_stored = 0;
};

#endif // LINK_EVENT_LOGGER_H
