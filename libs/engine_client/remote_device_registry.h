#ifndef REMOTE_DEVICE_REGISTRY_H
#define REMOTE_DEVICE_REGISTRY_H

#include <QList>
#include <QMap>
#include <QObject>
#include <QString>
#include "camera_directory.h"

class EngineClient;
struct ApiResult;

// 엔진이 가진 카메라 목록의 클라이언트 쪽 사본.
//
// 엔진에 붙을 때마다(EngineClient::connected) 목록을 통째로 받아 맞추고, 그 뒤로는 이벤트 채널의
// camera.added / updated / removed / status 로 따라간다. 조회 함수와 시그널을 엔진 쪽 DeviceRegistry 와
// 같게 두어서, 화면 코드(CameraTree, VideoGrid 등)를 이 클래스로 옮길 때 고칠 것을 줄인다.
//
// 읽기 전용이다. 카메라를 추가·수정·삭제하려면 엔진 API 를 부르고, 결과는 이벤트로 여기에 반영된다.
// 관리자가 아니면 접속 정보(ip, 계정, RTSP 주소)는 비어 있고, 비밀번호는 누구에게도 오지 않는다.
// 엔진과 끊겨 있는 동안에는 마지막으로 받은 목록을 그대로 들고 있다.
class RemoteDeviceRegistry : public CameraDirectory {
    Q_OBJECT

public:
    explicit RemoteDeviceRegistry(EngineClient* client, QObject* parent = nullptr);

    // 한 번이라도 엔진에서 목록을 받았는지.
    bool isLoaded() const { return m_loaded; }

    bool contains(const QString& id) const override;
    CameraInfo getCamera(const QString& id) const override;
    QList<CameraInfo> getAllCameras() const override;
    int cameraCount() const override;

    // 목록을 지금 다시 받는다. 보통은 부를 필요가 없다.
    void refresh();

signals:
    // cameraAdded / Removed / Updated / StatusChanged 는 CameraDirectory 에 선언되어 있다.
    // 목록을 통째로 받아 맞춘 직후 (위의 개별 시그널을 낸 뒤).
    void loaded();
    void loadFailed(const QString& errorCode, const QString& message);

private slots:
    void onEvent(const QString& type, const QJsonObject& data);

private:
    void applyList(const QList<CameraInfo>& cameras);
    static bool sameCamera(const CameraInfo& a, const CameraInfo& b);

    EngineClient* m_client;
    QMap<QString, CameraInfo> m_cameras;
    bool m_loaded = false;
    int m_refreshSerial = 0;   // 늦게 온 옛 목록 응답을 버리는 데 쓴다
};

#endif // REMOTE_DEVICE_REGISTRY_H
