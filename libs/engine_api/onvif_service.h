#ifndef ONVIF_SERVICE_H
#define ONVIF_SERVICE_H

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <functional>

class DeviceRegistry;

// 클라이언트를 대신해 카메라에 ONVIF 요청 하나를 보내고 결과를 돌려준다 (POST /api/v1/onvif/call).
//
// 요청마다 OnvifClient 를 새로 만든다. OnvifClient 는 자격 증명과 마지막 응답을 멤버에 들고 있어서
// 한 인스턴스에 요청을 겹치면 섞이는데, 여러 클라이언트가 동시에 붙는 엔진에서는 그것이 바로 문제가 된다.
//
// 요청 본문:
//   { "operation": "getProfiles",          아래 표의 이름
//     "url": "http://192.168.0.64/onvif/device_service",   그 요청을 받을 ONVIF 서비스 주소
//     "username": "...", "password": "...",  카메라 계정. 등록된 카메라면 대신 "cameraId" 를 줄 수 있고,
//     "cameraId": "...",                     그러면 엔진이 저장된 계정을 쓴다(비밀번호가 클라이언트를 거치지 않는다)
//     "params": { ... } }
//
//   operation                 params                          응답 본문
//   getServices               -                               { capabilities }
//   getCapabilities           -                               { capabilities }
//   getDeviceInformation      -                               { deviceInfo }
//   getProfiles               -                               { profiles: [...] }
//   getStreamUri              profileToken                    { profileToken, uri }
//   ptzMove                   profileToken, action, speed     { }   (보내기만 하고 결과를 기다리지 않는다)
//   getNetworkInterfaces      -                               { interfaces: [...] }
//   setNetworkInterfaces      config                          { rebootNeeded }
//   getNetworkDefaultGateway  -                               { }   (보내기만 한다. OnvifClient 가 응답을 해석하지 않는다)
//   setNetworkDefaultGateway  gateway                         { rebootNeeded }
//   systemReboot              -                               { }
//
// 실패: 400 invalid_request, 404 camera_not_found, 502 onvif_error(카메라가 거절했거나 닿지 않음. message 는
// OnvifClient 가 낸 문장 그대로다), 504 camera_timeout(TIMEOUT_MS 안에 결과가 없음).
class OnvifService : public QObject {
    Q_OBJECT

public:
    // 결과는 정확히 한 번 불린다. httpStatus 가 200 이면 body 가 응답 본문, 아니면 오류 본문이다.
    using Reply = std::function<void(int httpStatus, const QJsonObject& body)>;

    static constexpr int TIMEOUT_MS = 20 * 1000;

    explicit OnvifService(DeviceRegistry* registry, QObject* parent = nullptr);

    void call(const QJsonObject& request, Reply reply);

private:
    DeviceRegistry* m_registry;
};

#endif // ONVIF_SERVICE_H
