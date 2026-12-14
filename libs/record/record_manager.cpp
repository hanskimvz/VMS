#include "record_manager.h"
#include "database.h"
#include "device_registry.h"
#include "stream_hub.h"
#include "record_schedule.h"
#include <QCoreApplication>
#include <QDateTime>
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
    m_scheduleClockOffsetSeconds = qEnvironmentVariable("VMS_RECORD_SCHEDULE_OFFSET").toLongLong();
    if (m_scheduleClockOffsetSeconds != 0) {
        qWarning() << "RecordManager: the schedule clock is shifted by" << m_scheduleClockOffsetSeconds << "s (VMS_RECORD_SCHEDULE_OFFSET, testing)";
    }
    // 일정은 시간 단위다. 20초마다 보면 경계에서 많아야 20초 늦는다.
    m_scheduleTimer.setInterval(20 * 1000);
    connect(&m_scheduleTimer, &QTimer::timeout, this, &RecordManager::applySchedule);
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
    m_scheduleTimer.start();
}

void RecordManager::stopAll() {
    m_scheduleTimer.stop();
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

    if (m_options.hub) {
        for (auto it = m_sessions.constBegin(); it != m_sessions.constEnd(); ++it) {
            m_options.hub->closeStream(StreamHub::key(it.key(), false), "Engine is stopping");
        }
    }
    for (auto it = m_sessions.constBegin(); it != m_sessions.constEnd(); ++it) {
        m_registry->setRecording(it.key(), false);
    }
    qDeleteAll(m_sessions);
    m_sessions.clear();
    m_linkStates.clear();
    m_started = false;
}

bool RecordManager::accepts(const QString& id, const QString& name) const {
    return m_options.cameraFilter.isEmpty()
        || m_options.cameraFilter.contains(id)
        || m_options.cameraFilter.contains(name);
}

bool RecordManager::shouldRecord(const CameraInfo& camera) const {
    if (!accepts(camera.id, camera.name) || !camera.recordEnabled) {
        return false;
    }
    return RecordSchedule::allows(camera.recordSchedule,
                                  QDateTime::currentDateTime().addSecs(m_scheduleClockOffsetSeconds));
}

void RecordManager::applySchedule() {
    if (!m_started) {
        return;
    }
    const QList<CameraInfo> cameras = m_registry->getAllCameras();
    for (const CameraInfo& camera : cameras) {
        const bool wanted = shouldRecord(camera);
        if (wanted && !m_sessions.contains(camera.id)) {
            qInfo().noquote() << QString("[%1] the record schedule starts now").arg(displayName(camera.id));
            startSession(camera.id);
        } else if (!wanted && m_sessions.contains(camera.id)) {
            qInfo().noquote() << QString("[%1] the record schedule ends now").arg(displayName(camera.id));
            stopSession(camera.id);
        }
    }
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
    if (!shouldRecord(cam)) {
        return;    // 녹화를 꺼 둔 카메라, 일정 밖의 시간: 라이브와 캡처는 LiveSessionManager 가 필요할 때 스트림을 연다
    }
    emit sessionStarting(cam.id);

    RecordSession::Config config;
    config.cameraId = cam.id;
    config.cameraName = cam.name.isEmpty() ? cam.ip : cam.name;
    config.url = cam.getRtspUrl(false);   // 녹화는 메인 스트림
    config.username = cam.username;
    config.password = cam.password;
    config.storageRoot = m_options.storageRoot;
    config.segmentSeconds = m_options.segmentSeconds;
    config.dumpMetadata = m_options.dumpMetadata;
    if (m_options.hub) {
        config.hub = m_options.hub;
        config.hubKey = StreamHub::key(cam.id, false);
        m_options.hub->openStream(config.hubKey);
    }

    auto* session = new RecordSession(config, this);
    connect(session, &RecordSession::connected, this, &RecordManager::onConnected);
    connect(session, &RecordSession::disconnected, this, &RecordManager::onDisconnected);
    connect(session, &RecordSession::segmentStarted, this, &RecordManager::onSegmentStarted);
    connect(session, &RecordSession::segmentFinished, this, &RecordManager::onSegmentFinished);
    connect(session, &RecordSession::cameraEvent, this, &RecordManager::onCameraEvent);
    connect(session, &RecordSession::recordingFailed, this, &RecordManager::onRecordingFailed);
    connect(session, &RecordSession::segmentDiscarded, this, &RecordManager::onSegmentDiscarded);
    connect(session, &RecordSession::recordingResumed, this, &RecordManager::onRecordingResumed);

    m_sessions.insert(id, session);
    session->start();
    m_registry->setRecording(id, true);
    qInfo().noquote() << QString("[%1] record session started: %2").arg(config.cameraName, config.url);
}

