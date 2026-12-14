#ifndef REMOTE_DEVICE_DISCOVERY_H
#define REMOTE_DEVICE_DISCOVERY_H

#include <QJsonObject>
#include "discovery_gateway.h"

class EngineClient;

// DiscoveryGateway 를 엔진 API 로 구현한 것: POST /discovery {protocols:["mdns","ssdp"]} 로 엔진에 검색을
// 시키고, 이벤트 채널의 discovery.* 를 같은 시그널로 돌려준다. 결과는 엔진 PC 의 네트워크에서 찾은 장치다.
// 인터페이스 목록도 엔진 PC 의 것이다 (GET /system/interfaces).
class RemoteDeviceDiscovery : public DiscoveryGateway {
    Q_OBJECT

public:
    explicit RemoteDeviceDiscovery(EngineClient* client, QObject* parent = nullptr);

    void setProtocols(bool mdns, bool ssdp) override { m_mdns = mdns; m_ssdp = ssdp; }
    void startDiscovery(int timeout = 5000,
                        const QList<QHostAddress>& localAddresses = QList<QHostAddress>()) override;
    void stopDiscovery() override;
    bool isDiscovering() const override { return !m_job.isEmpty(); }
    void requestInterfaces() override;

private:
    void onEvent(const QString& type, const QJsonObject& data);
    void end();

    EngineClient* m_client;
    bool m_mdns = true;
    bool m_ssdp = true;
    bool m_interfacesWanted = false;   // 한 번이라도 요청받았으면 재접속 때마다 다시 받아 알린다
    QString m_job;   // 진행 중인 검색의 jobId
};

#endif // REMOTE_DEVICE_DISCOVERY_H
