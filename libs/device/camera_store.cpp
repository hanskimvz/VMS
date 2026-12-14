#include "camera_store.h"
#include <QSqlQuery>
#include <QSqlError>
#include <QDebug>

static CameraInfo cameraFromRow(const QSqlQuery& query) {
    CameraInfo camera;
    camera.id = query.value("id").toString();
    camera.name = query.value("name").toString();
    camera.model = query.value("model").toString();
    camera.serialNumber = query.value("serial_number").toString();
    camera.manufacturer = query.value("manufacturer").toString();
    camera.firmwareVersion = query.value("firmware_version").toString();
    camera.ip = query.value("ip").toString();
    camera.port = query.value("port").toInt();
    camera.username = query.value("username").toString();
    camera.password = query.value("password").toString();
    camera.rtspUrl = query.value("rtsp_url").toString();
    camera.rtspUrlSub = query.value("rtsp_url_sub").toString();
    camera.onvifPath = query.value("onvif_path").toString();
    camera.type = static_cast<CameraType>(query.value("type").toInt());
    camera.recording = false;   // 실행 중의 상태다. cameras.recording 열은 쓰지 않는다 (처음 스키마에 있어 남아 있다)
    camera.recordEnabled = query.value("record").toBool();
    camera.recordSchedule = query.value("record_schedule").toString();
    camera.analysisEnabled = query.value("analysis").toBool();
    camera.captureIntervalSeconds = query.value("capture_interval").toInt();
    camera.group = query.value("group_name").toString();
    return camera;
}

bool CameraStore::saveCamera(const CameraInfo& camera) {
    QSqlQuery query(m_db);
    
    query.prepare(
        "INSERT OR REPLACE INTO cameras "
        "(id, name, model, serial_number, manufacturer, firmware_version, ip, port, username, password, rtsp_url, rtsp_url_sub, onvif_path, type, recording, analysis, capture_interval, record, record_schedule, group_name) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"
    );
    
    query.addBindValue(camera.id);
    query.addBindValue(camera.name);
    query.addBindValue(camera.model);
    query.addBindValue(camera.serialNumber);
    query.addBindValue(camera.manufacturer);
    query.addBindValue(camera.firmwareVersion);
    query.addBindValue(camera.ip);
    query.addBindValue(camera.port);
    query.addBindValue(camera.username);
    query.addBindValue(camera.password);
    query.addBindValue(camera.rtspUrl);
    query.addBindValue(camera.rtspUrlSub);
    query.addBindValue(camera.onvifPath);
    query.addBindValue(static_cast<int>(camera.type));
    query.addBindValue(0);      // cameras.recording: 쓰지 않는 열
    query.addBindValue(camera.analysisEnabled ? 1 : 0);
    query.addBindValue(camera.captureIntervalSeconds);
    query.addBindValue(camera.recordEnabled ? 1 : 0);
    // 빈 글자를 그대로 넘기면 NULL 로 묶여 NOT NULL 에 걸린다.
    query.addBindValue(camera.recordSchedule.isEmpty() ? QString("") : camera.recordSchedule);
    query.addBindValue(camera.group.isEmpty() ? QString("") : camera.group);
    
    if (!query.exec()) {
        qWarning() << "Failed to save camera:" << query.lastError().text();
        return false;
    }
    
    return true;
}

bool CameraStore::removeCamera(const QString& id) {
    QSqlQuery query(m_db);
    query.prepare("DELETE FROM cameras WHERE id = ?");
    query.addBindValue(id);
    
    return query.exec();
}
QList<CameraInfo> CameraStore::loadCameras() {
    QList<CameraInfo> cameras;

    QSqlQuery query(m_db);
    query.exec("SELECT * FROM cameras");
    while (query.next()) {
        cameras.append(cameraFromRow(query));
    }
    return cameras;
}

CameraInfo CameraStore::loadCamera(const QString& id) {
    QSqlQuery query(m_db);
    query.prepare("SELECT * FROM cameras WHERE id = ?");
    query.addBindValue(id);
    if (query.exec() && query.next()) {
        return cameraFromRow(query);
    }
    return CameraInfo();
}