void RecordManager::stopSession(const QString& id) {
    RecordSession* session = m_sessions.take(id);
    m_linkStates.remove(id);
    m_writeFailedSince.remove(id);
    m_writeFailReason.remove(id);
    if (!session) {
        return;
    }
    m_registry->setRecording(id, false);
    const QString name = session->config().cameraName;
    session->stop();
    if (m_options.hub) {
        // 라이브로 보던 클라이언트의 연결은 여기서 끝난다. 세션이 다시 만들어지면 클라이언트가 다시 붙는다.
        m_options.hub->closeStream(StreamHub::key(id, false), "Camera session ended");
    }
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
        if (shouldRecord(cam) && cfg.url == cam.getRtspUrl(false) && cfg.username == cam.username && cfg.password == cam.password) {
            m_registry->setRecording(id, !m_writeFailedSince.contains(id), m_writeFailReason.value(id));   // 수정이 이 값을 지웠을 수 있다
            // 등록부는 수정 때 스트림 상태를 Unknown 으로 되돌린다. 세션은 그대로라 다시 알려 주지 않으므로
            // 마지막으로 알던 상태를 여기서 되살린다.
            const auto link = m_linkStates.constFind(id);
            if (link != m_linkStates.constEnd()) {
                m_registry->setStreamState(id, false, link->connected ? StreamState::Ok : StreamState::Failed,
                                           link->connected ? QString() : link->reason);
            }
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
    // 녹화 세션이 붙어 있다는 것이 곧 메인 스트림이 살아 있다는 가장 확실한 증거다.
    // 등록부가 cameraStatusChanged 를 내고, 엔진 API 가 그것을 클라이언트에 알린다.
    m_linkStates.insert(cameraId, LinkState{true, QString()});
    m_registry->setStreamState(cameraId, false, StreamState::Ok, QString());
}

void RecordManager::onDisconnected(const QString& cameraId, const QString& reason) {
    qWarning().noquote() << QString("[%1] disconnected: %2 (retry in %3 s)")
        .arg(displayName(cameraId), reason).arg(RecordSession::RETRY_DELAY_MS / 1000);
    // 끊김 / 다시 붙음의 기록(camera_events)은 등록부의 상태를 보는 LinkEventLogger 가 남긴다.
    m_linkStates.insert(cameraId, LinkState{false, reason});
    m_registry->setStreamState(cameraId, false, StreamState::Failed, reason);
}

// 녹화 파일을 쓰지 못한다 / 다시 쓴다: camera_events 에 sys:Recording/Failed / Resumed 로 남기고 알린다.
// 카메라 접속은 그대로이므로(라이브도 계속 나온다) 이 이벤트가 없으면 화면에서는 알 길이 없다.
void RecordManager::storeSystemEvent(const QString& cameraId, const QString& topic, const QString& data) {
    CameraEvent event;
    event.cameraId = cameraId;
    event.time = QDateTime::currentDateTimeUtc();
    event.topic = topic;
    event.data = data.simplified().left(300);
    if (m_registry->database()->events()->saveCameraEvent(&event)) {
        emit cameraEventStored(event);
    }
}

void RecordManager::onRecordingFailed(const QString& cameraId, const QString& reason) {
    if (!m_sessions.contains(cameraId) || m_writeFailedSince.contains(cameraId)) {
        return;
    }
    qWarning().noquote() << QString("[%1] cannot write the recording: %2 (retry every %3 s; live video goes on)")
        .arg(displayName(cameraId), reason).arg(RecordSession::WRITE_RETRY_MS / 1000);
    m_writeFailedSince.insert(cameraId, QDateTime::currentMSecsSinceEpoch());
    m_writeFailReason.insert(cameraId, reason.simplified().left(300));
    m_registry->setRecording(cameraId, false, m_writeFailReason.value(cameraId));
    storeSystemEvent(cameraId, "sys:Recording/Failed", reason);
}

void RecordManager::onRecordingResumed(const QString& cameraId) {
    const auto since = m_writeFailedSince.constFind(cameraId);
    if (!m_sessions.contains(cameraId) || since == m_writeFailedSince.constEnd()) {
        return;
    }
    const qint64 seconds = (QDateTime::currentMSecsSinceEpoch() - since.value()) / 1000;
    m_writeFailedSince.erase(since);
    m_writeFailReason.remove(cameraId);
    qInfo().noquote() << QString("[%1] recording is written again after %2 s").arg(displayName(cameraId)).arg(seconds);
    m_registry->setRecording(cameraId, true);
    storeSystemEvent(cameraId, "sys:Recording/Resumed", QString("Recording again after %1 s").arg(seconds));
}

void RecordManager::onSegmentStarted(const RecordingInfo& info) {
    // 끝 시각이 빈 행을 먼저 넣는다. 엔진이 죽어도 "여기서부터 녹화가 있었다"는 기록이 남는다.
    if (!m_registry->database()->recordings()->saveRecording(info)) {
        qWarning() << "RecordManager: failed to index segment" << info.filePath;
    }
    qInfo().noquote() << QString("[%1] segment started: %2").arg(displayName(info.cameraId), info.filePath);
    emit segmentStarted(info);
}

void RecordManager::onSegmentDiscarded(const RecordingInfo& info) {
    m_registry->database()->recordings()->removeRecording(info.id);
    qInfo().noquote() << QString("[%1] empty segment removed: %2").arg(displayName(info.cameraId), info.filePath);
}

void RecordManager::onSegmentFinished(const RecordingInfo& info) {
    if (!m_registry->database()->recordings()->saveRecording(info)) {
        qWarning() << "RecordManager: failed to index segment" << info.filePath;
    }
    qInfo().noquote() << QString("[%1] segment finished: %2 (%3 s, %4 KB)")
        .arg(displayName(info.cameraId), info.filePath)
        .arg(info.startTime.secsTo(info.endTime))
        .arg(info.fileSize / 1024);
    emit segmentFinished(info);
}

void RecordManager::onCameraEvent(const CameraEvent& received) {
    // 키는 DB 가 정한다. 저장한 뒤의 값(id 포함)을 알린다.
    CameraEvent event = received;
    m_registry->database()->events()->saveCameraEvent(&event);
    qInfo().noquote() << QString("[%1] event: %2 %3 | %4 | %5")
        .arg(displayName(event.cameraId), event.topic, event.operation, event.source, event.data);
    emit cameraEventStored(event);
}

// 엔진이 비정상 종료하면 마지막 세그먼트의 행에 끝 시각이 없다. MKV 는 트레일러가 없어도 읽히므로
// 파일이 남아 있으면 파일의 수정 시각을 끝 시각으로 삼아 살리고, 파일이 없으면 행을 지운다.
void RecordManager::repairUnfinishedRecordings() {
    Database* db = m_registry->database();
    const QList<RecordingInfo> open = db->recordings()->getUnfinishedRecordings();
    for (RecordingInfo rec : open) {
        const QFileInfo file(rec.filePath);
        if (file.exists() && file.size() > 0) {
            rec.endTime = file.lastModified().toUTC();
            rec.fileSize = file.size();
            db->recordings()->saveRecording(rec);
            qInfo() << "RecordManager: repaired unfinished segment" << rec.filePath;
        } else {
            db->recordings()->removeRecording(rec.id);
            qInfo() << "RecordManager: dropped index of missing segment" << rec.filePath;
        }
    }
}
