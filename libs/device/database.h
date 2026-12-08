#ifndef DATABASE_H
#define DATABASE_H

#include <QString>
#include <QList>
#include <QSqlDatabase>
#include "camera.h"
#include "recording_info.h"
#include "camera_event.h"
#include "user_account.h"

class Database {
public:
    Database();
    ~Database();
    
    bool open(const QString& dbPath);
    void close();
    bool isOpen() const;
    
    bool saveCamera(const CameraInfo& camera);
    bool removeCamera(const QString& id);
    QList<CameraInfo> loadCameras();
    CameraInfo loadCamera(const QString& id);
    
    bool saveRecording(const RecordingInfo& recording);
    bool removeRecording(const QString& id);
    QList<RecordingInfo> searchRecordings(const QString& cameraId,
                                           const QDateTime& startTime,
                                           const QDateTime& endTime);
    QList<RecordingInfo> getRecordingsForCamera(const QString& cameraId);
    // end_time 이 비어 있는 행. 녹화 중이거나, 엔진이 비정상 종료해 닫지 못한 세그먼트다.
    QList<RecordingInfo> getUnfinishedRecordings();

    bool saveCameraEvent(const CameraEvent& event);
    QList<CameraEvent> searchCameraEvents(const QString& cameraId,
                                           const QDateTime& startTime,
                                           const QDateTime& endTime);

    // 저장 공간 관리용. 닫힌(end_time 이 있는) 세그먼트만 대상으로 한다.
    qint64 totalRecordingSize();
    int recordingCount();
    // 가장 오래된 것부터 limit 개. before 가 유효하면 그 시각보다 먼저 시작한 것만.
    QList<RecordingInfo> getOldestRecordings(int limit, const QDateTime& before = QDateTime());

    // VMS 로그인 사용자. username 은 대소문자를 가리지 않고 유일하다.
    bool saveUser(const UserAccount& user);
    bool removeUser(const QString& id);
    QList<UserAccount> loadUsers();
    UserAccount loadUserByName(const QString& username);

private:
    bool createTables();
    
    QSqlDatabase m_db;
    QString m_connectionName;
};

#endif // DATABASE_H
