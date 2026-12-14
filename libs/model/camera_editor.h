#ifndef CAMERA_EDITOR_H
#define CAMERA_EDITOR_H

#include <QObject>
#include <QString>
#include "camera.h"

// 카메라 추가·수정·삭제를 "어디에 요청하는가"를 화면 코드에서 떼어 낸 인터페이스.
// 화면(장치 관리, 카메라 트리, 메인 창)은 이것만 부르고, 구현이 엔진 API 로 보낸다(EngineCameraEditor).
//
// 요청은 바로 돌아오고 결과는 나중에 온다. 성공하면 succeeded() 가 나고, 바뀐 목록은 등록부의
// cameraAdded / cameraUpdated / cameraRemoved 로 따로 전해진다. 그러므로 부른 쪽은 결과를 기다려
// 화면을 고치지 말고 등록부의 시그널을 따르면 된다. 실패하면 failed() 만 난다.
class CameraEditor : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    // info.id 는 무시된다. id 는 엔진이 정한다.
    virtual void addCamera(const CameraInfo& info) = 0;
    // info.id 의 카메라를 info 의 내용으로 바꾼다 (비밀번호 포함).
    virtual void updateCamera(const CameraInfo& info) = 0;
    virtual void removeCamera(const QString& id) = 0;

signals:
    void succeeded(const QString& cameraId);
    // errorCode 는 엔진의 오류 코드(doc/engine-architecture.md 6.1절) 또는 "network_error".
    void failed(const QString& errorCode, const QString& message);
};

#endif // CAMERA_EDITOR_H
