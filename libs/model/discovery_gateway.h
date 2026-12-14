#ifndef DISCOVERY_GATEWAY_H
#define DISCOVERY_GATEWAY_H

#include <QHostAddress>
#include <QList>
#include <QObject>
#include <QString>
#include "onvif_types.h"

// mDNS 와 SSDP(UPnP) 장치 검색의 창구. ONVIF WS-Discovery 는 OnvifGateway::discover() 쪽이다.
//
//   RemoteDeviceDiscovery (engine_client)  엔진에 검색을 시키고 결과를 이벤트 채널로 받는다. VMS.exe 가 쓴다.
//   DeviceDiscovery (device)               이 프로세스가 직접 검색한다. 엔진과 device_manager.exe 가 쓴다.
class DiscoveryGateway : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    // 다음 startDiscovery 부터 쓸 프로토콜. 기본은 둘 다. 둘 다 끄고 시작하면 바로 discoveryFinished 가 난다.
    virtual void setProtocols(bool mdns, bool ssdp) = 0;
    // localAddresses 가 비어 있으면 모든 인터페이스를 쓴다 (RemoteDeviceDiscovery 에서는 엔진 PC 의 인터페이스).
    virtual void startDiscovery(int timeout = 5000,
                                const QList<QHostAddress>& localAddresses = QList<QHostAddress>()) = 0;
    virtual void stopDiscovery() = 0;
    virtual bool isDiscovering() const = 0;

    // 검색에 쓸 수 있는 인터페이스 목록을 달라고 한다. 답은 interfacesListed 로 온다(부르는 도중에 올 수도 있다).
    // RemoteDeviceDiscovery 에서는 엔진 PC 의 인터페이스이고, 엔진에 다시 붙을 때마다 새로 알려 준다.
    virtual void requestInterfaces() = 0;

signals:
    void interfacesListed(const QList<DiscoveryInterface>& interfaces);
    void deviceDiscovered(const DiscoveredDevice& device);
    void discoveryFinished();
    void info(const QString& message);
    void error(const QString& message);
};

#endif // DISCOVERY_GATEWAY_H
