#include "stream_health_monitor.h"

#include <QDebug>

#include "device_registry.h"
#include "record_manager.h"
#include "stream_health_checker.h"

namespace {

QString flightKey(const QString& id, bool subStream) {
    return id + (subStream ? "/sub" : "/main");
}

} // namespace

StreamHealthMonitor::StreamHealthMonitor(DeviceRegistry* registry, RecordManager* recorder, QObject* parent)
    : QObject(parent)
    , m_registry(registry)
    , m_recorder(recorder)
    , m_checker(std::make_unique<StreamHealthChecker>())
{
    connect(m_checker.get(), &StreamHealthChecker::streamChecked, this, &StreamHealthMonitor::onStreamChecked);
    connect(&m_timer, &QTimer::timeout, this, &StreamHealthMonitor::checkAll);

    // 새 카메라와 수정된 카메라는 다음 주기를 기다리지 않고 바로 확인한다.
    // (등록부는 수정 때 두 스트림 상태를 Unknown 으로 되돌린다.)
    connect(m_registry, &DeviceRegistry::cameraAdded, this, &StreamHealthMonitor::checkCamera);
    connect(m_registry, &DeviceRegistry::cameraUpdated, this, &StreamHealthMonitor::checkCamera);
}

StreamHealthMonitor::~StreamHealthMonitor() {
    m_timer.stop();
    m_checker.reset();   // 진행 중인 프로브를 중단하고 기다린다.
}

void StreamHealthMonitor::start(int intervalSeconds) {
    checkAll();
    m_timer.start(qMax(5, intervalSeconds) * 1000);
}

QString StreamHealthMonitor::signature(const QString& url, const QString& username, const QString& password) {
    return url + QLatin1Char('\n') + username + QLatin1Char('\n') + password;
}

bool StreamHealthMonitor::ownedElsewhere(const QString& id, bool subStream) const {
    if (!subStream && m_recorder && m_recorder->hasSession(id)) {
        return true;
    }
    return m_busy && m_busy(id, subStream);
}

void StreamHealthMonitor::checkCamera(const QString& id) {
    if (!m_timer.isActive() || !m_registry->contains(id)) {
        return;   // start() 전이거나 그사이 삭제된 카메라
    }
    const CameraInfo info = m_registry->getCamera(id);

    for (bool sub : {false, true}) {
        if (ownedElsewhere(id, sub)) {
            continue;
        }
        if (m_checker->isPending(id, sub)) {
            continue;   // 결과가 오면 접속 정보가 바뀌었는지 보고 필요하면 다시 확인한다.
        }
        const QString url = info.getRtspUrl(sub);
        m_inFlight.insert(flightKey(id, sub), signature(url, info.username, info.password));
        m_checker->check(id, sub, url, info.username, info.password);
    }
}

void StreamHealthMonitor::checkAll() {
    const QList<CameraInfo> cameras = m_registry->getAllCameras();
    for (const CameraInfo& camera : cameras) {
        checkCamera(camera.id);
    }
}

void StreamHealthMonitor::onStreamChecked(const QString& id, bool subStream, bool ok, const QString& error) {
    const QString probed = m_inFlight.take(flightKey(id, subStream));
    if (!m_registry->contains(id)) {
        return;   // 확인 중에 삭제된 카메라
    }
    if (ownedElsewhere(id, subStream)) {
        return;   // 확인하는 사이에 녹화나 라이브 세션이 붙었다. 그쪽 결과가 기준이다.
    }

    const CameraInfo info = m_registry->getCamera(id);
    if (probed != signature(info.getRtspUrl(subStream), info.username, info.password)) {
        checkCamera(id);   // 옛 주소나 계정으로 확인한 결과다. 버리고 지금 정보로 다시 확인한다.
        return;
    }

    // 상시 도는 프로세스라 매번 적으면 로그가 넘친다. 결과가 달라졌을 때만 남긴다.
    const StreamState before = subStream ? info.subStreamState : info.mainStreamState;
    const StreamState after = ok ? StreamState::Ok : StreamState::Failed;
    if (before != after) {
        const QString name = info.name.isEmpty() ? info.ip : info.name;
        const char* which = subStream ? "sub stream" : "main stream";
        if (ok) {
            qInfo().noquote() << QString("[%1] %2 reachable").arg(name, which);
        } else {
            qWarning().noquote() << QString("[%1] %2 unreachable: %3").arg(name, which, error);
        }
    }
    m_registry->setStreamState(id, subStream, after, ok ? QString() : error);
}
