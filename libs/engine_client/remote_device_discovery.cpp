#include "remote_device_discovery.h"

#include <QJsonArray>
#include <QUrlQuery>
#include <QUuid>

#include "engine_client.h"
#include "onvif_json.h"

RemoteDeviceDiscovery::RemoteDeviceDiscovery(EngineClient* client, QObject* parent)
    : DiscoveryGateway(parent)
    , m_client(client)
{
    connect(m_client, &EngineClient::eventReceived, this,
        [this](const QString& type, const QJsonObject& data, const QDateTime&) { onEvent(type, data); });
    connect(m_client, &EngineClient::connected, this, [this]() {
        if (m_interfacesWanted) {
            requestInterfaces();
        }
    });
    connect(m_client, &EngineClient::connectionLost, this, [this](const QString&) {
        if (!m_job.isEmpty()) {
            emit error("Lost the connection to the engine during discovery");
            end();
        }
    });
}

void RemoteDeviceDiscovery::requestInterfaces() {
    m_interfacesWanted = true;
    if (!m_client->isConnected()) {
        return;   // 붙으면 생성자에서 건 연결이 다시 부른다.
    }
    m_client->get("/system/interfaces", QUrlQuery(), this, [this](const ApiResult& result) {
        if (!result.ok) {
            return;   // 가진 목록을 그대로 둔다. 다음 요청이나 재접속 때 다시 받는다.
        }
        QList<DiscoveryInterface> interfaces;
        const QJsonArray items = result.body.value("items").toArray();
        for (const QJsonValue& item : items) {
            const QJsonObject json = item.toObject();
            interfaces.append(DiscoveryInterface{json.value("address").toString(), json.value("label").toString()});
        }
        emit interfacesListed(interfaces);
    });
}

void RemoteDeviceDiscovery::startDiscovery(int timeout, const QList<QHostAddress>& localAddresses) {
    stopDiscovery();

    QJsonArray protocols;
    if (m_mdns) protocols.append("mdns");
    if (m_ssdp) protocols.append("ssdp");

    const QString jobId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_job = jobId;

    QJsonArray interfaces;
    for (const QHostAddress& address : localAddresses) {
        interfaces.append(address.toString());
    }
    const QJsonObject request{
        {"jobId", jobId},
        {"protocols", protocols},   // 비어 있어도 보낸다. 엔진이 곧바로 끝났다고 알린다
        {"interfaces", interfaces},
        {"timeoutMs", timeout},
    };
    m_client->post("/discovery", request, this, [this, jobId](const ApiResult& result) {
        if (!result.ok && m_job == jobId) {
            emit error(result.errorMessage);
            end();
        }
    });
}

void RemoteDeviceDiscovery::stopDiscovery() {
    if (m_job.isEmpty()) {
        return;
    }
    m_client->del("/discovery/" + m_job, this, [](const ApiResult&) {});
    m_job.clear();
}

void RemoteDeviceDiscovery::onEvent(const QString& type, const QJsonObject& data) {
    if (m_job.isEmpty() || !type.startsWith("discovery.") || data.value("jobId").toString() != m_job) {
        return;
    }
    if (type == "discovery.device") {
        if (data.value("kind").toString() == "other") {
            emit deviceDiscovered(OnvifJson::discoveredDeviceFromJson(data.value("device").toObject()));
        }
    } else if (type == "discovery.info") {
        emit info(data.value("message").toString());
    } else if (type == "discovery.error") {
        emit error(data.value("message").toString());
    } else if (type == "discovery.finished") {
        end();
    }
}

void RemoteDeviceDiscovery::end() {
    m_job.clear();
    emit discoveryFinished();
}
