#include "onvif_service.h"

#include <QJsonArray>
#include <QTimer>
#include <memory>

#include "api_json.h"
#include "device_registry.h"
#include "onvif_client.h"
#include "onvif_json.h"

OnvifService::OnvifService(DeviceRegistry* registry, QObject* parent)
    : QObject(parent)
    , m_registry(registry)
{
}

void OnvifService::call(const QJsonObject& request, Reply reply) {
    const QString operation = request.value("operation").toString();
    const QString url = request.value("url").toString().trimmed();
    const QJsonObject params = request.value("params").toObject();

    if (operation.isEmpty() || url.isEmpty()) {
        reply(400, ApiJson::error("invalid_request", "operation and url are required"));
        return;
    }

    QString username = request.value("username").toString();
    QString password = request.value("password").toString();
    const QString cameraId = request.value("cameraId").toString();
    if (!cameraId.isEmpty()) {
        if (!m_registry->contains(cameraId)) {
            reply(404, ApiJson::error("camera_not_found", QString("Camera %1 does not exist").arg(cameraId)));
            return;
        }
        // 계정을 따로 주지 않았으면 등록된 계정을 쓴다.
        if (!request.contains("username")) {
            const CameraInfo info = m_registry->getCamera(cameraId);
            username = info.username;
            password = info.password;
        }
    }

    // 이 요청만을 위한 클라이언트. 결과가 나가면 지운다.
    auto* client = new OnvifClient(this);
    client->setCredentials(username, password);

    // 결과 시그널, 오류 시그널, 타임아웃 가운데 먼저 온 하나만 응답으로 나간다.
    auto done = std::make_shared<bool>(false);
    const auto finish = [done, client, reply](int status, const QJsonObject& body) {
        if (*done) {
            return;
        }
        *done = true;
        reply(status, body);
        client->deleteLater();
    };

    connect(client, &OnvifClient::error, client, [finish, operation](const QString& message) {
        if (operation == "getNetworkDefaultGateway") {
            // 이 요청을 구현하지 않은 카메라가 있다(시험 카메라 NS304HD/NS6104HD 는 400 "not implemented" 로 답한다).
            // 화면에서는 "게이트웨이를 알 수 없다"일 뿐이므로 오류로 올리지 않는다.
            finish(200, QJsonObject{{"gateway", QString()}, {"unavailable", message}});
            return;
        }
        finish(502, ApiJson::error("onvif_error", message));
    });
    QTimer::singleShot(TIMEOUT_MS, client, [finish]() {
        finish(504, ApiJson::error("camera_timeout", "The camera did not answer in time"));
    });

    if (operation == "getServices" || operation == "getCapabilities") {
        connect(client, &OnvifClient::capabilitiesReceived, client, [finish](const OnvifCapabilities& value) {
            finish(200, QJsonObject{{"capabilities", OnvifJson::capabilities(value)}});
        });
        if (operation == "getServices") {
            client->getServices(url);
        } else {
            client->getCapabilities(url);
        }
    } else if (operation == "getDeviceInformation") {
        connect(client, &OnvifClient::deviceInformationReceived, client, [finish](const OnvifDeviceInfo& value) {
            finish(200, QJsonObject{{"deviceInfo", OnvifJson::deviceInfo(value)}});
        });
        client->getDeviceInformation(url);
    } else if (operation == "getProfiles") {
        connect(client, &OnvifClient::profilesReceived, client, [finish](const QList<OnvifProfile>& profiles) {
            QJsonArray array;
            for (const OnvifProfile& profile : profiles) {
                array.append(OnvifJson::profile(profile));
            }
            finish(200, QJsonObject{{"profiles", array}});
        });
        client->getProfiles(url);
    } else if (operation == "getStreamUri") {
        connect(client, &OnvifClient::streamUriReceived, client, [finish](const QString& token, const QString& uri) {
            finish(200, QJsonObject{{"profileToken", token}, {"uri", uri}});
        });
        client->getStreamUri(url, params.value("profileToken").toString());
    } else if (operation == "ptzMove") {
        PtzAction action = PtzAction::Stop;
        if (!OnvifJson::ptzActionFromName(params.value("action").toString(), &action)) {
            finish(400, ApiJson::error("invalid_request", "params.action is not a PTZ action"));
            return;
        }
        client->ptzMove(url, params.value("profileToken").toString(), action,
                        static_cast<float>(params.value("speed").toDouble(0.5)));
        // PTZ 는 누르는 동안 연달아 온다. 카메라의 응답을 기다리지 않고 바로 답한다.
        // 요청이 실제로 나갈 시간은 주어야 하므로 클라이언트는 잠시 뒤에 지운다.
        *done = true;
        reply(200, QJsonObject());
        QTimer::singleShot(10 * 1000, client, &QObject::deleteLater);
    } else if (operation == "getNetworkInterfaces") {
        connect(client, &OnvifClient::networkInterfacesReceived, client, [finish](const QList<NetworkInterface>& list) {
            QJsonArray array;
            for (const NetworkInterface& item : list) {
                array.append(OnvifJson::networkInterface(item));
            }
            finish(200, QJsonObject{{"interfaces", array}});
        });
        client->getNetworkInterfaces(url);
    } else if (operation == "setNetworkInterfaces" || operation == "setNetworkDefaultGateway") {
        connect(client, &OnvifClient::networkSettingsChanged, client, [finish](bool rebootNeeded) {
            finish(200, QJsonObject{{"rebootNeeded", rebootNeeded}});
        });
        if (operation == "setNetworkInterfaces") {
            client->setNetworkInterfaces(url, OnvifJson::networkInterfaceFromJson(params.value("config").toObject()));
        } else {
            client->setNetworkDefaultGateway(url, params.value("gateway").toString());
        }
    } else if (operation == "getNetworkDefaultGateway") {
        connect(client, &OnvifClient::networkGatewayReceived, client, [finish](const QString& gateway) {
            finish(200, QJsonObject{{"gateway", gateway}});
        });
        client->getNetworkDefaultGateway(url);
    } else if (operation == "systemReboot") {
        connect(client, &OnvifClient::systemRebooting, client, [finish]() {
            finish(200, QJsonObject());
        });
        client->systemReboot(url);
    } else {
        finish(400, ApiJson::error("invalid_request", QString("Unknown operation: %1").arg(operation)));
    }
}
