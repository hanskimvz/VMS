#include "database.h"
#include <QSqlQuery>
#include <QSqlError>
#include <QDebug>
#include <QUuid>
#include <QDir>
#include <QFileInfo>

Database::Database() {
    m_connectionName = QUuid::createUuid().toString(QUuid::WithoutBraces);
}

Database::~Database() {
    close();
}

bool Database::open(const QString& dbPath) {
    QDir dir = QFileInfo(dbPath).absoluteDir();
    if (!dir.exists()) {
        dir.mkpath(".");
    }
    
    m_db = QSqlDatabase::addDatabase("QSQLITE", m_connectionName);
    m_db.setDatabaseName(dbPath);
    // VMS.exe 와 vms_engine.exe 가 같은 파일을 동시에 연다. 상대가 쓰는 중이면 바로 실패하지 않고 기다린다.
    m_db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=5000");

    if (!m_db.open()) {
        qWarning() << "Failed to open database:" << m_db.lastError().text();
        return false;
    }

    // WAL: 한 프로세스가 쓰는 동안에도 다른 프로세스가 읽을 수 있다.
    QSqlQuery pragma(m_db);
    if (!pragma.exec("PRAGMA journal_mode=WAL")) {
        qWarning() << "Failed to enable WAL:" << pragma.lastError().text();
    }
    pragma.exec("PRAGMA synchronous=NORMAL");

    return createTables();
}

void Database::close() {
    QString connectionName = m_connectionName;
    
    if (m_db.isOpen()) {
        m_db.close();
    }
    
    // Clear the member variable first to release the connection reference
    m_db = QSqlDatabase();
    
    // Now safe to remove the database connection
    if (!connectionName.isEmpty()) {
        QSqlDatabase::removeDatabase(connectionName);
    }
    
    m_connectionName.clear();
}

bool Database::isOpen() const {
    return m_db.isOpen();
}

bool Database::createTables() {
    QSqlQuery query(m_db);
    
    bool success = query.exec(
        "CREATE TABLE IF NOT EXISTS cameras ("
        "id TEXT PRIMARY KEY,"
        "name TEXT NOT NULL,"
        "model TEXT,"
        "serial_number TEXT,"
        "manufacturer TEXT,"
        "firmware_version TEXT,"
        "ip TEXT NOT NULL,"
        "port INTEGER DEFAULT 80,"
        "username TEXT,"
        "password TEXT,"
        "rtsp_url TEXT,"
        "rtsp_url_sub TEXT,"
        "onvif_path TEXT DEFAULT '/onvif/device_service',"
        "type INTEGER DEFAULT 0,"
        "recording INTEGER DEFAULT 0,"
        "created_at DATETIME DEFAULT CURRENT_TIMESTAMP"
        ")"
    );
    
    // Migration: add new columns if not exists (for existing databases)
    query.exec("ALTER TABLE cameras ADD COLUMN model TEXT");
    query.exec("ALTER TABLE cameras ADD COLUMN serial_number TEXT");
    query.exec("ALTER TABLE cameras ADD COLUMN manufacturer TEXT");
    query.exec("ALTER TABLE cameras ADD COLUMN firmware_version TEXT");
    
    if (!success) {
        qWarning() << "Failed to create cameras table:" << query.lastError().text();
        return false;
    }
    
    success = query.exec(
        "CREATE TABLE IF NOT EXISTS recordings ("
        "id TEXT PRIMARY KEY,"
        "camera_id TEXT NOT NULL,"
        "file_path TEXT NOT NULL,"
        "start_time DATETIME NOT NULL,"
        "end_time DATETIME,"
        "file_size INTEGER DEFAULT 0,"
        "has_audio INTEGER DEFAULT 0,"
        "FOREIGN KEY (camera_id) REFERENCES cameras(id)"
        ")"
    );
    
    if (!success) {
        qWarning() << "Failed to create recordings table:" << query.lastError().text();
        return false;
    }
    
    query.exec("CREATE INDEX IF NOT EXISTS idx_recordings_camera ON recordings(camera_id)");
    query.exec("CREATE INDEX IF NOT EXISTS idx_recordings_time ON recordings(start_time, end_time)");

    // 카메라가 보낸 이벤트(ONVIF 메타데이터). time 은 PC 수신 시각, device_time 은 카메라가 적은 시각.
    success = query.exec(
        "CREATE TABLE IF NOT EXISTS camera_events ("
        "id TEXT PRIMARY KEY,"
        "camera_id TEXT NOT NULL,"
        "time DATETIME NOT NULL,"
        "device_time DATETIME,"
        "topic TEXT NOT NULL,"
        "operation TEXT,"
        "source TEXT,"
        "data TEXT"
        ")"
    );

    if (!success) {
        qWarning() << "Failed to create camera_events table:" << query.lastError().text();
        return false;
    }

    query.exec("CREATE INDEX IF NOT EXISTS idx_camera_events_camera_time ON camera_events(camera_id, time)");

    // VMS 로그인 사용자. 비밀번호는 해시(user_account.cpp)만 저장한다.
    success = query.exec(
        "CREATE TABLE IF NOT EXISTS users ("
        "id TEXT PRIMARY KEY,"
        "username TEXT NOT NULL UNIQUE COLLATE NOCASE,"
        "display_name TEXT,"
        "role INTEGER DEFAULT 2,"
        "password_hash TEXT,"
        "enabled INTEGER DEFAULT 1,"
        "created_at DATETIME,"
        "last_login DATETIME"
        ")"
    );

    if (!success) {
        qWarning() << "Failed to create users table:" << query.lastError().text();
        return false;
    }

    return true;
}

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

