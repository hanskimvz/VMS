#include "onvif_json.h"

#include <QJsonArray>

namespace OnvifJson {

QJsonObject device(const OnvifDevice& value) {
    return QJsonObject{
        {"address", value.address},
        {"name", value.name},
        {"manufacturer", value.manufacturer},
        {"model", value.model},
        {"xaddr", value.xaddr},
        {"serviceUrl", value.serviceUrl},
        {"serialNumber", value.serialNumber},
        {"firmwareVersion", value.firmwareVersion},
    };
}

OnvifDevice deviceFromJson(const QJsonObject& json) {
    OnvifDevice value;
    value.address = json.value("address").toString();
    value.name = json.value("name").toString();
    value.manufacturer = json.value("manufacturer").toString();
    value.model = json.value("model").toString();
    value.xaddr = json.value("xaddr").toString();
    value.serviceUrl = json.value("serviceUrl").toString();
    value.serialNumber = json.value("serialNumber").toString();
    value.firmwareVersion = json.value("firmwareVersion").toString();
    return value;
}

QJsonObject capabilities(const OnvifCapabilities& value) {
    return QJsonObject{
        {"mediaServiceUrl", value.mediaServiceUrl},
        {"ptzServiceUrl", value.ptzServiceUrl},
        {"imagingServiceUrl", value.imagingServiceUrl},
        {"eventsServiceUrl", value.eventsServiceUrl},
        {"deviceServiceUrl", value.deviceServiceUrl},
    };
}

OnvifCapabilities capabilitiesFromJson(const QJsonObject& json) {
    OnvifCapabilities value;
    value.mediaServiceUrl = json.value("mediaServiceUrl").toString();
    value.ptzServiceUrl = json.value("ptzServiceUrl").toString();
    value.imagingServiceUrl = json.value("imagingServiceUrl").toString();
    value.eventsServiceUrl = json.value("eventsServiceUrl").toString();
    value.deviceServiceUrl = json.value("deviceServiceUrl").toString();
    return value;
}

QJsonObject deviceInfo(const OnvifDeviceInfo& value) {
    return QJsonObject{
        {"manufacturer", value.manufacturer},
        {"model", value.model},
        {"firmwareVersion", value.firmwareVersion},
        {"serialNumber", value.serialNumber},
        {"hardwareId", value.hardwareId},
    };
}

OnvifDeviceInfo deviceInfoFromJson(const QJsonObject& json) {
    OnvifDeviceInfo value;
    value.manufacturer = json.value("manufacturer").toString();
    value.model = json.value("model").toString();
    value.firmwareVersion = json.value("firmwareVersion").toString();
    value.serialNumber = json.value("serialNumber").toString();
    value.hardwareId = json.value("hardwareId").toString();
    return value;
}

QJsonObject profile(const OnvifProfile& value) {
    return QJsonObject{
        {"token", value.token},
        {"name", value.name},
        {"width", value.width},
        {"height", value.height},
        {"fps", value.fps},
        {"encoding", value.encoding},
        {"streamUri", value.streamUri},
        {"hasPtz", value.hasPtz},
    };
}

OnvifProfile profileFromJson(const QJsonObject& json) {
    OnvifProfile value;
    value.token = json.value("token").toString();
    value.name = json.value("name").toString();
    value.width = json.value("width").toInt();
    value.height = json.value("height").toInt();
    value.fps = json.value("fps").toInt();
    value.encoding = json.value("encoding").toString();
    value.streamUri = json.value("streamUri").toString();
    value.hasPtz = json.value("hasPtz").toBool();
    return value;
}

QJsonObject networkInterface(const NetworkInterface& value) {
    return QJsonObject{
        {"token", value.token},
        {"name", value.name},
        {"macAddress", value.macAddress},
        {"enabled", value.enabled},
        {"dhcpEnabled", value.dhcpEnabled},
        {"ipAddress", value.ipAddress},
        {"prefixLength", value.prefixLength},
        {"gateway", value.gateway},
        {"dnsServers", QJsonArray::fromStringList(value.dnsServers)},
        {"rebootNeeded", value.rebootNeeded},
    };
}

NetworkInterface networkInterfaceFromJson(const QJsonObject& json) {
    NetworkInterface value;
    value.token = json.value("token").toString();
    value.name = json.value("name").toString();
    value.macAddress = json.value("macAddress").toString();
    value.enabled = json.value("enabled").toBool(true);
    value.dhcpEnabled = json.value("dhcpEnabled").toBool();
    value.ipAddress = json.value("ipAddress").toString();
    value.prefixLength = json.value("prefixLength").toInt(24);
    value.gateway = json.value("gateway").toString();
    const QJsonArray dns = json.value("dnsServers").toArray();
    for (const QJsonValue& server : dns) {
        value.dnsServers.append(server.toString());
    }
    value.rebootNeeded = json.value("rebootNeeded").toBool();
    return value;
}

QJsonObject discoveredDevice(const DiscoveredDevice& value) {
    return QJsonObject{
        {"ip", value.ip},
        {"name", value.name},
        {"model", value.model},
        {"manufacturer", value.manufacturer},
        {"serviceUrl", value.serviceUrl},
        {"discoveryType", value.discoveryType},
        {"port", value.port},
    };
}

DiscoveredDevice discoveredDeviceFromJson(const QJsonObject& json) {
    DiscoveredDevice value;
    value.ip = json.value("ip").toString();
    value.name = json.value("name").toString();
    value.model = json.value("model").toString();
    value.manufacturer = json.value("manufacturer").toString();
    value.serviceUrl = json.value("serviceUrl").toString();
    value.discoveryType = json.value("discoveryType").toString();
    value.port = json.value("port").toInt();
    return value;
}

namespace {

struct ActionName {
    PtzAction action;
    const char* name;
};

const ActionName kActionNames[] = {
    {PtzAction::Stop, "stop"},
    {PtzAction::Up, "up"},
    {PtzAction::Down, "down"},
    {PtzAction::Left, "left"},
    {PtzAction::Right, "right"},
    {PtzAction::UpLeft, "upLeft"},
    {PtzAction::UpRight, "upRight"},
    {PtzAction::DownLeft, "downLeft"},
    {PtzAction::DownRight, "downRight"},
    {PtzAction::ZoomIn, "zoomIn"},
    {PtzAction::ZoomOut, "zoomOut"},
};

} // namespace

const char* ptzActionName(PtzAction action) {
    for (const ActionName& entry : kActionNames) {
        if (entry.action == action) {
            return entry.name;
        }
    }
    return "stop";
}

bool ptzActionFromName(const QString& name, PtzAction* action) {
    for (const ActionName& entry : kActionNames) {
        if (name == QLatin1String(entry.name)) {
            *action = entry.action;
            return true;
        }
    }
    return false;
}

} // namespace OnvifJson
