#ifndef DISCOVERY_SERVICE_H
#define DISCOVERY_SERVICE_H

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>

class DeviceDiscovery;
class EventChannel;
class OnvifClient;

// 장치 검색 작업을 엔진에서 돌리고 결과를 이벤트 채널로 알린다 (POST/GET/DELETE /api/v1/discovery).
// 검색은 엔진 PC 의 네트워크 인터페이스에서 나간다. 클라이언트가 다른 PC 에 있어도 카메라 LAN 의 장치가 나온다.
//
// 작업 하나는 ONVIF WS-Discovery 와 mDNS/SSDP 가운데 고른 것을 함께 돌린다. 작업마다 OnvifClient 와
// DeviceDiscovery 를 따로 만들기 때문에 여러 클라이언트가 동시에 검색해도 서로 섞이지 않는다.
//
// 요청 본문 (모두 선택):
//   { "jobId": "...",                       클라이언트가 정해 보내면 그 값을 쓴다. 응답보다 이벤트가 먼저
//                                           도착해도 자기 작업을 알아볼 수 있게 하기 위함이다
//     "protocols": ["onvif","mdns","ssdp"],  없으면 시스템 설정(Network / ONVIF)을 따른다
//     "interfaces": ["192.168.0.10"],        없거나 비면 전부
//     "timeoutMs": 5000 }                    없으면 시스템 설정
//
// 이벤트 (관리자에게만):
//   discovery.device    { jobId, kind: "onvif", device: OnvifDevice }
//                       { jobId, kind: "other", device: DiscoveredDevice }   mDNS / SSDP
//   discovery.info      { jobId, message }
//   discovery.error     { jobId, message }
//   discovery.finished  { jobId }            고른 프로토콜이 모두 끝났을 때 한 번
//
// 찾은 장치를 합치거나 중복을 거르지 않고 그대로 전한다. 그 일은 지금 화면(DeviceManageWidget)이 한다.
class DiscoveryService : public QObject {
    Q_OBJECT

public:
    static constexpr int MAX_JOBS = 8;
    // 끝난 작업의 결과를 GET 으로 볼 수 있게 남겨 두는 시간.
    static constexpr int KEEP_FINISHED_MS = 60 * 1000;

    explicit DiscoveryService(EventChannel* events, QObject* parent = nullptr);
    ~DiscoveryService();

    // 시작하면 jobId 를 돌려준다. 못 하면 빈 문자열을 주고 errorCode / errorMessage 를 채운다.
    QString start(const QJsonObject& request, QString* errorCode, QString* errorMessage);
    // 진행 중이면 멈추고 discovery.finished 를 낸다. 모르는 jobId 면 false.
    bool stop(const QString& jobId);
    // { jobId, finished, devices: [ { kind, device } ] }. 모르는 jobId 면 빈 객체.
    QJsonObject status(const QString& jobId) const;

private:
    struct Job {
        OnvifClient* onvif = nullptr;        // 끝나면 nullptr
        DeviceDiscovery* other = nullptr;    // 끝나면 nullptr
        QJsonArray devices;
        bool finished = false;
    };

    void addDevice(const QString& jobId, const QString& kind, const QJsonObject& device);
    void partFinished(const QString& jobId, bool onvifPart);
    void finish(const QString& jobId);

    EventChannel* m_events;
    QHash<QString, Job> m_jobs;
};

#endif // DISCOVERY_SERVICE_H
