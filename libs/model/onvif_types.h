#ifndef ONVIF_TYPES_H
#define ONVIF_TYPES_H

#include <QString>
#include <QStringList>

// ONVIF 와 장치 검색이 주고받는 값 타입. 엔진(실제 통신)과 클라이언트(화면)가 함께 쓴다.
// JSON 형식은 onvif_json.h.

struct OnvifDevice {
    QString address;
    QString name;
    QString manufacturer;
    QString model;
    QString xaddr;
    QString serviceUrl;
    QString serialNumber;
    QString firmwareVersion;
};

struct OnvifCapabilities {
    QString mediaServiceUrl;
    QString ptzServiceUrl;
    QString imagingServiceUrl;
    QString eventsServiceUrl;
    QString deviceServiceUrl;
};

struct OnvifDeviceInfo {
    QString manufacturer;
    QString model;
    QString firmwareVersion;
    QString serialNumber;
    QString hardwareId;
};

struct OnvifProfile {
    QString token;
    QString name;
    int width = 0;
    int height = 0;
    int fps = 0;
    QString encoding;
    QString streamUri;
    bool hasPtz = false;     // 프로파일에 PTZ 설정이 붙어 있다 (이 프로파일의 토큰으로 PTZ 를 움직일 수 있다)
};

enum class PtzAction {
    Stop,
    Up,
    Down,
    Left,
    Right,
    UpLeft,
    UpRight,
    DownLeft,
    DownRight,
    ZoomIn,
    ZoomOut
};

struct NetworkInterface {
    QString token;           // Interface token (e.g., "eth0")
    QString name;            // Friendly name
    QString macAddress;
    bool enabled = true;
    
    // IPv4 settings
    bool dhcpEnabled = false;
    QString ipAddress;
    int prefixLength = 24;   // Subnet mask as prefix (24 = 255.255.255.0)
    QString gateway;
    
    // DNS
    QStringList dnsServers;
    
    // For response
    bool rebootNeeded = false;
};

// mDNS / SSDP 로 찾은 장치 하나 (ONVIF WS-Discovery 로 찾은 것은 OnvifDevice).
struct DiscoveredDevice {
    QString ip;
    QString name;
    QString model;
    QString manufacturer;
    QString serviceUrl;
    QString discoveryType;  // "mDNS", "UPnP"
    int port = 0;
};

// 장치 검색 프로브를 내보낼 수 있는 네트워크 인터페이스 하나 (검색을 실제로 하는 PC 의 것).
struct DiscoveryInterface {
    QString address;   // IPv4 주소. startDiscovery / discover 의 localAddresses 로 넘긴다
    QString label;     // "192.168.1.3 (Ethernet)"
};

#endif // ONVIF_TYPES_H
