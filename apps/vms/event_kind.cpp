#include "event_kind.h"

#include <QObject>

namespace EventKind {

QString name(const QString& topic) {
    if (topic.startsWith("user:Bookmark")) {
        return QObject::tr("event_log_view.kind_bookmark");
    }
    if (topic.startsWith("ai:Analysis/Anomaly")) {
        return QObject::tr("event_log_view.kind_anomaly");
    }
    if (topic.startsWith("ai:Analysis/Event/")) {
        return QObject::tr("event_log_view.ai_event_name").arg(topic.section('/', -1));
    }
    if (topic == "sys:Camera/Disconnected") {
        return QObject::tr("event_log_view.kind_disconnected");
    }
    if (topic == "sys:Camera/Connected") {
        return QObject::tr("event_log_view.kind_connected");
    }
    if (topic == "sys:Recording/Failed") {
        return QObject::tr("event_log_view.kind_recording_failed");
    }
    if (topic == "sys:Recording/Resumed") {
        return QObject::tr("event_log_view.kind_recording_resumed");
    }
    if (topic == "sys:Storage/Full") {
        return QObject::tr("event_log_view.kind_storage_full");
    }
    if (topic == "sys:Storage/Recovered") {
        return QObject::tr("event_log_view.kind_storage_recovered");
    }
    const QString last = topic.section('/', -1);
    return last.isEmpty() ? topic : last;
}

QColor color(const QString& topic) {
    if (topic.startsWith("user:")) {
        return QColor(255, 210, 70);
    }
    if (topic.startsWith("ai:Analysis/Anomaly")) {
        return QColor(255, 90, 70);
    }
    if (topic.startsWith("ai:")) {
        return QColor(255, 160, 60);
    }
    if (topic == "sys:Camera/Connected" || topic == "sys:Storage/Recovered" || topic == "sys:Recording/Resumed") {
        return QColor(110, 205, 110);
    }
    if (topic.startsWith("sys:")) {
        return QColor(195, 140, 255);
    }
    return QColor(110, 190, 240);
}

} // namespace EventKind
