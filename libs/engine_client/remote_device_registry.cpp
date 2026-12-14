#include "remote_device_registry.h"

#include <QCollator>
#include <QDebug>
#include <algorithm>
#include <QJsonObject>

#include "api_json.h"
#include "engine_client.h"

RemoteDeviceRegistry::RemoteDeviceRegistry(EngineClient* client, QObject* parent)
    : CameraDirectory(parent)
    , m_client(client)
{
    connect(m_client, &EngineClient::connected, this, &RemoteDeviceRegistry::refresh);
    connect(m_client, &EngineClient::eventReceived, this,
        [this](const QString& type, const QJsonObject& data, const QDateTime&) { onEvent(type, data); });
    if (m_client->isConnected()) {
        refresh();
    }
}

bool RemoteDeviceRegistry::contains(const QString& id) const {
    return m_cameras.contains(id);
}

CameraInfo RemoteDeviceRegistry::getCamera(const QString& id) const {
    return m_cameras.value(id);
}

QList<CameraInfo> RemoteDeviceRegistry::getAllCameras() const {
    // 이름순 (숫자는 값으로: cam2 가 cam10 앞), 이름이 같으면 IP, 그다음 id. 해시의 순서는 실행할 때마다 달라서
    // 정렬하지 않으면 트리와 목록의 순서가 뒤섞인다. 화면들은 이 순서를 그대로 쓴다.
    QList<CameraInfo> cameras = m_cameras.values();
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(cameras.begin(), cameras.end(), [&collator](const CameraInfo& a, const CameraInfo& b) {
        if (const int byName = collator.compare(a.name, b.name)) {
            return byName < 0;
        }
        if (const int byIp = collator.compare(a.ip, b.ip)) {
            return byIp < 0;
        }
        return a.id < b.id;
    });
    return cameras;
}

int RemoteDeviceRegistry::cameraCount() const {
    return m_cameras.size();
}

void RemoteDeviceRegistry::refresh() {
    const int serial = ++m_refreshSerial;
    m_client->fetchCameras(this, [this, serial](const ApiResult& result, const QList<CameraInfo>& cameras) {
        if (serial != m_refreshSerial) {
            return;
        }
        if (!result.ok) {
            qWarning().noquote() << "RemoteDeviceRegistry: cannot load cameras:" << result.errorCode << result.errorMessage;
            emit loadFailed(result.errorCode, result.errorMessage);
            return;
        }
        applyList(cameras);
    });
}

// 새로 받은 목록과 가진 것을 비교해 달라진 만큼만 시그널을 낸다.
// 재접속할 때마다 화면 전체를 다시 그리지 않게 하기 위함이다.
void RemoteDeviceRegistry::applyList(const QList<CameraInfo>& cameras) {
    QMap<QString, CameraInfo> incoming;
    for (const CameraInfo& info : cameras) {
        if (!info.id.isEmpty()) {
            incoming.insert(info.id, info);
        }
    }

    const QList<QString> oldIds = m_cameras.keys();
    for (const QString& id : oldIds) {
        if (!incoming.contains(id)) {
            m_cameras.remove(id);
            emit cameraRemoved(id);
        }
    }

    for (auto it = incoming.constBegin(); it != incoming.constEnd(); ++it) {
        const auto existing = m_cameras.constFind(it.key());
        if (existing == m_cameras.constEnd()) {
            m_cameras.insert(it.key(), it.value());
            emit cameraAdded(it.key());
            continue;
        }
        const CameraInfo before = existing.value();
        if (sameCamera(before, it.value())) {
            continue;
        }
        m_cameras.insert(it.key(), it.value());
        emit cameraUpdated(it.key());
        if (before.status != it.value().status) {
            emit cameraStatusChanged(it.key(), it.value().status);
        }
    }

    m_loaded = true;
    emit loaded();
}

void RemoteDeviceRegistry::onEvent(const QString& type, const QJsonObject& data) {
    if (!type.startsWith("camera.")) {
        return;
    }
    // 목록을 받는 중에 온 이벤트도 그대로 적용한다. 곧 도착할 목록이 더 새것이면 그것이 덮어쓴다.
    const QString id = data.value("id").toString();
    if (id.isEmpty()) {
        return;
    }

    if (type == "camera.added" || type == "camera.updated") {
        const bool known = m_cameras.contains(id);
        m_cameras.insert(id, ApiJson::cameraFromJson(data));
        if (known) {
            emit cameraUpdated(id);
        } else {
            emit cameraAdded(id);
        }
    } else if (type == "camera.removed") {
        if (m_cameras.remove(id) > 0) {
            emit cameraRemoved(id);
        }
    } else if (type == "camera.status") {
        auto it = m_cameras.find(id);
        if (it != m_cameras.end()) {
            ApiJson::applyCameraStatus(it.value(), data);
            emit cameraStatusChanged(id, it->status);
        }
    }
}

bool RemoteDeviceRegistry::sameCamera(const CameraInfo& a, const CameraInfo& b) {
    // 필드를 하나씩 비교하면 CameraInfo 에 필드가 늘 때 빠뜨리기 쉽다. API 형식으로 바꿔 통째로 비교한다.
    return ApiJson::camera(a, true) == ApiJson::camera(b, true);
}
