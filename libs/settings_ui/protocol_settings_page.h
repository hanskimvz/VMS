#ifndef PROTOCOL_SETTINGS_PAGE_H
#define PROTOCOL_SETTINGS_PAGE_H

#include "settings_page.h"

class EngineClient;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

// 네트워크 / ONVIF 설정: 장치 검색에 쓸 프로토콜, ONVIF 접속 기본값, RTSP 전송 방식,
// 엔진 접속(API 포트, 다른 PC 의 접속 허용).
// 카메라 한 대의 IP 를 바꾸는 NetworkSettingsDialog(device_ui)와는 다른 것이다.
class ProtocolSettingsPage : public SettingsPage {
    Q_OBJECT

public:
    explicit ProtocolSettingsPage(QWidget* parent = nullptr);

    // 엔진이 지금 어떤 포트로 돌고 있고 방화벽이 열려 있는지 받아 오는 데 쓴다 (GET /system/status).
    void setEngineClient(EngineClient* client);

    void load(const AppSettings& settings) override;
    bool validate(QString* error) override;
    void save(AppSettings& settings) override;

private:
    void refreshEngineState();   // 엔진에서 다시 받아 m_engineStateLabel, m_webhookStateLabel 에 쓴다
    void onWebhookTest();        // 입력한 주소로 엔진이 시험 본문을 보내게 한다 (POST /notify/test)

    QCheckBox* m_onvifCheck = nullptr;
    QCheckBox* m_mdnsCheck = nullptr;
    QCheckBox* m_ssdpCheck = nullptr;
    QSpinBox* m_discoveryTimeoutSpin = nullptr;
    QLineEdit* m_cameraUsernameEdit = nullptr;
    QSpinBox* m_onvifPortSpin = nullptr;
    QComboBox* m_rtspTransportCombo = nullptr;
    QSpinBox* m_rtspTimeoutSpin = nullptr;
    QSpinBox* m_apiPortSpin = nullptr;
    QCheckBox* m_allowRemoteCheck = nullptr;
    QLabel* m_engineStateLabel = nullptr;
    QLineEdit* m_webhookEdit = nullptr;
    QLineEdit* m_webhookSecretEdit = nullptr;   // 서명 키 (비우면 서명 없음)
    QComboBox* m_webhookLevelCombo = nullptr;
    QPushButton* m_webhookTestBtn = nullptr;
    QLabel* m_webhookTestLabel = nullptr;    // 시험 전송의 결과
    QLabel* m_webhookStateLabel = nullptr;   // 엔진이 지금까지 보낸 수 / 실패한 수

    EngineClient* m_client = nullptr;
    int m_requestSerial = 0;
};

#endif // PROTOCOL_SETTINGS_PAGE_H
