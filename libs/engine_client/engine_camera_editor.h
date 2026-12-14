#ifndef ENGINE_CAMERA_EDITOR_H
#define ENGINE_CAMERA_EDITOR_H

#include "camera_editor.h"

class EngineClient;

// CameraEditor 를 엔진 API 로 구현한 것: POST / PUT / DELETE /cameras.
// 엔진이 DB 에 쓰고 녹화 세션을 맞춘 뒤 응답하므로, succeeded() 를 받은 시점에는 변경이 이미 반영되어 있다.
class EngineCameraEditor : public CameraEditor {
    Q_OBJECT

public:
    explicit EngineCameraEditor(EngineClient* client, QObject* parent = nullptr);

    void addCamera(const CameraInfo& info) override;
    void updateCamera(const CameraInfo& info) override;
    void removeCamera(const QString& id) override;

private:
    EngineClient* m_client;
};

#endif // ENGINE_CAMERA_EDITOR_H
