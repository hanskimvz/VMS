#include "engine_camera_editor.h"

#include <QDebug>
#include "api_json.h"
#include "engine_client.h"

EngineCameraEditor::EngineCameraEditor(EngineClient* client, QObject* parent)
    : CameraEditor(parent)
    , m_client(client)
{
}

void EngineCameraEditor::addCamera(const CameraInfo& info) {
    m_client->addCamera(info, this, [this](const ApiResult& result, const CameraInfo& created) {
        if (result.ok) {
            emit succeeded(created.id);
        } else {
            qWarning().noquote() << "Add camera failed:" << result.errorCode << result.errorMessage;
            emit failed(result.errorCode, result.errorMessage);
        }
    });
}

void EngineCameraEditor::updateCamera(const CameraInfo& info) {
    // 화면은 저장된 비밀번호를 모른다. 비밀번호 칸을 비워 두었으면 보내지 않아 엔진의 값을 유지한다.
    const QJsonObject body = ApiJson::cameraWrite(info, !info.password.isEmpty());
    m_client->put("/cameras/" + info.id, body, this, [this, id = info.id](const ApiResult& result) {
        if (result.ok) {
            emit succeeded(id);
        } else {
            qWarning().noquote() << "Update camera failed:" << result.errorCode << result.errorMessage;
            emit failed(result.errorCode, result.errorMessage);
        }
    });
}

void EngineCameraEditor::removeCamera(const QString& id) {
    m_client->removeCamera(id, this, [this, id](const ApiResult& result) {
        if (result.ok) {
            emit succeeded(id);
        } else {
            qWarning().noquote() << "Remove camera failed:" << result.errorCode << result.errorMessage;
            emit failed(result.errorCode, result.errorMessage);
        }
    });
}
