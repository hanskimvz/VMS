#include "recording_store.h"
#include <QSqlQuery>
#include <QSqlError>
#include <QDebug>

static RecordingInfo recordingFromRow(const QSqlQuery& query) {
    RecordingInfo rec;
    rec.id = query.value("id").toString();
    rec.cameraId = query.value("camera_id").toString();
    rec.filePath = query.value("file_path").toString();
    rec.startTime = query.value("start_time").toDateTime();
    rec.endTime = query.value("end_time").toDateTime();
    rec.fileSize = query.value("file_size").toLongLong();
    rec.hasAudio = query.value("has_audio").toBool();
    return rec;
}

qint64 RecordingStore::totalRecordingSize() {
    QSqlQuery query(m_db);
    if (query.exec("SELECT COALESCE(SUM(file_size), 0) FROM recordings WHERE end_time IS NOT NULL")
        && query.next()) {
        return query.value(0).toLongLong();
    }
    return 0;
}

int RecordingStore::recordingCount() {
    QSqlQuery query(m_db);
    if (query.exec("SELECT COUNT(*) FROM recordings WHERE end_time IS NOT NULL") && query.next()) {
        return query.value(0).toInt();
    }
    return 0;
}

QList<RecordingInfo> RecordingStore::getOldestRecordings(int limit, const QDateTime& before) {
    QList<RecordingInfo> recordings;

    QSqlQuery query(m_db);
    if (before.isValid()) {
        query.prepare("SELECT * FROM recordings WHERE end_time IS NOT NULL AND start_time < ? "
                      "ORDER BY start_time LIMIT ?");
        query.addBindValue(before);
    } else {
        query.prepare("SELECT * FROM recordings WHERE end_time IS NOT NULL ORDER BY start_time LIMIT ?");
    }
    query.addBindValue(limit);

    if (query.exec()) {
        while (query.next()) {
            recordings.append(recordingFromRow(query));
        }
    } else {
        qWarning() << "Failed to list oldest recordings:" << query.lastError().text();
    }
    return recordings;
}
QDateTime RecordingStore::oldestRecordingStart() {
    QSqlQuery query(m_db);
    if (query.exec("SELECT start_time FROM recordings ORDER BY start_time LIMIT 1") && query.next()) {
        return query.value(0).toDateTime();
    }
    return QDateTime();
}

bool RecordingStore::saveRecording(const RecordingInfo& recording) {
    QSqlQuery query(m_db);
    
    query.prepare(
        "INSERT OR REPLACE INTO recordings "
        "(id, camera_id, file_path, start_time, end_time, file_size, has_audio) "
        "VALUES (?, ?, ?, ?, ?, ?, ?)"
    );
    
    query.addBindValue(recording.id);
    query.addBindValue(recording.cameraId);
    query.addBindValue(recording.filePath);
    query.addBindValue(recording.startTime);
    query.addBindValue(recording.endTime);
    query.addBindValue(recording.fileSize);
    query.addBindValue(recording.hasAudio ? 1 : 0);
    
    return query.exec();
}

RecordingInfo RecordingStore::getRecording(const QString& id) {
    QSqlQuery query(m_db);
    query.prepare("SELECT * FROM recordings WHERE id = ?");
    query.addBindValue(id);
    if (query.exec() && query.next()) {
        return recordingFromRow(query);
    }
    return RecordingInfo();
}

QList<RecordingInfo> RecordingStore::nextRecordings(const QString& cameraId, const QDateTime& from, int limit) {
    QList<RecordingInfo> recordings;

    QSqlQuery query(m_db);
    query.prepare(
        "SELECT * FROM recordings "
        "WHERE camera_id = ? AND (end_time IS NULL OR end_time > ?) "
        "ORDER BY start_time LIMIT ?"
    );
    query.addBindValue(cameraId);
    query.addBindValue(from);
    query.addBindValue(limit);

    if (query.exec()) {
        while (query.next()) {
            recordings.append(recordingFromRow(query));
        }
    }
    return recordings;
}

bool RecordingStore::removeRecording(const QString& id) {
    QSqlQuery query(m_db);
    query.prepare("DELETE FROM recordings WHERE id = ?");
    query.addBindValue(id);
    
    return query.exec();
}

QList<RecordingInfo> RecordingStore::searchRecordings(const QString& cameraId,
                                                  const QDateTime& startTime,
                                                  const QDateTime& endTime) {
    QList<RecordingInfo> recordings;
    
    QSqlQuery query(m_db);
    query.prepare(
        "SELECT * FROM recordings "
        // 구간과 겹치는 세그먼트 전부. 녹화 중(end_time 이 NULL)인 것도 포함한다.
        "WHERE camera_id = ? AND start_time < ? AND (end_time IS NULL OR end_time > ?) "
        "ORDER BY start_time"
    );
    query.addBindValue(cameraId);
    query.addBindValue(endTime);
    query.addBindValue(startTime);
    
    if (query.exec()) {
        while (query.next()) {
            recordings.append(recordingFromRow(query));
        }
    }
    
    return recordings;
}

QList<RecordingInfo> RecordingStore::getRecordingsForCamera(const QString& cameraId) {
    QList<RecordingInfo> recordings;
    
    QSqlQuery query(m_db);
    query.prepare("SELECT * FROM recordings WHERE camera_id = ? ORDER BY start_time DESC");
    query.addBindValue(cameraId);
    
    if (query.exec()) {
        while (query.next()) {
            recordings.append(recordingFromRow(query));
        }
    }
    
    return recordings;
}
QList<RecordingInfo> RecordingStore::getUnfinishedRecordings() {
    QList<RecordingInfo> recordings;

    QSqlQuery query(m_db);
    if (query.exec("SELECT * FROM recordings WHERE end_time IS NULL")) {
        while (query.next()) {
            recordings.append(recordingFromRow(query));
        }
    }

    return recordings;
}
