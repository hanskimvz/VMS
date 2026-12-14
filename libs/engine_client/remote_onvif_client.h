#ifndef REMOTE_ONVIF_CLIENT_H
#define REMOTE_ONVIF_CLIENT_H

#include <QJsonObject>
#include <functional>
#include "onvif_gateway.h"

class EngineClient;

// OnvifGateway 를 엔진 API 로 구현한 것. 카메라와 통신하는 것은 엔진이고, 이 클래스는 요청을 전하고
// 결과를 같은 시그널로 돌려준다. 그래서 화면 코드는 OnvifClient 를 쓰던 때와 똑같이 동작한다.
//
//   조회·설정·PTZ   POST /onvif/call  (요청마다 엔진이 독립된 ONVIF 클라이언트를 만든다)
//   검색            POST /discovery {protocols:["onvif"]} + 이벤트 채널의 discovery.*
//
// 검색 결과는 엔진 PC 의 네트워크에서 찾은 장치다.
class RemoteOnvifClient : public OnvifGateway {
    Q_OBJECT

public:
    explicit RemoteOnvifClient(EngineClient* client, QObject* parent = nullptr);

    void discover(int timeout = 3000, const QList<QHostAddress>& localAddresses = QList<QHostAddress>()) override;
    void stopDiscovery() override;

    void setCredentials(const QString& username, const QString& password) override;
    void useCameraAccount(const QString& cameraId) override;

    void getCapabilities(const QString& deviceServiceUrl) override;
    void getServices(const QString& deviceServiceUrl) override;
    void getDeviceInformation(const QString& deviceServiceUrl) override;
    void getProfiles(const QString& mediaServiceUrl) override;
    void getStreamUri(const QString& mediaServiceUrl, const QString& profileToken) override;
    void ptzMove(const QString& ptzServiceUrl, const QString& profileToken,
                 PtzAction action, float speed = 0.5f) override;

    void getNetworkInterfaces(const QString& deviceServiceUrl) override;
    void setNetworkInterfaces(const QString& deviceServiceUrl, const NetworkInterface& config) override;
    void getNetworkDefaultGateway(const QString& deviceServiceUrl) override;
    void setNetworkDefaultGateway(const QString& deviceServiceUrl, const QString& gateway) override;
    void systemReboot(const QString& deviceServiceUrl) override;

private:
    // 엔진에 ONVIF 요청 하나를 보낸다. 성공하면 onResult 에 응답 본문을 주고, 실패하면 error() 를 낸다.
    void call(const QString& operation, const QString& url, const QJsonObject& params,
              std::function<void(const QJsonObject&)> onResult);
    void onEvent(const QString& type, const QJsonObject& data);
    void endDiscovery();

    EngineClient* m_client;
    QString m_username;
    QString m_password;
    QString m_accountCameraId;   // 비어 있지 않으면 계정 대신 이 카메라의 등록된 계정을 쓰라고 엔진에 요청한다
    QString m_discoveryJob;   // 진행 중인 검색의 jobId. 없으면 빈 문자열
};

#endif // REMOTE_ONVIF_CLIENT_H
