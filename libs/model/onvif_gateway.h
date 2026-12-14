#ifndef ONVIF_GATEWAY_H
#define ONVIF_GATEWAY_H

#include <QHostAddress>
#include <QList>
#include <QObject>
#include <QString>
#include "onvif_types.h"

// 화면 코드가 ONVIF 기능(장치 검색, 정보·프로파일·스트림 주소 조회, PTZ, 네트워크 설정)을 쓰는 창구.
// "누가 실제로 카메라와 통신하는가"를 화면에서 떼어 낸 것이다.
//
//   RemoteOnvifClient (engine_client)  엔진 API 로 요청을 보내고, 엔진이 카메라와 통신한다. VMS.exe 가 쓴다.
//   OnvifClient (device)               이 프로세스가 카메라와 직접 통신한다. 엔진, 그리고 엔진 없이 쓰는
//                                      device_manager.exe 가 쓴다.
//
// 요청 함수는 바로 돌아오고 결과는 아래 시그널로 온다. 실패는 종류와 상관없이 error() 다.
// 한 객체로 여러 요청을 겹쳐 보내도 되는지는 구현에 달렸다: RemoteOnvifClient 는 요청마다 독립이고,
// OnvifClient 는 상태를 공유하므로 겹치면 섞인다.
class OnvifGateway : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    // WS-Discovery. localAddresses 는 검색을 내보낼 인터페이스 주소이고, 비어 있으면 전부다.
    // RemoteOnvifClient 에서는 엔진 PC 의 인터페이스를 뜻한다.
    virtual void discover(int timeout = 3000, const QList<QHostAddress>& localAddresses = QList<QHostAddress>()) = 0;
    virtual void stopDiscovery() = 0;

    // 이후의 요청에 쓸 카메라 계정. 요청하기 전에 불러야 한다.
    virtual void setCredentials(const QString& username, const QString& password) = 0;
    // 이후의 요청에 등록된 카메라의 저장된 계정을 쓴다 (화면은 저장된 비밀번호를 알지 못한다).
    // 엔진을 거치는 구현(RemoteOnvifClient)만 뜻이 있다. setCredentials 를 부르면 다시 그 계정으로 돌아간다.
    virtual void useCameraAccount(const QString& cameraId) { Q_UNUSED(cameraId); }

    virtual void getCapabilities(const QString& deviceServiceUrl) = 0;
    virtual void getServices(const QString& deviceServiceUrl) = 0;
    virtual void getDeviceInformation(const QString& deviceServiceUrl) = 0;
    virtual void getProfiles(const QString& mediaServiceUrl) = 0;
    virtual void getStreamUri(const QString& mediaServiceUrl, const QString& profileToken) = 0;
    virtual void ptzMove(const QString& ptzServiceUrl, const QString& profileToken,
                         PtzAction action, float speed = 0.5f) = 0;

    virtual void getNetworkInterfaces(const QString& deviceServiceUrl) = 0;
    virtual void setNetworkInterfaces(const QString& deviceServiceUrl, const NetworkInterface& config) = 0;
    virtual void getNetworkDefaultGateway(const QString& deviceServiceUrl) = 0;
    virtual void setNetworkDefaultGateway(const QString& deviceServiceUrl, const QString& gateway) = 0;
    virtual void systemReboot(const QString& deviceServiceUrl) = 0;

signals:
    void deviceDiscovered(const OnvifDevice& device);
    void discoveryFinished();
    void discoveryInfo(const QString& message);   // 어느 인터페이스로 보냈는지 등 진행 정보
    void capabilitiesReceived(const OnvifCapabilities& capabilities);
    void deviceInformationReceived(const OnvifDeviceInfo& info);
    void profilesReceived(const QList<OnvifProfile>& profiles);
    void streamUriReceived(const QString& profileToken, const QString& uri);
    void networkInterfacesReceived(const QList<NetworkInterface>& interfaces);
    // getNetworkDefaultGateway 의 답: 첫 IPv4 게이트웨이. 없거나 카메라가 답하지 못하면 빈 글자 (오류로 알리지 않는다).
    void networkGatewayReceived(const QString& gateway);
    void networkSettingsChanged(bool rebootNeeded);
    void systemRebooting();
    void error(const QString& message);
};

#endif // ONVIF_GATEWAY_H
