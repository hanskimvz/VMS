#ifndef ONVIF_JSON_H
#define ONVIF_JSON_H

#include <QJsonObject>
#include <QString>
#include "onvif_types.h"

// ONVIF·장치 검색 타입의 JSON 형식. 엔진 API 의 /onvif/call, /discovery 와 discovery.* 이벤트가 쓴다.
// 엔진과 클라이언트가 같은 함수로 쓰고 읽으므로 형식을 바꿀 때는 여기만 고치면 된다.
namespace OnvifJson {

QJsonObject device(const OnvifDevice& value);
OnvifDevice deviceFromJson(const QJsonObject& json);

QJsonObject capabilities(const OnvifCapabilities& value);
OnvifCapabilities capabilitiesFromJson(const QJsonObject& json);

QJsonObject deviceInfo(const OnvifDeviceInfo& value);
OnvifDeviceInfo deviceInfoFromJson(const QJsonObject& json);

QJsonObject profile(const OnvifProfile& value);
OnvifProfile profileFromJson(const QJsonObject& json);

QJsonObject networkInterface(const NetworkInterface& value);
NetworkInterface networkInterfaceFromJson(const QJsonObject& json);

QJsonObject discoveredDevice(const DiscoveredDevice& value);
DiscoveredDevice discoveredDeviceFromJson(const QJsonObject& json);

// "stop", "up", "downLeft", "zoomIn" ...
const char* ptzActionName(PtzAction action);
// 모르는 이름이면 false.
bool ptzActionFromName(const QString& name, PtzAction* action);

} // namespace OnvifJson

#endif // ONVIF_JSON_H
