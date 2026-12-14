#ifndef ONVIF_CLIENT_H
#define ONVIF_CLIENT_H

#include <QObject>
#include "onvif_gateway.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QUdpSocket>
#include <QHostAddress>
#include <QList>
#include <QSet>
#include <QTimer>
#include <QMap>

// 카메라와 직접 ONVIF 로 통신하는 구현. 화면 코드는 이 클래스가 아니라 OnvifGateway 를 쓴다.
// 결과 시그널은 OnvifGateway 에 선언되어 있다.
class OnvifClient : public OnvifGateway {
    Q_OBJECT
    
public:
    explicit OnvifClient(QObject* parent = nullptr);
    ~OnvifClient();
    
    // WS-Discovery 프로브를 보낸다. localAddresses 가 비어 있으면 사용 가능한 모든 IPv4 인터페이스로 보낸다.
    void discover(int timeout = 3000, const QList<QHostAddress>& localAddresses = QList<QHostAddress>()) override;
    void stopDiscovery() override;
    
    void setCredentials(const QString& username, const QString& password) override;
    
    void getCapabilities(const QString& deviceServiceUrl) override;
    void getServices(const QString& deviceServiceUrl) override;
    void getDeviceInformation(const QString& deviceServiceUrl) override;
    void getProfiles(const QString& mediaServiceUrl) override;
    void getStreamUri(const QString& mediaServiceUrl, const QString& profileToken) override;
    void ptzMove(const QString& ptzServiceUrl, const QString& profileToken, 
                 PtzAction action, float speed = 0.5f) override;
    
    // Network management
    void getNetworkInterfaces(const QString& deviceServiceUrl) override;
    void setNetworkInterfaces(const QString& deviceServiceUrl, const NetworkInterface& config) override;
    void getNetworkDefaultGateway(const QString& deviceServiceUrl) override;
    void setNetworkDefaultGateway(const QString& deviceServiceUrl, const QString& gateway) override;
    void systemReboot(const QString& deviceServiceUrl) override;
    
    // 현재 연결 정보
    OnvifCapabilities currentCapabilities() const { return m_capabilities; }
    QList<OnvifProfile> currentProfiles() const { return m_profiles; }
    QString currentStreamUri() const { return m_currentStreamUri; }
    
private slots:
    void onDiscoveryReadyRead();
    void onDiscoveryTimeout();
    void onHttpFinished(QNetworkReply* reply);
    
private:
    QString createWsDiscoveryProbe() const;
    QString createGetCapabilitiesRequest() const;
    QString createGetServicesRequest() const;
    QString createGetDeviceInformationRequest() const;
    QString createGetProfilesRequest(bool media2) const;
    QString createGetStreamUriRequest(const QString& profileToken, bool media2) const;
    // Media(ver10) 와 Media2(ver20) 두 형식. 공개 함수는 ver10 으로 먼저 묻고, 카메라가 그것을 모르면(오류, 프로파일 0개)
    // 같은 주소에 ver20 으로 한 번 더 묻는다. 요청마다 새 객체를 쓰는 엔진(OnvifService)에서도 되도록 상태를 두지 않는다.
    // firstError: ver20 도 실패했을 때 내보낼 ver10 의 오류.
    void sendGetProfiles(const QString& mediaServiceUrl, bool media2, const QString& firstError = QString());
    void sendGetStreamUri(const QString& mediaServiceUrl, const QString& profileToken, bool media2,
                          const QString& firstError = QString());
    QString createPtzMoveRequest(const QString& profileToken, PtzAction action, float speed) const;
    QString createPtzStopRequest(const QString& profileToken) const;
    
    QString createSoapEnvelope(const QString& body) const;
    QString createSecurityHeader() const;
    
    void sendDiscoveryProbe();
    void parseDiscoveryResponse(const QByteArray& data, const QHostAddress& sender);
    void parseCapabilitiesResponse(const QByteArray& data);
    void parseServicesResponse(const QByteArray& data);
    void parseDeviceInformationResponse(const QByteArray& data);
    QList<OnvifProfile> parseProfilesResponse(const QByteArray& data) const;
    void parseStreamUriResponse(const QByteArray& data, const QString& profileToken);
    void parseNetworkInterfacesResponse(const QByteArray& data);
    void parseNetworkGatewayResponse(const QByteArray& data);
    void parseSetNetworkInterfacesResponse(const QByteArray& data);
    
    QString createGetNetworkInterfacesRequest() const;
    QString createSetNetworkInterfacesRequest(const NetworkInterface& config) const;
    QString createSetNetworkDefaultGatewayRequest(const QString& gateway) const;
    QString createSystemRebootRequest() const;
    
    void retryRequest(QNetworkReply* reply);
    
    QList<QUdpSocket*> m_discoverySockets;    // 인터페이스당 1개
    QSet<QString> m_discoveredAddresses;      // 이번 검색에서 이미 보고한 장치 IP
    QNetworkAccessManager* m_networkManager;
    QTimer* m_discoveryTimer;
    QTimer* m_retryTimer = nullptr;
    
    QString m_username;
    QString m_password;
    
    OnvifCapabilities m_capabilities;
    QList<OnvifProfile> m_profiles;
    QString m_currentStreamUri;
    QString m_currentMediaUrl;
    
    // Retry handling
    QMap<QString, int> m_retryCount;  // URL -> retry count
    static const int MAX_RETRIES = 3;
    static const int RETRY_DELAY_MS = 1000;
    
    static const QString WS_DISCOVERY_ADDRESS;
    static const int WS_DISCOVERY_PORT = 3702;
};

#endif // ONVIF_CLIENT_H
