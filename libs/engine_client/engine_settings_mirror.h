#ifndef ENGINE_SETTINGS_MIRROR_H
#define ENGINE_SETTINGS_MIRROR_H

#include <QJsonObject>
#include <QObject>

class EngineClient;

// 엔진이 주인인 설정(시스템 이름, 검색 프로토콜, 카메라 기본 계정, RTSP 전송 방식 등)을 엔진에서 받아
// 이 프로세스의 AppSettings 가 그 값을 돌려주게 한다 (AppSettings::setEngineValues).
// 그래서 화면 코드는 지금처럼 AppSettings() 를 만들어 읽기만 하면 되고, 엔진이 다른 PC 에 있어도 값이 맞는다.
// 이 PC 의 settings.ini 는 건드리지 않는다.
//
// 엔진에 붙을 때마다 GET /settings 로 다시 읽고, settings.changed 이벤트로 따라간다
// (EngineClient::setEventTopics 에 "settings.*" 가 들어 있어야 한다). 설정을 읽을 권한이 없으면(관리자가 아님)
// 이 PC 의 파일 값이 그대로 쓰인다.
class EngineSettingsMirror : public QObject {
    Q_OBJECT

public:
    explicit EngineSettingsMirror(EngineClient* client, QObject* parent = nullptr);
    ~EngineSettingsMirror() override;

signals:
    // 엔진의 값이 (다시) 적용됐다. 창 제목처럼 이미 그려 둔 것을 고칠 때 쓴다.
    void updated();

private:
    void apply(const QJsonObject& engineSettings);

    EngineClient* m_client;
};

#endif // ENGINE_SETTINGS_MIRROR_H
