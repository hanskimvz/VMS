#include "event_store.h"
#include <QSqlQuery>
#include <QSqlError>
#include <QDebug>
#include <QTimeZone>
#include <QVariant>

bool EventStore::saveCameraEvent(CameraEvent* event) {
    QSqlQuery query(m_db);

    query.prepare(
        "INSERT INTO camera_events "
        "(camera_id, time_ms, device_time_ms, topic, operation, source, data) "
        "VALUES (?, ?, ?, ?, ?, ?, ?)"
    );

    query.addBindValue(event->cameraId);
    query.addBindValue(event->time.toMSecsSinceEpoch());
    query.addBindValue(event->deviceTime.isValid() ? QVariant(event->deviceTime.toMSecsSinceEpoch()) : QVariant());
    query.addBindValue(event->topic);
    query.addBindValue(event->operation);
    query.addBindValue(event->source);
    query.addBindValue(event->data);

    if (!query.exec()) {
        qWarning() << "Failed to save camera event:" << query.lastError().text();
        return false;
    }
    event->id = QString::number(query.lastInsertId().toLongLong());
    return true;
}

int EventStore::removeUserEvent(qint64 id) {
    QSqlQuery query(m_db);
    query.prepare("DELETE FROM camera_events WHERE id = ? AND substr(topic, 1, 5) = 'user:'");
    query.addBindValue(id);
    if (!query.exec()) {
        qWarning() << "Failed to remove a user event:" << query.lastError().text();
        return -1;
    }
    return query.numRowsAffected();
}

int EventStore::removeEventsBefore(const QDateTime& before, bool aiEvents, int limit) {
    QSqlQuery query(m_db);
    // 시각만으로 고르는 색인은 없다(색인은 camera_id, time_ms). 한 시간에 한 번 도는 정리라 표를 훑어도 된다.
    query.prepare(QString("DELETE FROM camera_events WHERE id IN ("
                          "SELECT id FROM camera_events WHERE time_ms < ? AND substr(topic, 1, 3) %1 'ai:' LIMIT ?)")
                      .arg(aiEvents ? "=" : "<>"));
    query.addBindValue(before.toMSecsSinceEpoch());
    query.addBindValue(limit);
    if (!query.exec()) {
        qWarning() << "Failed to remove old camera events:" << query.lastError().text();
        return -1;
    }
    return query.numRowsAffected();
}

int EventStore::eventCount() {
    QSqlQuery query(m_db);
    return query.exec("SELECT COUNT(*) FROM camera_events") && query.next() ? query.value(0).toInt() : 0;
}

namespace {
// SELECT id, camera_id, time_ms, device_time_ms, topic, operation, source, data 의 한 줄
CameraEvent readEvent(const QSqlQuery& query) {
    CameraEvent ev;
    ev.id = QString::number(query.value(0).toLongLong());
    ev.cameraId = query.value(1).toString();
    ev.time = QDateTime::fromMSecsSinceEpoch(query.value(2).toLongLong(), QTimeZone::UTC);
    if (!query.value(3).isNull()) {
        ev.deviceTime = QDateTime::fromMSecsSinceEpoch(query.value(3).toLongLong(), QTimeZone::UTC);
    }
    ev.topic = query.value(4).toString();
    ev.operation = query.value(5).toString();
    ev.source = query.value(6).toString();
    ev.data = query.value(7).toString();
    return ev;
}
} // namespace

QList<CameraEvent> EventStore::recentEvents(const QString& topicPrefix, const QDateTime& startTime,
                                            const QDateTime& endTime, int limit) {
    QList<CameraEvent> events;
    QSqlQuery query(m_db);
    // LIKE 는 영문 대소문자를 가리지 않고 %, _ 를 따로 읽으므로 앞부분은 substr 로 비교한다.
    query.prepare(
        "SELECT id, camera_id, time_ms, device_time_ms, topic, operation, source, data FROM camera_events "
        "WHERE time_ms >= ? AND time_ms <= ? AND substr(topic, 1, ?) = ? "
        "ORDER BY time_ms DESC, id DESC LIMIT ?"
    );
    query.setForwardOnly(true);
    query.addBindValue(startTime.toMSecsSinceEpoch());
    query.addBindValue(endTime.toMSecsSinceEpoch());
    query.addBindValue(topicPrefix.size());
    // 빈 글자를 그대로 넘기면 NULL 로 묶여 아무것도 맞지 않는다.
    query.addBindValue(topicPrefix.isEmpty() ? QString("") : topicPrefix);
    query.addBindValue(limit);
    if (!query.exec()) {
        qWarning() << "Failed to read recent camera events:" << query.lastError().text();
        return events;
    }
    while (query.next()) {
        events.append(readEvent(query));
    }
    return events;
}

QList<CameraEvent> EventStore::searchCameraEvents(const QString& cameraId,
                                                 const QDateTime& startTime,
                                                 const QDateTime& endTime) {
    QList<CameraEvent> events;

    QSqlQuery query(m_db);
    query.prepare(
        "SELECT id, camera_id, time_ms, device_time_ms, topic, operation, source, data FROM camera_events "
        "WHERE camera_id = ? AND time_ms >= ? AND time_ms <= ? "
        "ORDER BY time_ms, id"
    );
    query.setForwardOnly(true);
    query.addBindValue(cameraId);
    query.addBindValue(startTime.toMSecsSinceEpoch());
    query.addBindValue(endTime.toMSecsSinceEpoch());

    if (query.exec()) {
        while (query.next()) {
            events.append(readEvent(query));
        }
    }

    return events;
}
