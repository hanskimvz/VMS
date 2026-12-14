#ifndef CAMERA_DIRECTORY_H
#define CAMERA_DIRECTORY_H

#include <QList>
#include <QObject>
#include <QString>
#include "camera.h"

// 등록된 카메라 목록을 "읽는" 창구. 화면 코드(장치 관리의 표 등)는 목록이 어디서 오는지 몰라도 된다.
//
//   RemoteDeviceRegistry (engine_client)  엔진의 목록과 스트림 상태를 그대로 비춘다. VMS.exe 가 쓴다.
//   DeviceRegistry (device)               이 프로세스가 DB 에서 직접 읽는다. 엔진과 device_manager.exe 가 쓴다.
//
// 추가·수정·삭제는 여기에 없다. CameraEditor 로 요청하고 결과는 아래 시그널로 돌아온다.
// RemoteDeviceRegistry 가 돌려주는 CameraInfo 에는 비밀번호가 없다 (엔진이 내보내지 않는다).
class CameraDirectory : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    virtual bool contains(const QString& id) const = 0;
    virtual CameraInfo getCamera(const QString& id) const = 0;
    virtual QList<CameraInfo> getAllCameras() const = 0;
    virtual int cameraCount() const = 0;

signals:
    void cameraAdded(const QString& id);
    void cameraRemoved(const QString& id);
    void cameraUpdated(const QString& id);
    // 메인·서브 스트림 중 하나의 확인 결과만 바뀌어도 난다 (전체 status 가 같아도).
    void cameraStatusChanged(const QString& id, CameraStatus status);
};

#endif // CAMERA_DIRECTORY_H
