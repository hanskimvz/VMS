#ifndef PTZ_SERVICE_H
#define PTZ_SERVICE_H

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <functional>

#include "onvif_types.h"

class DeviceRegistry;
class OnvifClient;
class QTimer;

// 등록된 카메라의 PTZ 를 카메라 id 만으로 움직인다.
//
//   GET  /api/v1/cameras/{id}/ptz                      → { supported, reason }
//   POST /api/v1/cameras/{id}/ptz { action, speed }    → { }
//
// POST /onvif/call 의 ptzMove 는 PTZ 서비스 주소와 프로파일 토큰을 부르는 쪽이 알아야 하고 관리자만 쓸 수 있다.
// 여기서는 엔진이 그 둘을 카메라에 물어(GetCapabilities → GetProfiles) 카메라별로 기억해 두고, 저장된 계정으로 보낸다.
// 카메라가 수정·삭제되면 기억을 버린다.
//
// supported 가 false 일 때의 reason: "not_onvif"(ONVIF 로 등록하지 않은 카메라), "no_ptz_service"(카메라가 PTZ
// 서비스를 알리지 않는다), "no_ptz_profile"(PTZ 설정이 붙은 프로파일이 없다: 고정 카메라가 PTZ 서비스만 알리는 경우).
// 카메라가 답하지 않으면 502 onvif_error / 504 camera_timeout 이고 그 결과는 기억하지 않는다(다음 요청에서 다시 묻는다).
//
// 움직임은 ContinuousMove 라서 Stop 을 보낼 때까지 계속된다. 버튼을 누른 채 클라이언트가 죽거나 연결이 끊기면
// 카메라가 끝까지 돌아가므로, 움직이라는 명령 뒤 AUTO_STOP_MS 동안 다음 명령이 없으면 엔진이 Stop 을 보낸다.
// 누르고 있는 동안에는 클라이언트가 같은 명령을 이보다 짧은 간격으로 다시 보내야 한다.
class PtzService : public QObject {
    Q_OBJECT

public:
    // 정확히 한 번 불린다. httpStatus 가 200 이면 body 가 응답 본문, 아니면 오류 본문이다.
    using Reply = std::function<void(int httpStatus, const QJsonObject& body)>;

    static constexpr int TIMEOUT_MS = 20 * 1000;     // 카메라에 PTZ 정보를 묻는 시간의 한도
    static constexpr int AUTO_STOP_MS = 8 * 1000;

    explicit PtzService(DeviceRegistry* registry, QObject* parent = nullptr);

    void status(const QString& cameraId, Reply reply);
    void move(const QString& cameraId, PtzAction action, float speed, Reply reply);

private:
    enum class State { Resolving, Ready, Unsupported };

    struct Entry {
        State state = State::Resolving;
        QString ptzUrl;
        QString profileToken;
        QString reason;                 // Unsupported 일 때
        OnvifClient* client = nullptr;  // 이 카메라 전용 (요청이 다른 카메라와 섞이지 않게)
        QTimer* stopTimer = nullptr;
        bool moving = false;
        // 정보를 묻는 동안 온 요청. 움직임은 마지막 것 하나만 남긴다(그사이 버튼을 뗐으면 움직이지 않는다).
        QList<Reply> statusWaiters;
        QList<Reply> moveWaiters;
        bool hasPending = false;
        PtzAction pendingAction = PtzAction::Stop;
        float pendingSpeed = 0.5f;
    };

    Entry* entryFor(const QString& cameraId, int* errorStatus, QJsonObject* errorBody);
    void resolve(const QString& cameraId);
    void resolved(const QString& cameraId, State state, const QString& reason);
    void resolveFailed(const QString& cameraId, int httpStatus, const QJsonObject& body);
    void send(const QString& cameraId, Entry* entry, PtzAction action, float speed);
    void forget(const QString& cameraId);
    static QJsonObject statusBody(const Entry& entry);

    DeviceRegistry* m_registry;
    QHash<QString, Entry*> m_entries;
};

#endif // PTZ_SERVICE_H
