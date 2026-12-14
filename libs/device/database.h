#ifndef DATABASE_H
#define DATABASE_H

#include <QString>
#include <QStringList>
#include <QSqlDatabase>
#include "camera_store.h"
#include "capture_store.h"
#include "event_store.h"
#include "recording_store.h"
#include "user_store.h"

// 엔진의 SQLite 저장소. 파일은 둘이다 (doc/database-review.md):
//   config.db  설정에 해당하는 것: cameras, users. 작고 거의 바뀌지 않는다.
//   index.db   쌓이는 것: recordings, camera_events. 녹화하는 동안 계속 쓴다.
// 연결을 열고(WAL), 테이블을 만들고, 테이블별 저장 계층을 내어 준다. 읽고 쓰는 SQL 은 저장 계층
// (CameraStore, UserStore, RecordingStore, EventStore)에만 있다. 쓰는 쪽은 필요한 저장 계층만 받는다.
//
// open() 에는 예전의 단일 파일 경로(vms.db)를 그대로 준다. 두 파일의 위치는 거기서 정해진다:
//   .../vms.db   → .../config.db,      .../index.db
//   .../other.db → .../other.config.db, .../other.index.db   (시험용 --db)
// 새 파일이 아직 없고 예전 파일이 있으면 처음 열 때 내용을 복사해 온다. 예전 파일은 지우거나 고치지 않는다
// (그 뒤로는 쓰이지 않는다). 복사에 실패하면 새 파일을 남기지 않고 open() 이 실패한다: 빈 DB 로 뜨는 일은 없다.
// 스키마 버전은 각 파일의 PRAGMA user_version 이다 (지금은 1).
class Database {
public:
    enum Part {
        Config = 0x1,
        Index = 0x2,
        Analysis = 0x4,   // analysis.db: 캡처와(나중에) 분석 결과
        All = Config | Index | Analysis,
    };

    Database();
    ~Database();

    // 엔진이 쓴다: 파일이 없으면 만들고, 스키마가 예전 것이면 올린다. DB 를 쓰는 프로세스는 엔진 하나뿐이다.
    bool open(const QString& dbPath, int parts = All);
    // 엔진이 아닌 프로그램(로그인 대화상자)이 쓴다: 읽기 전용으로 열고 파일을 만들지도, 스키마를 올리지도, 예전
    // 단일 파일에서 복사해 오지도 않는다. 파일이 없거나 이 프로그램이 모르는 새 스키마면 실패한다. 예전 스키마는
    // 그대로 연다: 그때는 버전 1 부터 모양이 바뀌지 않은 표(users)만 읽어야 한다. 저장 계층의 쓰기는 실패한다.
    bool openReadOnly(const QString& dbPath, int parts = Config);
    void close();
    bool isOpen() const;

    static QString configPathFor(const QString& dbPath);
    static QString indexPathFor(const QString& dbPath);
    static QString analysisPathFor(const QString& dbPath);
    // 연 파일의 경로. 열지 않았으면 빈 문자열.
    QString configPath() const { return m_configPath; }
    QString indexPath() const { return m_indexPath; }
    QString analysisPath() const { return m_analysisPath; }

    // 이 객체가 살아 있는 동안 유효하다. 열기 전이나 닫은 뒤에 부르면 질의가 실패한다(빈 결과).
    CameraStore* cameras() { return &m_cameras; }
    UserStore* users() { return &m_users; }
    RecordingStore* recordings() { return &m_recordings; }
    EventStore* events() { return &m_events; }
    CaptureStore* captures() { return &m_captures; }

private:
    bool openParts(const QString& dbPath, int parts, bool readOnly);
    bool openPartReadOnly(QSqlDatabase* db, const QString& connectionName, const QString& path, int currentVersion);
    bool openPart(QSqlDatabase* db, const QString& connectionName, const QString& path,
                  const QString& legacyPath, const QStringList& tables, bool (*createTables)(QSqlDatabase&),
                  int currentVersion, bool (*migrate)(QSqlDatabase&, int, QString*));
    static void closePart(QSqlDatabase* db, const QString& connectionName);

    QSqlDatabase m_config;
    QSqlDatabase m_index;
    QSqlDatabase m_analysis;
    QString m_connectionName;   // 연결 이름의 앞부분. 뒤에 "-config" / "-index" 가 붙는다
    QString m_configPath;
    QString m_indexPath;
    QString m_analysisPath;
    CameraStore m_cameras;
    UserStore m_users;
    RecordingStore m_recordings;
    EventStore m_events;
    CaptureStore m_captures;
};

#endif // DATABASE_H
