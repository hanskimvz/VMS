#include "remote_onvif_client.h"

#include <QJsonArray>
#include <QUuid>

#include "engine_client.h"
#include "onvif_json.h"

namespace {

// 엔진은 카메라의 응답을 20초까지 기다린다(OnvifService::TIMEOUT_MS). 그보다 조금 길게 기다려야
// "카메라가 응답하지 않음"이라는 엔진의 답을 받을 수 있다.
constexpr int kOnvifCallTimeoutMs = 25 * 1000;

} // namespace

RemoteOnvifClient::RemoteOnvifClient(EngineClient* client, QObject* parent)
    : OnvifGateway(parent)
    , m_client(client)
{
    connect(m_client, &EngineClient::eventReceived, this,
        [this](const QString& type, const QJsonObject& data, const QDateTime&) { onEvent(type, data); });
    // 엔진과 끊기면 검색이 끝났다는 알림을 받을 수 없다. 화면이 "검색 중"에 멈춰 있지 않게 여기서 끝낸다.
    connect(m_client, &EngineClient::connectionLost, this, [this](const QString&) {
        if (!m_discoveryJob.isEmpty()) {
            emit error("Lost the connection to the engine during discovery");
            endDiscovery();
        }
    });
}

void RemoteOnvifClient::setCredentials(const QString& username, const QString& password) {
    m_username = username;
    m_password = password;
    m_accountCameraId.clear();
}

void RemoteOnvifClient::useCameraAccount(const QString& cameraId) {
    m_accountCameraId = cameraId;
    m_username.clear();
    m_password.clear();
}

void RemoteOnvifClient::call(const QString& operation, const QString& url, const QJsonObject& params,
                             std::function<void(const QJsonObject&)> onResult) {
    QJsonObject request{
        {"operation", operation},
        {"url", url},
    };
    if (m_accountCameraId.isEmpty()) {
        request["username"] = m_username;
        request["password"] = m_password;
    } else {
        request["cameraId"] = m_accountCameraId;   // 계정을 보내지 않으면 엔진이 등록된 계정을 쓴다
    }
    if (!params.isEmpty()) {
        request["params"] = params;
    }
    m_client->post("/onvif/call", request, this, [this, onResult = std::move(onResult)](const ApiResult& result) {
        if (!result.ok) {
            // 화면 코드는 이 문장의 내용("Not Found", "503" 등)을 보고 다음 동작을 정한다.
            // 엔진은 OnvifClient 가 낸 문장을 그대로 실어 보낸다.
            emit error(result.errorMessage);
            return;
        }
        if (onResult) {
            onResult(result.body);
        }
    }, kOnvifCallTimeoutMs);
}

void RemoteOnvifClient::getCapabilities(const QString& deviceServiceUrl) {
    call("getCapabilities", deviceServiceUrl, QJsonObject(), [this](const QJsonObject& body) {
        emit capabilitiesReceived(OnvifJson::capabilitiesFromJson(body.value("capabilities").toObject()));
    });
}

void RemoteOnvifClient::getServices(const QString& deviceServiceUrl) {
    call("getServices", deviceServiceUrl, QJsonObject(), [this](const QJsonObject& body) {
        emit capabilitiesReceived(OnvifJson::capabilitiesFromJson(body.value("capabilities").toObject()));
    });
}

void RemoteOnvifClient::getDeviceInformation(const QString& deviceServiceUrl) {
    call("getDeviceInformation", deviceServiceUrl, QJsonObject(), [this](const QJsonObject& body) {
        emit deviceInformationReceived(OnvifJson::deviceInfoFromJson(body.value("deviceInfo").toObject()));
    });
}

void RemoteOnvifClient::getProfiles(const QString& mediaServiceUrl) {
    call("getProfiles", mediaServiceUrl, QJsonObject(), [this](const QJsonObject& body) {
        QList<OnvifProfile> profiles;
        const QJsonArray array = body.value("profiles").toArray();
        for (const QJsonValue& value : array) {
            profiles.append(OnvifJson::profileFromJson(value.toObject()));
        }
        emit profilesReceived(profiles);
    });
}

void RemoteOnvifClient::getStreamUri(const QString& mediaServiceUrl, const QString& profileToken) {
    call("getStreamUri", mediaServiceUrl, QJsonObject{{"profileToken", profileToken}}, [this](const QJsonObject& body) {
        emit streamUriReceived(body.value("profileToken").toString(), body.value("uri").toString());
    });
}

