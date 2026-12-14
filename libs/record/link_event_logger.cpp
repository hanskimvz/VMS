#include "link_event_logger.h"

#include <QDateTime>
#include <QDebug>
#include <QTimeZone>

#include "database.h"
#include "device_registry.h"

LinkEventLogger::LinkEventLogger(DeviceRegistry* registry, QObject* parent)
    : QObject(parent)
    , m_registry(registry)
{
    connect(m_registry, &DeviceRegistry::cameraStatusChanged, this, [this](const QString& id) { onStatusChanged(id); });
    connect(m_registry, &DeviceRegistry::cameraRemoved, this, [this](const QString& id) { m_known.remove(id); });
}

void LinkEventLogger::onStatusChanged(const QString& cameraId) {
    const CameraInfo camera = m_registry->getCamera(cameraId);
    if (camera.id.isEmpty() || camera.mainStreamState == StreamState::Unknown) {
        return;
    }
    const bool connected = (camera.mainStreamState == StreamState::Ok);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const auto known = m_known.constFind(cameraId);
    const bool first = (known == m_known.constEnd());
    if (!first && known->connected == connected) {
        return;   // 같은 상태가 다시 왔다 (5초마다의 재시도 실패, 사유만 바뀐 것)
    }
    const qint64 downSeconds = (!first && connected) ? qMax<qint64>(0, (now - known->sinceMs) / 1000) : 0;
    m_known.insert(cameraId, Known{connected, connected ? 0 : now});
    if (first && connected) {
        return;   // 엔진을 켜고 처음 붙은 것
    }

    CameraEvent event;
    event.cameraId = cameraId;
    event.time = QDateTime::fromMSecsSinceEpoch(now, QTimeZone::UTC);
    event.topic = connected ? QStringLiteral("sys:Camera/Connected") : QStringLiteral("sys:Camera/Disconnected");
    event.data = connected ? QString("Reconnected after %1 s").arg(downSeconds) : camera.mainStreamError.simplified().left(300);
    if (m_registry->database()->events()->saveCameraEvent(&event)) {
        ++m_stored;
        emit cameraEventStored(event);
    }
}
