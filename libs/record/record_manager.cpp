#include "record_manager.h"
#include "database.h"
#include "device_registry.h"
#include <QCoreApplication>
#include <QDebug>
#include <QFileInfo>

RecordManager::RecordManager(DeviceRegistry* registry, const Options& options, QObject* parent)
    : QObject(parent)
    , m_registry(registry)
    , m_options(options)
{
    connect(m_registry, &DeviceRegistry::cameraAdded, this, &RecordManager::onCameraAdded);
    connect(m_registry, &DeviceRegistry::cameraUpdated, this, &RecordManager::onCameraUpdated);
    connect(m_registry, &DeviceRegistry::cameraRemoved, this, &RecordManager::onCameraRemoved);
}

RecordManager::~RecordManager() {
    stopAll();
}

void RecordManager::start() {
    if (m_started) {
        return;
    }
    m_started = true;

    repairUnfinishedRecordings();

    const QList<CameraInfo> cameras = m_registry->getAllCameras();
    for (const CameraInfo& cam : cameras) {
        startSession(cam.id);
    }
    qInfo() << "RecordManager: started" << m_sessions.size() << "session(s), storage:" << m_options.storageRoot;
}

void RecordManager::stopAll() {
    if (m_sessions.isEmpty()) {
        m_started = false;
        return;
    }

    // 먼저 전부에 종료를 요청하고 그다음에 기다린다. 하나씩 기다리면 16채널에서 종료가 길어진다.
    for (RecordSession* session : std::as_const(m_sessions)) {
        session->requestStop();
    }
    for (RecordSession* session : std::as_const(m_sessions)) {
        session->wait();
    }
    // 스레드가 끝나기 직전에 낸 segmentFinished 가 큐에 남아 있다. 지우기 전에 DB 에 반영한다.
    QCoreApplication::sendPostedEvents(this);

    qDeleteAll(m_sessions);
    m_sessions.clear();
    m_started = false;
}

bool RecordManager::accepts(const QString& id, const QString& name) const {
    return m_options.cameraFilter.isEmpty()
        || m_options.cameraFilter.contains(id)
        || m_options.cameraFilter.contains(name);
}

QString RecordManager::displayName(const QString& cameraId) const {
    const QString name = m_registry->getCamera(cameraId).name;
    return name.isEmpty() ? cameraId : name;
}

void RecordManager::startSession(const QString& id) {
    if (m_sessions.contains(id) || !m_registry->contains(id)) {
        return;
    }
    const CameraInfo cam = m_registry->getCamera(id);
    if (!accepts(cam.id, cam.name)) {
        return;
    }

    RecordSession::Config config;
    config.cameraId = cam.id;
    config.cameraName = cam.name.isEmpty() ? cam.ip : cam.name;
    config.url = cam.getRtspUrl(false);   // 녹화는 메인 스트림
    config.username = cam.username;
    config.password = cam.password;
    config.storageRoot = m_options.storageRoot;
    config.segmentSeconds = m_options.segmentSeconds;
    config.dumpMetadata = m_options.dumpMetadata;

    auto* session = new RecordSession(config, this);
    connect(session, &RecordSession::connected, this, &RecordManager::onConnected);
    connect(session, &RecordSession::disconnected, this, &RecordManager::onDisconnected);
    connect(session, &RecordSession::segmentStarted, this, &RecordManager::onSegmentStarted);
    connect(session, &RecordSession::segmentFinished, this, &RecordManager::onSegmentFinished);
    connect(session, &RecordSession::cameraEvent, this, &RecordManager::onCameraEvent);

    m_sessions.insert(id, session);
    session->start();
    qInfo().noquote() << QString("[%1] record session started: %2").arg(config.cameraName, config.url);
}

void RecordManager::stopSession(const QString& id) {
    RecordSession* session = m_sessions.take(id);
    if (!session) {
        return;
    }
    const QString name = session->config().cameraName;
    session->stop();
    QCoreApplication::sendPostedEvents(this);   // 마지막 segmentFinished 반영
    delete session;
    qInfo().noquote() << QString("[%1] record session stopped").arg(name);
}

void RecordManager::onCameraAdded(const QString& id) {
    if (m_started) {
        startSession(id);
    }
}

void RecordManager::onCameraUpdated(const QString& id) {
    if (!m_started) {
        return;
    }
    // 이름만 바뀐 경우 등 접속 정보가 그대로면 녹화를 끊지 않는다.
    if (RecordSession* session = m_sessions.value(id)) {
        const CameraInfo cam = m_registry->getCamera(id);
        const RecordSession::Config& cfg = session->config();
        if (cfg.url == cam.getRtspUrl(false) && cfg.username == cam.username && cfg.password == cam.password) {
            return;
        }
    }
    stopSession(id);
    startSession(id);
}

void RecordManager::onCameraRemoved(const QString& id) {
    stopSession(id);
}

void RecordManager::onConnected(const QString& cameraId, const QString& streams) {
    qInfo().noquote() << QString("[%1] connected: %2").arg(displayName(cameraId), streams);
}

void RecordManager::onDisconnected(const QString& cameraId, const QString& reason) {
    qWarning().noquote() << QString("[%1] disconnected: %2 (retry in %3 s)")
        .arg(displayName(cameraId), reason).arg(RecordSession::RETRY_DELAY_MS / 1000);
}

void RecordManager::onSegmentStarted(const RecordingInfo& info) {
    // 끝 시각이 빈 행을 먼저 넣는다. 엔진이 죽어도 "여기서부터 녹화가 있었다"는 기록이 남는다.
    if (!m_registry->database()->saveRecording(info)) {
        qWarning() << "RecordManager: failed to index segment" << info.filePath;
    }
    qInfo().noquote() << QString("[%1] segment started: %2").arg(displayName(info.cameraId), info.filePath);
}

void RecordManager::onSegmentFinished(const RecordingInfo& info) {
    if (!m_registry->database()->saveRecording(info)) {
        qWarning() << "RecordManager: failed to index segment" << info.filePath;
    }
    qInfo().noquote() << QString("[%1] segment finished: %2 (%3 s, %4 KB)")
        .arg(displayName(info.cameraId), info.filePath)
        .arg(info.startTime.secsTo(info.endTime))
        .arg(info.fileSize / 1024);
}

void RecordManager::onCameraEvent(const CameraEvent& event) {
    m_registry->database()->saveCameraEvent(event);
    qInfo().noquote() << QString("[%1] event: %2 %3 | %4 | %5")
        .arg(displayName(event.cameraId), event.topic, event.operation, event.source, event.data);
}

// 엔진이 비정상 종료하면 마지막 세그먼트의 행에 끝 시각이 없다. MKV 는 트레일러가 없어도 읽히므로
// 파일이 남아 있으면 파일의 수정 시각을 끝 시각으로 삼아 살리고, 파일이 없으면 행을 지운다.
void RecordManager::repairUnfinishedRecordings() {
    Database* db = m_registry->database();
    const QList<RecordingInfo> open = db->getUnfinishedRecordings();
    for (RecordingInfo rec : open) {
        const QFileInfo file(rec.filePath);
        if (file.exists() && file.size() > 0) {
            rec.endTime = file.lastModified().toUTC();
            rec.fileSize = file.size();
            db->saveRecording(rec);
            qInfo() << "RecordManager: repaired unfinished segment" << rec.filePath;
        } else {
            db->removeRecording(rec.id);
            qInfo() << "RecordManager: dropped index of missing segment" << rec.filePath;
        }
    }
}
