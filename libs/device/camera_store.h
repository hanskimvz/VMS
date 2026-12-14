#ifndef CAMERA_STORE_H
#define CAMERA_STORE_H

#include <QDateTime>
#include <QList>
#include <QSqlDatabase>
#include <QString>
#include "camera.h"

// cameras 테이블: 등록된 카메라(주소, 계정, 스트림 주소). 비밀번호는 평문으로 들어 있다.
// SQL 은 이 클래스 안에만 둔다. Database 가 연결을 열고 이 객체를 만들어 준다(Database::cameras()).
// 연결을 만든 스레드(엔진의 메인 스레드)에서만 쓴다.
class CameraStore {
public:
    // Database 가 열려 있는 동안 true.
    bool isOpen() const { return m_db.isOpen(); }

    bool saveCamera(const CameraInfo& camera);
    bool removeCamera(const QString& id);
    QList<CameraInfo> loadCameras();
    // 없으면 id 가 빈 값.
    CameraInfo loadCamera(const QString& id);

private:
    friend class Database;
    CameraStore() = default;
    void attach(const QSqlDatabase& db) { m_db = db; }
    void detach() { m_db = QSqlDatabase(); }

    QSqlDatabase m_db;
};

#endif // CAMERA_STORE_H