void RemoteOnvifClient::ptzMove(const QString& ptzServiceUrl, const QString& profileToken,
                                PtzAction action, float speed) {
    const QJsonObject params{
        {"profileToken", profileToken},
        {"action", OnvifJson::ptzActionName(action)},
        {"speed", static_cast<double>(speed)},
    };
    call("ptzMove", ptzServiceUrl, params, nullptr);
}

void RemoteOnvifClient::getNetworkInterfaces(const QString& deviceServiceUrl) {
    call("getNetworkInterfaces", deviceServiceUrl, QJsonObject(), [this](const QJsonObject& body) {
        QList<NetworkInterface> interfaces;
        const QJsonArray array = body.value("interfaces").toArray();
        for (const QJsonValue& value : array) {
            interfaces.append(OnvifJson::networkInterfaceFromJson(value.toObject()));
        }
        emit networkInterfacesReceived(interfaces);
    });
}

void RemoteOnvifClient::setNetworkInterfaces(const QString& deviceServiceUrl, const NetworkInterface& config) {
    const QJsonObject params{{"config", OnvifJson::networkInterface(config)}};
    call("setNetworkInterfaces", deviceServiceUrl, params, [this](const QJsonObject& body) {
        emit networkSettingsChanged(body.value("rebootNeeded").toBool());
    });
}

void RemoteOnvifClient::getNetworkDefaultGateway(const QString& deviceServiceUrl) {
    call("getNetworkDefaultGateway", deviceServiceUrl, QJsonObject(), [this](const QJsonObject& body) {
        emit networkGatewayReceived(body.value("gateway").toString());
    });
}

void RemoteOnvifClient::setNetworkDefaultGateway(const QString& deviceServiceUrl, const QString& gateway) {
    call("setNetworkDefaultGateway", deviceServiceUrl, QJsonObject{{"gateway", gateway}}, [this](const QJsonObject& body) {
        emit networkSettingsChanged(body.value("rebootNeeded").toBool());
    });
}

void RemoteOnvifClient::systemReboot(const QString& deviceServiceUrl) {
    call("systemReboot", deviceServiceUrl, QJsonObject(), [this](const QJsonObject&) {
        emit systemRebooting();
    });
}

// ---------------------------------------------------------------------------------------------
// 검색
// ---------------------------------------------------------------------------------------------

void RemoteOnvifClient::discover(int timeout, const QList<QHostAddress>& localAddresses) {
    stopDiscovery();

    // jobId 를 여기서 정해 보낸다. 엔진의 이벤트가 POST 의 응답보다 먼저 와도 내 작업인지 알 수 있다.
    const QString jobId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_discoveryJob = jobId;

    QJsonArray interfaces;
    for (const QHostAddress& address : localAddresses) {
        interfaces.append(address.toString());
    }
    const QJsonObject request{
        {"jobId", jobId},
        {"protocols", QJsonArray{"onvif"}},
        {"interfaces", interfaces},
        {"timeoutMs", timeout},
    };
    m_client->post("/discovery", request, this, [this, jobId](const ApiResult& result) {
        if (!result.ok && m_discoveryJob == jobId) {
            emit error(result.errorMessage);
            endDiscovery();
        }
    });
}

void RemoteOnvifClient::stopDiscovery() {
    if (m_discoveryJob.isEmpty()) {
        return;
    }
    // OnvifClient::stopDiscovery 와 같이 discoveryFinished 는 내지 않는다.
    m_client->del("/discovery/" + m_discoveryJob, this, [](const ApiResult&) {});
    m_discoveryJob.clear();
}

void RemoteOnvifClient::onEvent(const QString& type, const QJsonObject& data) {
    if (m_discoveryJob.isEmpty() || !type.startsWith("discovery.") || data.value("jobId").toString() != m_discoveryJob) {
        return;
    }
    if (type == "discovery.device") {
        if (data.value("kind").toString() == "onvif") {
            emit deviceDiscovered(OnvifJson::deviceFromJson(data.value("device").toObject()));
        }
    } else if (type == "discovery.info") {
        emit discoveryInfo(data.value("message").toString());
    } else if (type == "discovery.error") {
        emit error(data.value("message").toString());
    } else if (type == "discovery.finished") {
        endDiscovery();
    }
}

void RemoteOnvifClient::endDiscovery() {
    m_discoveryJob.clear();
    emit discoveryFinished();
}
