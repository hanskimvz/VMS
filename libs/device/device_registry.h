#ifndef DEVICE_REGISTRY_H
#define DEVICE_REGISTRY_H

#include <QObject>
#include <QMap>
#include <QList>
#include <memory>
#include "camera_directory.h"

class Database;

// 등록된 카메라 목록의 단일 소유자. 추가·수정·삭제를 SQLite 에 바로 반영하고
// 조회는 메모리(m_cameras)에서 한다. FFmpeg 에 의존하지 않는다.
//
// 스트림 상태(mainStreamState 등)는 저장되지 않는 런타임 값이다. 이 클래스는 값을 보관하고
// 변경을 알리기만 한다. 실제 확인은 엔진에서는 RecordManager(메인)와 StreamHealthMonitor 가,
// device_manager.exe 에서는 StreamManager 가 해서 setStreamState 로 써 넣는다.
class DeviceRegistry : public CameraDirectory {
    Q_OBJECT

public:
    explicit DeviceRegistry(QObject* parent = nullptr);
    ~DeviceRegistry();

    // %APPDATA%/VMS/VMS/vms.db. QCoreApplication 의 조직/앱 이름이 설정된 뒤에 불러야 한다.
    static QString defaultDatabasePath();

    bool initialize(const QString& dbPath);

    // DB 를 다시 읽어 메모리 목록과 맞추고, 달라진 만큼 cameraAdded/Updated/Removed 를 낸다.
    // 다른 프로세스(VMS.exe)가 바꾼 목록을 엔진이 따라가기 위한 것이다. 바뀐 것이 있으면 true.
    bool reload();

    // 녹화 인덱스와 이벤트를 쓰는 모듈(record)이 같은 연결을 쓰도록 내준다. 소유권은 넘기지 않는다.
    Database* database() const { return m_database.get(); }

    QString addCamera(const CameraInfo& info);
    bool removeCamera(const QString& id);
    bool updateCamera(const CameraInfo& info);

    bool contains(const QString& id) const override;
    CameraInfo getCamera(const QString& id) const override;
    QList<CameraInfo> getAllCameras() const override;
    int cameraCount() const override;

    // 메인 또는 서브 스트림의 마지막 확인 결과를 기록하고 status 를 다시 계산한다.
    void setStreamState(const QString& id, bool subStream, StreamState state, const QString& error);
    // 이 카메라의 녹화 세션이 생겼다 / 없어졌다 (RecordManager). 바뀌면 cameraStatusChanged 를 낸다.
    // error: 녹화 파일을 쓰지 못하는 사유 (recording 이 false 일 때만 뜻이 있다).
    void setRecording(const QString& id, bool recording, const QString& error = QString());

    // 시그널(cameraAdded / Removed / Updated / StatusChanged)은 CameraDirectory 에 선언되어 있다.

private:
    std::unique_ptr<Database> m_database;
    QMap<QString, CameraInfo> m_cameras;
};

#endif // DEVICE_REGISTRY_H