qint64 Database::totalRecordingSize() {
    QSqlQuery query(m_db);
    if (query.exec("SELECT COALESCE(SUM(file_size), 0) FROM recordings WHERE end_time IS NOT NULL")
        && query.next()) {
        return query.value(0).toLongLong();
    }
    return 0;
}

int Database::recordingCount() {
    QSqlQuery query(m_db);
    if (query.exec("SELECT COUNT(*) FROM recordings WHERE end_time IS NOT NULL") && query.next()) {
        return query.value(0).toInt();
    }
    return 0;
}

QList<RecordingInfo> Database::getOldestRecordings(int limit, const QDateTime& before) {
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

static UserAccount userFromRow(const QSqlQuery& query) {
    UserAccount user;
    user.id = query.value("id").toString();
    user.username = query.value("username").toString();
    user.displayName = query.value("display_name").toString();
    user.role = static_cast<UserRole>(qBound(0, query.value("role").toInt(), 2));
    user.passwordHash = query.value("password_hash").toString();
    user.enabled = query.value("enabled").toBool();
    user.createdAt = query.value("created_at").toDateTime();
    user.lastLogin = query.value("last_login").toDateTime();
    return user;
}

bool Database::saveUser(const UserAccount& user) {
    QSqlQuery query(m_db);
    // id 가 같을 때만 덮어쓴다. INSERT OR REPLACE 를 쓰면 이름이 겹치는 "다른" 사용자를 지워 버린다.
    // 이름이 겹치면 UNIQUE 위반으로 실패한다.
    query.prepare(
        "INSERT INTO users "
        "(id, username, display_name, role, password_hash, enabled, created_at, last_login) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?) "
        "ON CONFLICT(id) DO UPDATE SET "
        "username = excluded.username, display_name = excluded.display_name, role = excluded.role, "
        "password_hash = excluded.password_hash, enabled = excluded.enabled, last_login = excluded.last_login"
    );
    query.addBindValue(user.id);
    query.addBindValue(user.username);
    query.addBindValue(user.displayName);
    query.addBindValue(static_cast<int>(user.role));
    query.addBindValue(user.passwordHash);
    query.addBindValue(user.enabled ? 1 : 0);
    query.addBindValue(user.createdAt);
    query.addBindValue(user.lastLogin);

    if (!query.exec()) {
        qWarning() << "Failed to save user:" << query.lastError().text();
        return false;
    }
    return true;
}

bool Database::removeUser(const QString& id) {
    QSqlQuery query(m_db);
    query.prepare("DELETE FROM users WHERE id = ?");
    query.addBindValue(id);
    return query.exec();
}

QList<UserAccount> Database::loadUsers() {
    QList<UserAccount> users;
    QSqlQuery query(m_db);
    if (query.exec("SELECT * FROM users ORDER BY username")) {
        while (query.next()) {
            users.append(userFromRow(query));
        }
    }
    return users;
}

UserAccount Database::loadUserByName(const QString& username) {
    QSqlQuery query(m_db);
    query.prepare("SELECT * FROM users WHERE username = ?");   // 열이 COLLATE NOCASE 라 대소문자를 가리지 않는다
    query.addBindValue(username);
    if (query.exec() && query.next()) {
        return userFromRow(query);
    }
    return UserAccount();
}

bool Database::saveCamera(const CameraInfo& camera) {
    QSqlQuery query(m_db);
    
    query.prepare(
        "INSERT OR REPLACE INTO cameras "
        "(id, name, model, serial_number, manufacturer, firmware_version, ip, port, username, password, rtsp_url, rtsp_url_sub, onvif_path, type, recording) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"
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
    query.addBindValue(camera.recording ? 1 : 0);
    
    if (!query.exec()) {
        qWarning() << "Failed to save camera:" << query.lastError().text();
        return false;
    }
    
    return true;
}

bool Database::removeCamera(const QString& id) {
    QSqlQuery query(m_db);
    query.prepare("DELETE FROM cameras WHERE id = ?");
    query.addBindValue(id);
    
    return query.exec();
}

QList<CameraInfo> Database::loadCameras() {
    QList<CameraInfo> cameras;
    
    QSqlQuery query(m_db);
    query.exec("SELECT * FROM cameras");
    
    while (query.next()) {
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
        camera.recording = query.value("recording").toBool();
        
        cameras.append(camera);
    }
    
    return cameras;
}

CameraInfo Database::loadCamera(const QString& id) {
    QSqlQuery query(m_db);
    query.prepare("SELECT * FROM cameras WHERE id = ?");
    query.addBindValue(id);
    
    if (query.exec() && query.next()) {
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
        camera.recording = query.value("recording").toBool();
        
        return camera;
    }
    
    return CameraInfo();
}

bool Database::saveRecording(const RecordingInfo& recording) {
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

bool Database::removeRecording(const QString& id) {
    QSqlQuery query(m_db);
    query.prepare("DELETE FROM recordings WHERE id = ?");
    query.addBindValue(id);
    
    return query.exec();
}

QList<RecordingInfo> Database::searchRecordings(const QString& cameraId,
                                                  const QDateTime& startTime,
                                                  const QDateTime& endTime) {
    QList<RecordingInfo> recordings;
    
    QSqlQuery query(m_db);
    query.prepare(
        "SELECT * FROM recordings "
        "WHERE camera_id = ? AND start_time >= ? AND end_time <= ? "
        "ORDER BY start_time"
    );
    query.addBindValue(cameraId);
    query.addBindValue(startTime);
    query.addBindValue(endTime);
    
    if (query.exec()) {
        while (query.next()) {
            RecordingInfo rec;
            rec.id = query.value("id").toString();
            rec.cameraId = query.value("camera_id").toString();
            rec.filePath = query.value("file_path").toString();
            rec.startTime = query.value("start_time").toDateTime();
            rec.endTime = query.value("end_time").toDateTime();
            rec.fileSize = query.value("file_size").toLongLong();
            rec.hasAudio = query.value("has_audio").toBool();
            
            recordings.append(rec);
        }
    }
    
    return recordings;
}

QList<RecordingInfo> Database::getRecordingsForCamera(const QString& cameraId) {
    QList<RecordingInfo> recordings;
    
    QSqlQuery query(m_db);
    query.prepare("SELECT * FROM recordings WHERE camera_id = ? ORDER BY start_time DESC");
    query.addBindValue(cameraId);
    
    if (query.exec()) {
        while (query.next()) {
            RecordingInfo rec;
            rec.id = query.value("id").toString();
            rec.cameraId = query.value("camera_id").toString();
            rec.filePath = query.value("file_path").toString();
            rec.startTime = query.value("start_time").toDateTime();
            rec.endTime = query.value("end_time").toDateTime();
            rec.fileSize = query.value("file_size").toLongLong();
            rec.hasAudio = query.value("has_audio").toBool();
            
            recordings.append(rec);
        }
    }
    
    return recordings;
}

bool Database::saveCameraEvent(const CameraEvent& event) {
    QSqlQuery query(m_db);

    query.prepare(
        "INSERT OR REPLACE INTO camera_events "
        "(id, camera_id, time, device_time, topic, operation, source, data) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?)"
    );

    query.addBindValue(event.id);
    query.addBindValue(event.cameraId);
    query.addBindValue(event.time);
    query.addBindValue(event.deviceTime);
    query.addBindValue(event.topic);
    query.addBindValue(event.operation);
    query.addBindValue(event.source);
    query.addBindValue(event.data);

    if (!query.exec()) {
        qWarning() << "Failed to save camera event:" << query.lastError().text();
        return false;
    }
    return true;
}

QList<CameraEvent> Database::searchCameraEvents(const QString& cameraId,
                                                 const QDateTime& startTime,
                                                 const QDateTime& endTime) {
    QList<CameraEvent> events;

    QSqlQuery query(m_db);
    query.prepare(
        "SELECT * FROM camera_events "
        "WHERE camera_id = ? AND time >= ? AND time <= ? "
        "ORDER BY time"
    );
    query.addBindValue(cameraId);
    query.addBindValue(startTime);
    query.addBindValue(endTime);

    if (query.exec()) {
        while (query.next()) {
            CameraEvent ev;
            ev.id = query.value("id").toString();
            ev.cameraId = query.value("camera_id").toString();
            ev.time = query.value("time").toDateTime();
            ev.deviceTime = query.value("device_time").toDateTime();
            ev.topic = query.value("topic").toString();
            ev.operation = query.value("operation").toString();
            ev.source = query.value("source").toString();
            ev.data = query.value("data").toString();
            events.append(ev);
        }
    }

    return events;
}

QList<RecordingInfo> Database::getUnfinishedRecordings() {
    QList<RecordingInfo> recordings;

    QSqlQuery query(m_db);
    if (query.exec("SELECT * FROM recordings WHERE end_time IS NULL")) {
        while (query.next()) {
            RecordingInfo rec;
            rec.id = query.value("id").toString();
            rec.cameraId = query.value("camera_id").toString();
            rec.filePath = query.value("file_path").toString();
            rec.startTime = query.value("start_time").toDateTime();
            rec.fileSize = query.value("file_size").toLongLong();
            rec.hasAudio = query.value("has_audio").toBool();
            recordings.append(rec);
        }
    }

    return recordings;
}
