#include "device_registry.h"
#include "database.h"
#include <QDebug>
#include <QDir>
#include <QSet>
#include <QStandardPaths>
#include <QStringList>

DeviceRegistry::DeviceRegistry(QObject* parent)
    : CameraDirectory(parent)
    , m_database(std::make_unique<Database>())
{
}

DeviceRegistry::~DeviceRegistry() = default;

QString DeviceRegistry::defaultDatabasePath() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath("vms.db");
}

bool DeviceRegistry::initialize(const QString& dbPath) {
    if (!m_database->open(dbPath)) {
        return false;
    }

    const QList<CameraInfo> cameras = m_database->cameras()->loadCameras();
    for (const CameraInfo& cam : cameras) {
        m_cameras.insert(cam.id, cam);
    }
    return true;
}

// DB 에 저장되는 필드만 비교한다. 런타임 상태(status, 스트림 상태)는 보지 않는다.
static bool persistedFieldsDiffer(const CameraInfo& a, const CameraInfo& b) {
    return a.name != b.name || a.model != b.model || a.serialNumber != b.serialNumber
        || a.manufacturer != b.manufacturer || a.firmwareVersion != b.firmwareVersion
        || a.ip != b.ip || a.port != b.port || a.username != b.username || a.password != b.password
        || a.rtspUrl != b.rtspUrl || a.rtspUrlSub != b.rtspUrlSub || a.onvifPath != b.onvifPath
        || a.type != b.type || a.recording != b.recording || a.recordEnabled != b.recordEnabled || a.recordSchedule != b.recordSchedule || a.analysisEnabled != b.analysisEnabled
        || a.captureIntervalSeconds != b.captureIntervalSeconds || a.group != b.group;
}

bool DeviceRegistry::reload() {
    if (!m_database->isOpen()) {
        return false;
    }

    const QList<CameraInfo> rows = m_database->cameras()->loadCameras();
    QStringList added, updated, removed;
    QSet<QString> seen;

    for (const CameraInfo& row : rows) {
        seen.insert(row.id);
        auto it = m_cameras.find(row.id);
        if (it == m_cameras.end()) {
            m_cameras.insert(row.id, row);
            added.append(row.id);
        } else if (persistedFieldsDiffer(it.value(), row)) {
            it.value() = row;   // 스트림 상태는 Unknown 으로 돌아간다 (updateCamera 와 같은 규칙)
            updated.append(row.id);
        }
    }
    for (auto it = m_cameras.begin(); it != m_cameras.end();) {
        if (!seen.contains(it.key())) {
            removed.append(it.key());
            it = m_cameras.erase(it);
        } else {
            ++it;
        }
    }

    // 목록을 다 맞춘 뒤에 알린다. 슬롯이 getCamera() 를 불러도 일관된 상태를 본다.
    for (const QString& id : removed) emit cameraRemoved(id);
    for (const QString& id : added) emit cameraAdded(id);
    for (const QString& id : updated) emit cameraUpdated(id);

    return !(added.isEmpty() && updated.isEmpty() && removed.isEmpty());
}

QString DeviceRegistry::addCamera(const CameraInfo& info) {
    CameraInfo newInfo = info;
    if (newInfo.id.isEmpty()) {
        newInfo.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    }

    m_cameras.insert(newInfo.id, newInfo);
    m_database->cameras()->saveCamera(newInfo);

    emit cameraAdded(newInfo.id);
    return newInfo.id;
}

bool DeviceRegistry::removeCamera(const QString& id) {
    if (!m_cameras.contains(id)) {
        return false;
    }

    m_cameras.remove(id);
    m_database->cameras()->removeCamera(id);

    emit cameraRemoved(id);
    return true;
}

bool DeviceRegistry::updateCamera(const CameraInfo& info) {
    if (!m_cameras.contains(info.id)) {
        return false;
    }

    // URL 이나 자격 증명이 바뀌었을 수 있으므로 이전 확인 결과는 버린다.
    // cameraUpdated 를 받은 StreamManager 가 다시 확인한다.
    CameraInfo updated = info;
    updated.mainStreamState = StreamState::Unknown;
    updated.subStreamState = StreamState::Unknown;
    updated.mainStreamError.clear();
    updated.subStreamError.clear();
    updated.status = updated.deriveStatus();

    m_cameras[info.id] = updated;
    m_database->cameras()->saveCamera(updated);

    emit cameraUpdated(info.id);
    return true;
}

bool DeviceRegistry::contains(const QString& id) const {
    return m_cameras.contains(id);
}

CameraInfo DeviceRegistry::getCamera(const QString& id) const {
    return m_cameras.value(id);
}

QList<CameraInfo> DeviceRegistry::getAllCameras() const {
    return m_cameras.values();
}

int DeviceRegistry::cameraCount() const {
    return m_cameras.count();
}

void DeviceRegistry::setRecording(const QString& id, bool recording, const QString& error) {
    auto it = m_cameras.find(id);
    if (it == m_cameras.end() || (it->recording == recording && it->recordError == error)) {
        return;
    }
    it->recording = recording;
    it->recordError = error;
    emit cameraStatusChanged(id, it->status);
}

void DeviceRegistry::setStreamState(const QString& id, bool subStream, StreamState state, const QString& error) {
    auto it = m_cameras.find(id);
    if (it == m_cameras.end()) {
        return;
    }
    CameraInfo& info = it.value();
    StreamState& target = subStream ? info.subStreamState : info.mainStreamState;
    QString& targetError = subStream ? info.subStreamError : info.mainStreamError;

    bool changed = (target != state) || (targetError != error);
    target = state;
    targetError = error;

    CameraStatus newStatus = info.deriveStatus();
    changed = changed || (info.status != newStatus);
    info.status = newStatus;

    // 개별 스트림 결과가 바뀌면 전체 status 가 같아도 표(장치 관리)는 다시 그려야 한다.
    if (changed) {
        emit cameraStatusChanged(id, newStatus);
    }
}
