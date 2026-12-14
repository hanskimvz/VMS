#include "database.h"
#include <QSqlQuery>
#include <QSqlError>
#include <QDebug>
#include <QUuid>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QVariant>

namespace {

// 파일마다 따로 센다. 0 → 1 은 표 만들기(+ 예전 단일 파일에서 복사), 그 뒤는 단계별로 올린다.
constexpr int kConfigVersion = 6;     // 2: cameras.analysis (카메라별 AI 분석 켜기)  3: cameras.capture_interval (카메라별 캡처 간격)
                                      // 4: cameras.record (카메라별 녹화 켜기)  5: cameras.record_schedule (주간 녹화 일정)
                                      // 6: cameras.group_name (카메라 트리의 그룹)
constexpr int kAnalysisVersion = 3;   // 2: objects 표, 3: captures_fts (키워드 검색)
constexpr int kIndexVersion = 2;   // 2: camera_events 의 정수 키, UTC 밀리초 시각

bool createConfigTables(QSqlDatabase& db) {
    QSqlQuery query(db);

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
    if (!success) {
        qWarning() << "Failed to create cameras table:" << query.lastError().text();
        return false;
    }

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

// 버전 1 의 모양이다. 지금의 camera_events 는 migrateIndex 가 만든다.
bool createIndexTables(QSqlDatabase& db) {
    QSqlQuery query(db);

    // camera_id 는 config.db 의 cameras.id 다. 파일이 달라 외래 키로 묶지 않는다.
    bool success = query.exec(
        "CREATE TABLE IF NOT EXISTS recordings ("
        "id TEXT PRIMARY KEY,"
        "camera_id TEXT NOT NULL,"
        "file_path TEXT NOT NULL,"
        "start_time DATETIME NOT NULL,"
        "end_time DATETIME,"
        "file_size INTEGER DEFAULT 0,"
        "has_audio INTEGER DEFAULT 0"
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
    return true;
}

// analysis.db 버전 1. 분석 결과 열은 Analyzer 연동 때 채운다(doc/intelligent-vms-concept.md 6.2절).
// 예전 단일 파일에는 없던 표라서 복사할 것이 없다.
bool createAnalysisTables(QSqlDatabase& db) {
    QSqlQuery query(db);
    const bool success = query.exec(
        "CREATE TABLE IF NOT EXISTS captures ("
        "id INTEGER PRIMARY KEY,"
        "camera_id TEXT NOT NULL,"
        "ts_ms INTEGER NOT NULL,"
        "frame_w INTEGER NOT NULL,"
        "frame_h INTEGER NOT NULL,"
        "source TEXT,"
        "image_path TEXT,"
        "thumb_path TEXT NOT NULL,"
        "status TEXT NOT NULL DEFAULT 'queued',"
        "summary TEXT,"
        "location_type TEXT,"
        "lighting TEXT,"
        "crowd_level TEXT,"
        "anomaly INTEGER DEFAULT 0,"
        "json TEXT,"
        "schema_version INTEGER,"
        "model TEXT,"
        "prompt_version TEXT,"
        "latency_ms INTEGER"
        ")");
    if (!success) {
        qWarning() << "Failed to create captures table:" << query.lastError().text();
        return false;
    }
    query.exec("CREATE INDEX IF NOT EXISTS idx_captures_camera_time ON captures(camera_id, ts_ms)");
    query.exec("CREATE INDEX IF NOT EXISTS idx_captures_time ON captures(ts_ms)");
    return true;
}

int userVersion(QSqlDatabase& db) {
    QSqlQuery query(db);
    return query.exec("PRAGMA user_version") && query.next() ? query.value(0).toInt() : 0;
}

QStringList columnsOf(QSqlDatabase& db, const QString& schema, const QString& table) {
    QStringList columns;
    QSqlQuery query(db);
    if (query.exec(QString("PRAGMA %1.table_info(%2)").arg(schema, table))) {
        while (query.next()) {
            columns << query.value(1).toString();
        }
    }
    return columns;
}

// 예전 단일 파일(legacyPath)의 표들을 db 로 복사한다. 한 트랜잭션이라 전부 되거나 하나도 안 된다.
// 예전 파일의 행은 고치지 않는다. 두 쪽에 모두 있는 열만 옮긴다(아주 오래된 파일에는 없는 열이 있다).
bool copyFromLegacy(QSqlDatabase& db, const QString& legacyPath, const QStringList& tables, int version, QString* error) {
    QSqlQuery query(db);
    query.prepare("ATTACH DATABASE ? AS legacy");
    query.addBindValue(QDir::toNativeSeparators(legacyPath));
    if (!query.exec()) {
        *error = "cannot open the old database: " + query.lastError().text();
        return false;
    }

    bool ok = db.transaction();
    if (!ok) {
        *error = "cannot start a transaction: " + db.lastError().text();
    }
    QStringList summary;
    for (const QString& table : tables) {
        if (!ok) {
            break;
        }
        const QStringList oldColumns = columnsOf(db, "legacy", table);
        if (oldColumns.isEmpty()) {
            summary << QString("%1: not in the old file").arg(table);
            continue;
        }
        QStringList columns;
        for (const QString& column : columnsOf(db, "main", table)) {
            if (oldColumns.contains(column)) {
                columns << column;
            }
        }
        const QString list = columns.join(", ");
        ok = query.exec(QString("DELETE FROM main.%1").arg(table))
          && query.exec(QString("INSERT INTO main.%1 (%2) SELECT %2 FROM legacy.%1").arg(table, list));
        if (!ok) {
            *error = QString("cannot copy table %1: %2").arg(table, query.lastError().text());
            break;
        }
        summary << QString("%1: %2 row(s)").arg(table).arg(query.numRowsAffected());
    }
    if (ok) {
        ok = query.exec(QString("PRAGMA user_version = %1").arg(version)) && db.commit();
        if (!ok) {
            *error = "cannot finish the copy: " + db.lastError().text();
        }
    }
    if (!ok) {
        db.rollback();
    }
    query.finish();
    QSqlQuery detach(db);
    detach.exec("DETACH DATABASE legacy");
    if (ok) {
        qInfo().noquote() << "Database: copied from" << QDir::toNativeSeparators(legacyPath) << "-" << summary.join(", ");
    }
    return ok;
}

// index.db 1 → 2: camera_events 를 정수 키(INTEGER PRIMARY KEY)와 UTC 밀리초 정수 시각으로 다시 만든다.
// 행은 시각 순으로 옮기므로 새 id 도 시각 순이다. 한 트랜잭션이라 실패하면 버전 1 그대로 남는다.
bool migrateIndexTo2(QSqlDatabase& db, QString* error) {
    if (!db.transaction()) {
        *error = "cannot start a transaction: " + db.lastError().text();
        return false;
    }
    QSqlQuery query(db);
    bool ok = query.exec("DROP TABLE IF EXISTS camera_events_v2")
           && query.exec(
        "CREATE TABLE camera_events_v2 ("
        "id INTEGER PRIMARY KEY,"
        "camera_id TEXT NOT NULL,"
        "time_ms INTEGER NOT NULL,"
        "device_time_ms INTEGER,"
        "topic TEXT NOT NULL,"
        "operation TEXT,"
        "source TEXT,"
        "data TEXT"
        ")");
    int rows = 0;
    if (ok) {
        // 예전 시각은 Qt 가 쓴 ISO 문자열이다. 읽던 방식 그대로(QVariant → QDateTime) 읽어서 바꾼다.
        QSqlQuery select(db);
        select.setForwardOnly(true);
        QSqlQuery insert(db);
        insert.prepare("INSERT INTO camera_events_v2 "
                       "(camera_id, time_ms, device_time_ms, topic, operation, source, data) "
                       "VALUES (?, ?, ?, ?, ?, ?, ?)");
        ok = select.exec("SELECT camera_id, time, device_time, topic, operation, source, data "
                         "FROM camera_events ORDER BY time, rowid");
        while (ok && select.next()) {
            const QDateTime time = select.value(1).toDateTime();
            const QDateTime deviceTime = select.value(2).toDateTime();
            if (!time.isValid()) {
                continue;   // 시각을 읽을 수 없는 행은 예전에도 조회되지 않았다
            }
            insert.addBindValue(select.value(0));
            insert.addBindValue(time.toMSecsSinceEpoch());
            insert.addBindValue(deviceTime.isValid() ? QVariant(deviceTime.toMSecsSinceEpoch()) : QVariant());
            insert.addBindValue(select.value(3));
            insert.addBindValue(select.value(4));
            insert.addBindValue(select.value(5));
            insert.addBindValue(select.value(6));
            ok = insert.exec();
            if (!ok) {
                *error = insert.lastError().text();
            }
            ++rows;
        }
        if (!ok && error->isEmpty()) {
            *error = select.lastError().text();
        }
        select.finish();   // 읽는 중인 표는 지울 수 없다
    }
    ok = ok
      && query.exec("DROP TABLE camera_events")
      && query.exec("ALTER TABLE camera_events_v2 RENAME TO camera_events")
      && query.exec("CREATE INDEX idx_camera_events_camera_time ON camera_events(camera_id, time_ms)")
      && query.exec("PRAGMA user_version = 2");
    if (!ok && error->isEmpty()) {
        *error = query.lastError().text();
    }
    query.finish();
    if (ok && !db.commit()) {
        ok = false;
        *error = "cannot commit: " + db.lastError().text();
    }
    if (!ok) {
        db.rollback();
        return false;
    }
    qInfo().noquote() << QString("Database: index schema 1 -> 2 (camera_events: %1 row(s) converted)").arg(rows);
    return true;
}

// analysis.db 1 → 2: 분석 결과의 객체를 SQL 로 거를 수 있게 펼친 objects 표 (concept 6.2절).
// TODO(search): 벡터 검색(sqlite-vec captures_vec)의 표는 임베딩이 생길 때 다음 버전으로 추가한다.
// 임베딩 차원은 Analyzer 의 /v1/embed 모델에 달려 있어 지금 정하지 않는다.
bool migrateAnalysisTo2(QSqlDatabase& db, QString* error) {
    if (!db.transaction()) {
        *error = "cannot start a transaction: " + db.lastError().text();
        return false;
    }
    QSqlQuery query(db);
    const bool ok = query.exec(
        "CREATE TABLE IF NOT EXISTS objects ("
        "id INTEGER PRIMARY KEY,"
        "capture_id INTEGER NOT NULL,"
        "type TEXT NOT NULL,"
        "count INTEGER DEFAULT 1,"
        "action TEXT, direction TEXT, region TEXT,"
        "bbox_x INTEGER, bbox_y INTEGER, bbox_w INTEGER, bbox_h INTEGER,"
        "gender TEXT, age_group TEXT,"
        "upper_color TEXT, upper_type TEXT, lower_color TEXT, lower_type TEXT,"
        "vehicle_type TEXT, color TEXT,"
        "attrs_json TEXT"
        ")")
      && query.exec("CREATE INDEX IF NOT EXISTS idx_objects_capture ON objects(capture_id)")
      && query.exec("CREATE INDEX IF NOT EXISTS idx_objects_type_color ON objects(type, upper_color, color)")
      && query.exec("CREATE INDEX IF NOT EXISTS idx_captures_status ON captures(status, ts_ms)")
      && query.exec("PRAGMA user_version = 2");
    if (!ok) {
        *error = query.lastError().text();
        query.finish();
        db.rollback();
        return false;
    }
    query.finish();
    if (!db.commit()) {
        *error = "cannot commit: " + db.lastError().text();
        return false;
    }
    qInfo() << "Database: analysis schema 1 -> 2 (objects table)";
    return true;
}

// analysis.db 2 → 3: 키워드 검색용 FTS5 표 captures_fts (rowid = captures.id). 이미 분석된 캡처도 채워 넣는다.
//   summary: 분석 결과의 한 줄 설명.  tags: 태그, 이벤트, 객체의 종류·행동·속성 값을 이어 붙인 글(CaptureStore::searchText).
//   tokenize porter: 영어 어형을 줄여 맞춘다(walking 으로 walks 를 찾는다). 설명은 영어로 저장된다(concept 6.1절).
bool migrateAnalysisTo3(QSqlDatabase& db, QString* error) {
    if (!db.transaction()) {
        *error = "cannot start a transaction: " + db.lastError().text();
        return false;
    }
    QSqlQuery query(db);
    bool ok = query.exec("CREATE VIRTUAL TABLE IF NOT EXISTS captures_fts USING fts5(summary, tags, tokenize = 'porter unicode61')");
    int filled = 0;
    if (ok) {
        QSqlQuery read(db);
        read.setForwardOnly(true);
        QSqlQuery insert(db);
        insert.prepare("INSERT INTO captures_fts (rowid, summary, tags) VALUES (?, ?, ?)");
        ok = read.exec("SELECT id, summary, json FROM captures WHERE status = 'done'");
        while (ok && read.next()) {
            insert.addBindValue(read.value(0));
            insert.addBindValue(read.value(1).toString());
            insert.addBindValue(CaptureStore::searchText(read.value(2).toString()));
            ok = insert.exec();
            ++filled;
        }
        if (!ok) {
            *error = (insert.lastError().isValid() ? insert.lastError() : read.lastError()).text();
        }
        read.finish();
        insert.finish();
    } else {
        // 이 SQLite 에 FTS5 가 없으면 여기서 실패한다 (MSYS2 의 sqlite3 에는 들어 있다).
        *error = query.lastError().text();
    }
    ok = ok && query.exec("PRAGMA user_version = 3");
    if (!ok) {
        if (error->isEmpty()) {
            *error = query.lastError().text();
        }
        query.finish();
        db.rollback();
        return false;
    }
    query.finish();
    if (!db.commit()) {
        *error = "cannot commit: " + db.lastError().text();
        return false;
    }
    qInfo().noquote() << QString("Database: analysis schema 2 -> 3 (keyword index, %1 capture(s) indexed)").arg(filled);
    return true;
}

// config.db 1 → 2: 카메라별로 AI 분석(주기 캡처)을 끌 수 있게 cameras.analysis 를 더한다. 있던 카메라는 켜짐이다.
bool migrateConfigTo2(QSqlDatabase& db, QString* error) {
    if (!db.transaction()) {
        *error = "cannot start a transaction: " + db.lastError().text();
        return false;
    }
    QSqlQuery query(db);
    const bool ok = query.exec("ALTER TABLE cameras ADD COLUMN analysis INTEGER NOT NULL DEFAULT 1")
                 && query.exec("PRAGMA user_version = 2");
    if (!ok) {
        *error = query.lastError().text();
        query.finish();
        db.rollback();
        return false;
    }
    query.finish();
    if (!db.commit()) {
        *error = "cannot commit: " + db.lastError().text();
        return false;
    }
    qInfo() << "Database: config schema 1 -> 2 (cameras.analysis)";
    return true;
}

// config.db 2 → 3: 카메라별 캡처 간격 cameras.capture_interval (초). 0 = 시스템 설정을 따른다. 있던 카메라는 0 이다.
bool migrateConfigTo3(QSqlDatabase& db, QString* error) {
    if (!db.transaction()) {
        *error = "cannot start a transaction: " + db.lastError().text();
        return false;
    }
    QSqlQuery query(db);
    const bool ok = query.exec("ALTER TABLE cameras ADD COLUMN capture_interval INTEGER NOT NULL DEFAULT 0")
                 && query.exec("PRAGMA user_version = 3");
    if (!ok) {
        *error = query.lastError().text();
        query.finish();
        db.rollback();
        return false;
    }
    query.finish();
    if (!db.commit()) {
        *error = "cannot commit: " + db.lastError().text();
        return false;
    }
    qInfo() << "Database: config schema 2 -> 3 (cameras.capture_interval)";
    return true;
}

// config.db 3 → 4: 카메라별로 녹화를 끌 수 있게 cameras.record 를 더한다. 있던 카메라는 켜짐이다
// (처음부터 있던 cameras.recording 은 쓰인 적이 없고 값이 0 이라 그대로 쓸 수 없다).
bool migrateConfigTo4(QSqlDatabase& db, QString* error) {
    if (!db.transaction()) {
        *error = "cannot start a transaction: " + db.lastError().text();
        return false;
    }
    QSqlQuery query(db);
    const bool ok = query.exec("ALTER TABLE cameras ADD COLUMN record INTEGER NOT NULL DEFAULT 1")
                 && query.exec("PRAGMA user_version = 4");
    if (!ok) {
        *error = query.lastError().text();
        query.finish();
        db.rollback();
        return false;
    }
    query.finish();
    if (!db.commit()) {
        *error = "cannot commit: " + db.lastError().text();
        return false;
    }
    qInfo() << "Database: config schema 3 -> 4 (cameras.record)";
    return true;
}

// config.db 4 → 5: 주간 녹화 일정 cameras.record_schedule (record_schedule.h 의 글자 168개). 빈 글자 = 항상. 있던 카메라는 항상이다.
bool migrateConfigTo5(QSqlDatabase& db, QString* error) {
    if (!db.transaction()) {
        *error = "cannot start a transaction: " + db.lastError().text();
        return false;
    }
    QSqlQuery query(db);
    const bool ok = query.exec("ALTER TABLE cameras ADD COLUMN record_schedule TEXT NOT NULL DEFAULT ''")
                 && query.exec("PRAGMA user_version = 5");
    if (!ok) {
        *error = query.lastError().text();
        query.finish();
        db.rollback();
        return false;
    }
    query.finish();
    if (!db.commit()) {
        *error = "cannot commit: " + db.lastError().text();
        return false;
    }
    qInfo() << "Database: config schema 4 -> 5 (cameras.record_schedule)";
    return true;
}

// config.db 5 → 6: 카메라 트리의 그룹 이름 cameras.group_name. 빈 글자 = 기본 그룹. 있던 카메라는 기본 그룹이다.
bool migrateConfigTo6(QSqlDatabase& db, QString* error) {
    if (!db.transaction()) {
        *error = "cannot start a transaction: " + db.lastError().text();
        return false;
    }
    QSqlQuery query(db);
    const bool ok = query.exec("ALTER TABLE cameras ADD COLUMN group_name TEXT NOT NULL DEFAULT ''")
                 && query.exec("PRAGMA user_version = 6");
    if (!ok) {
        *error = query.lastError().text();
        query.finish();
        db.rollback();
        return false;
    }
    query.finish();
    if (!db.commit()) {
        *error = "cannot commit: " + db.lastError().text();
        return false;
    }
    qInfo() << "Database: config schema 5 -> 6 (cameras.group_name)";
    return true;
}

bool migrateConfig(QSqlDatabase& db, int from, QString* error) {
    if (from < 2 && !migrateConfigTo2(db, error)) {
        return false;
    }
    if (from < 3 && !migrateConfigTo3(db, error)) {
        return false;
    }
    if (from < 4 && !migrateConfigTo4(db, error)) {
        return false;
    }
    if (from < 5 && !migrateConfigTo5(db, error)) {
        return false;
    }
    if (from < 6 && !migrateConfigTo6(db, error)) {
        return false;
    }
    return true;
}

bool migrateAnalysis(QSqlDatabase& db, int from, QString* error) {
    if (from < 2 && !migrateAnalysisTo2(db, error)) {
        return false;
    }
    if (from < 3 && !migrateAnalysisTo3(db, error)) {
        return false;
    }
    return true;
}

// from 에서 kIndexVersion 까지 한 단계씩 올린다.
bool migrateIndex(QSqlDatabase& db, int from, QString* error) {
    if (from < 2 && !migrateIndexTo2(db, error)) {
        return false;
    }
    return true;
}

} // namespace

Database::Database() {
    m_connectionName = QUuid::createUuid().toString(QUuid::WithoutBraces);
}

Database::~Database() {
    close();
}

QString Database::configPathFor(const QString& dbPath) {
    const QFileInfo info(dbPath);
    return info.fileName().compare("vms.db", Qt::CaseInsensitive) == 0
        ? info.absoluteDir().filePath("config.db")
        : info.absoluteDir().filePath(info.completeBaseName() + ".config.db");
}

QString Database::analysisPathFor(const QString& dbPath) {
    const QFileInfo info(dbPath);
    return info.fileName().compare("vms.db", Qt::CaseInsensitive) == 0
        ? info.absoluteDir().filePath("analysis.db")
        : info.absoluteDir().filePath(info.completeBaseName() + ".analysis.db");
}

QString Database::indexPathFor(const QString& dbPath) {
    const QFileInfo info(dbPath);
    return info.fileName().compare("vms.db", Qt::CaseInsensitive) == 0
        ? info.absoluteDir().filePath("index.db")
        : info.absoluteDir().filePath(info.completeBaseName() + ".index.db");
}

bool Database::open(const QString& dbPath, int parts) {
    return openParts(dbPath, parts, false);
}

bool Database::openReadOnly(const QString& dbPath, int parts) {
    return openParts(dbPath, parts, true);
}

bool Database::openParts(const QString& dbPath, int parts, bool readOnly) {
    close();
    m_connectionName = QUuid::createUuid().toString(QUuid::WithoutBraces);

    QDir dir = QFileInfo(dbPath).absoluteDir();
    if (!readOnly && !dir.exists()) {
        dir.mkpath(".");
    }

    if (parts & Config) {
        m_configPath = configPathFor(dbPath);
        const bool opened = readOnly
            ? openPartReadOnly(&m_config, m_connectionName + "-config", m_configPath, kConfigVersion)
            : openPart(&m_config, m_connectionName + "-config", m_configPath, dbPath,
                       {"cameras", "users"}, &createConfigTables, kConfigVersion, &migrateConfig);
        if (!opened) {
            close();
            return false;
        }
        m_cameras.attach(m_config);
        m_users.attach(m_config);
    }
    if (parts & Index) {
        m_indexPath = indexPathFor(dbPath);
        const bool opened = readOnly
            ? openPartReadOnly(&m_index, m_connectionName + "-index", m_indexPath, kIndexVersion)
            : openPart(&m_index, m_connectionName + "-index", m_indexPath, dbPath,
                       {"recordings", "camera_events"}, &createIndexTables, kIndexVersion, &migrateIndex);
        if (!opened) {
            close();
            return false;
        }
        m_recordings.attach(m_index);
        m_events.attach(m_index);
    }
    if (parts & Analysis) {
        m_analysisPath = analysisPathFor(dbPath);
        const bool opened = readOnly
            ? openPartReadOnly(&m_analysis, m_connectionName + "-analysis", m_analysisPath, kAnalysisVersion)
            : openPart(&m_analysis, m_connectionName + "-analysis", m_analysisPath, dbPath,
                       {}, &createAnalysisTables, kAnalysisVersion, &migrateAnalysis);
        if (!opened) {
            close();
            return false;
        }
        m_captures.attach(m_analysis);
    }
    return true;
}

// 읽기만 한다: 파일도, 스키마도, journal 방식도 건드리지 않는다 (그 일은 엔진의 몫이다).
bool Database::openPartReadOnly(QSqlDatabase* db, const QString& connectionName, const QString& path, int currentVersion) {
    if (!QFileInfo(path).isFile()) {
        // 없는 파일을 읽기 전용으로 열면 SQLite 가 실패한다. 이유를 알 수 있게 먼저 말한다.
        qWarning().noquote() << "Database" << QDir::toNativeSeparators(path)
                             << "does not exist yet. It is created when the engine (vms_engine.exe) runs for the first time.";
        return false;
    }
    *db = QSqlDatabase::addDatabase("QSQLITE", connectionName);
    db->setDatabaseName(path);
    db->setConnectOptions("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=5000");
    if (!db->open()) {
        qWarning().noquote() << "Failed to open database" << QDir::toNativeSeparators(path) << "for reading:" << db->lastError().text();
        return false;
    }
    const int version = userVersion(*db);
    if (version > currentVersion) {
        qWarning().noquote() << QString("Database %1 was written by a newer version (schema %2, this program knows %3)")
                                    .arg(QDir::toNativeSeparators(path)).arg(version).arg(currentVersion);
        return false;
    }
    if (version == 0) {
        qWarning().noquote() << "Database" << QDir::toNativeSeparators(path) << "is empty or cannot be read. Start the engine once.";
        return false;
    }
    if (version < currentVersion) {
        qInfo().noquote() << QString("Database %1 has schema %2 (this program knows %3); it is left as it is, the engine upgrades it")
                                 .arg(QDir::toNativeSeparators(path)).arg(version).arg(currentVersion);
    }
    return true;
}

bool Database::openPart(QSqlDatabase* db, const QString& connectionName, const QString& path,
                        const QString& legacyPath, const QStringList& tables, bool (*createTables)(QSqlDatabase&),
                        int currentVersion, bool (*migrate)(QSqlDatabase&, int, QString*)) {
    *db = QSqlDatabase::addDatabase("QSQLITE", connectionName);
    db->setDatabaseName(path);
    // 다른 프로세스(로그인 대화상자)가 같은 파일을 열 수 있다. 상대가 쓰는 중이면 바로 실패하지 않고 기다린다.
    db->setConnectOptions("QSQLITE_BUSY_TIMEOUT=5000");

    if (!db->open()) {
        qWarning().noquote() << "Failed to open database" << QDir::toNativeSeparators(path) << ":" << db->lastError().text();
        return false;
    }

    // WAL: 한 프로세스가 쓰는 동안에도 다른 프로세스가 읽을 수 있다.
    QSqlQuery pragma(*db);
    if (!pragma.exec("PRAGMA journal_mode=WAL")) {
        qWarning() << "Failed to enable WAL:" << pragma.lastError().text();
    }
    pragma.exec("PRAGMA synchronous=NORMAL");
    pragma.finish();

    int version = userVersion(*db);
    if (version > currentVersion) {
        qWarning().noquote() << QString("Database %1 was written by a newer version (schema %2, this program knows %3)")
                                    .arg(QDir::toNativeSeparators(path)).arg(version).arg(currentVersion);
        return false;
    }
    if (version == 0) {
        // 새 파일(또는 복사가 끝나지 못한 파일)이다. 버전 1 의 표를 만들고, 예전 단일 파일이 있으면 거기서 가져온다.
        if (!createTables(*db)) {
            return false;
        }
        const bool hasLegacy = !tables.isEmpty() && QFileInfo(legacyPath).isFile()
            && QFileInfo(legacyPath).absoluteFilePath() != QFileInfo(path).absoluteFilePath();
        if (hasLegacy) {
            QString error;
            if (!copyFromLegacy(*db, legacyPath, tables, 1, &error)) {
                qCritical().noquote() << QString("Database: cannot bring the data from %1 into %2: %3. "
                                                 "Nothing was changed in the old file.")
                                             .arg(QDir::toNativeSeparators(legacyPath), QDir::toNativeSeparators(path), error);
                // 빈 DB 로 뜨지 않도록 새 파일을 남기지 않는다. 다음에 다시 시도한다.
                closePart(db, connectionName);
                QFile::remove(path);
                QFile::remove(path + "-wal");
                QFile::remove(path + "-shm");
                return false;
            }
        } else {
            QSqlQuery query(*db);
            query.exec("PRAGMA user_version = 1");
            qInfo().noquote() << "Database: created" << QDir::toNativeSeparators(path);
        }
        version = 1;
    }
    if (version < currentVersion && migrate) {
        QString error;
        if (!migrate(*db, version, &error)) {
            // 트랜잭션이 되돌려졌으므로 파일은 예전 버전 그대로다. 다음 실행 때 다시 시도한다.
            qCritical().noquote() << QString("Database: cannot upgrade %1 from schema %2 to %3: %4")
                                         .arg(QDir::toNativeSeparators(path)).arg(version).arg(currentVersion).arg(error);
            return false;
        }
    }
    return true;
}

void Database::closePart(QSqlDatabase* db, const QString& connectionName) {
    if (db->isOpen()) {
        db->close();
    }
    // 멤버를 먼저 비워 연결 참조를 놓은 뒤에 연결을 지운다.
    *db = QSqlDatabase();
    if (QSqlDatabase::contains(connectionName)) {
        QSqlDatabase::removeDatabase(connectionName);
    }
}

void Database::close() {
    // 연결을 지우기 전에 저장 계층이 들고 있는 핸들도 놓는다.
    m_cameras.detach();
    m_users.detach();
    m_recordings.detach();
    m_events.detach();
    m_captures.detach();

    closePart(&m_config, m_connectionName + "-config");
    closePart(&m_index, m_connectionName + "-index");
    closePart(&m_analysis, m_connectionName + "-analysis");
    m_analysisPath.clear();
    m_configPath.clear();
    m_indexPath.clear();
}

bool Database::isOpen() const {
    return m_config.isOpen() || m_index.isOpen() || m_analysis.isOpen();
}
