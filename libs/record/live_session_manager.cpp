#include "live_session_manager.h"

#include <QDebug>

#include "device_registry.h"
#include "record_manager.h"
#include "record_session.h"
#include "stream_hub.h"

LiveSessionManager::LiveSessionManager(DeviceRegistry* registry, RecordManager* recorder, StreamHub* hub, QObject* parent)
    : QObject(parent)
    , m_registry(registry)
    , m_recorder(recorder)
    , m_hub(hub)
{
    m_idleTimer.setInterval(1000);
    connect(&m_idleTimer, &QTimer::timeout, this, &LiveSessionManager::onIdleTimer);
    connect(m_registry, &DeviceRegistry::cameraUpdated, this, &LiveSessionManager::onCameraUpdated);
    connect(m_registry, &DeviceRegistry::cameraRemoved, this, &LiveSessionManager::onCameraRemoved);
    if (m_recorder) {
        // 녹화하지 않던 카메라의 녹화가 켜진다: 라이브용으로 열어 둔 메인 스트림을 먼저 닫는다.
        // 보던 클라이언트는 stream_closed 를 받고 다시 붙어 녹화 세션의 스트림을 받는다.
        connect(m_recorder, &RecordManager::sessionStarting, this, [this](const QString& cameraId) {
            const QString key = StreamHub::key(cameraId, false);
            if (m_entries.contains(key)) {
                stopEntry(key, "Recording started");
            }
        });
    }
}

LiveSessionManager::~LiveSessionManager() {
    stopAll();
}

bool LiveSessionManager::ownsStream(const QString& cameraId, bool subStream) const {
    return m_entries.contains(StreamHub::key(cameraId, subStream));
}

bool LiveSessionManager::ensureStream(const QString& cameraId, bool subStream) {
    const QString key = StreamHub::key(cameraId, subStream);

    auto existing = m_entries.find(key);
    if (existing != m_entries.end()) {
        existing->idle = false;   // 닫으려던 참이었으면 취소한다
        return true;
    }
    if (m_hub->hasStream(key)) {
        return true;   // 녹화 세션이 넣고 있는 메인 스트림
    }
    if (!m_registry->contains(cameraId)) {
        return false;
    }
    if (!subStream && m_recorder && m_recorder->hasSession(cameraId)) {
        return false;  // 녹화 세션이 있는데 허브에 없다: 지금 막 정리되는 중이다. 클라이언트가 다시 시도한다.
    }

    const CameraInfo cam = m_registry->getCamera(cameraId);
    RecordSession::Config config;
    config.cameraId = cam.id;
    config.cameraName = (cam.name.isEmpty() ? cam.ip : cam.name) + (subStream ? " sub" : " main");
    config.url = cam.getRtspUrl(subStream);
    config.username = cam.username;
    config.password = cam.password;
    config.record = false;
    config.hub = m_hub;
    config.hubKey = key;
    m_hub->openStream(key);

    Entry entry;
    entry.cameraId = cameraId;
    entry.subStream = subStream;
    entry.session = new RecordSession(config, this);
    connect(entry.session, &RecordSession::connected, this, [this, cameraId, subStream, name = config.cameraName](const QString&, const QString& streams) {
        qInfo().noquote() << QString("[%1] live session connected: %2").arg(name, streams);
        m_registry->setStreamState(cameraId, subStream, StreamState::Ok, QString());
    });
    connect(entry.session, &RecordSession::disconnected, this, [this, cameraId, subStream, name = config.cameraName](const QString&, const QString& reason) {
        qWarning().noquote() << QString("[%1] live session disconnected: %2").arg(name, reason);
        m_registry->setStreamState(cameraId, subStream, StreamState::Failed, reason);
    });
    m_entries.insert(key, entry);
    entry.session->start();
    qInfo().noquote() << QString("[%1] live session started (%2 on demand)").arg(config.cameraName).arg(m_entries.size());

    if (!m_idleTimer.isActive()) {
        m_idleTimer.start();
    }
    return true;
}

void LiveSessionManager::stopEntry(const QString& key, const QString& reason) {
    const Entry entry = m_entries.take(key);
    if (!entry.session) {
        return;
    }
    const QString name = entry.session->config().cameraName;
    entry.session->stop();
    m_hub->closeStream(key, reason);
    delete entry.session;
    qInfo().noquote() << QString("[%1] live session stopped: %2").arg(name, reason);
    if (m_entries.isEmpty()) {
        m_idleTimer.stop();
    }
}

void LiveSessionManager::stopAll() {
    // 먼저 전부에 종료를 요청해 두면 하나씩 기다리는 시간이 겹친다.
    for (const Entry& entry : std::as_const(m_entries)) {
        entry.session->requestStop();
    }
    const QStringList keys = m_entries.keys();
    for (const QString& key : keys) {
        stopEntry(key, "Engine is stopping");
    }
}

void LiveSessionManager::onIdleTimer() {
    QStringList expired;
    for (auto it = m_entries.begin(); it != m_entries.end(); ++it) {
        if (m_hub->subscriberCount(it.key()) > 0) {
            it->idle = false;
            continue;
        }
        if (!it->idle) {
            it->idle = true;
            it->idleSince.start();
        } else if (it->idleSince.elapsed() >= IDLE_CLOSE_MS) {
            expired.append(it.key());
        }
    }
    for (const QString& key : std::as_const(expired)) {
        stopEntry(key, "No viewers");
    }
}

void LiveSessionManager::onCameraUpdated(const QString& id) {
    const CameraInfo cam = m_registry->getCamera(id);
    for (bool sub : {false, true}) {
        const QString key = StreamHub::key(id, sub);
        const auto it = m_entries.constFind(key);
        if (it == m_entries.constEnd()) {
            continue;
        }
        const RecordSession::Config& cfg = it->session->config();
        if (cfg.url == cam.getRtspUrl(sub) && cfg.username == cam.username && cfg.password == cam.password) {
            // 접속 정보는 그대로다. 등록부가 수정 때 지운 스트림 상태는 다음 접속 변화 때 다시 채워진다.
            continue;
        }
        // 보던 클라이언트는 stream_closed 를 받고 다시 붙는다. 그때 새 접속 정보로 세션을 다시 연다.
        stopEntry(key, "Camera settings changed");
    }
}

void LiveSessionManager::onCameraRemoved(const QString& id) {
    for (bool sub : {false, true}) {
        const QString key = StreamHub::key(id, sub);
        if (m_entries.contains(key)) {
            stopEntry(key, "Camera removed");
        }
    }
}
