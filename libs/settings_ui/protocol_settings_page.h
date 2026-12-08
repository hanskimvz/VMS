#ifndef PROTOCOL_SETTINGS_PAGE_H
#define PROTOCOL_SETTINGS_PAGE_H

#include "settings_page.h"

class QCheckBox;
class QComboBox;
class QLineEdit;
class QSpinBox;

// 네트워크 / ONVIF 설정: 장치 검색에 쓸 프로토콜, ONVIF 접속 기본값, RTSP 전송 방식.
// 카메라 한 대의 IP 를 바꾸는 NetworkSettingsDialog(device_ui)와는 다른 것이다.
class ProtocolSettingsPage : public SettingsPage {
    Q_OBJECT

public:
    explicit ProtocolSettingsPage(QWidget* parent = nullptr);

    void load(const AppSettings& settings) override;
    bool validate(QString* error) override;
    void save(AppSettings& settings) override;

private:
    QCheckBox* m_onvifCheck = nullptr;
    QCheckBox* m_mdnsCheck = nullptr;
    QCheckBox* m_ssdpCheck = nullptr;
    QSpinBox* m_discoveryTimeoutSpin = nullptr;
    QLineEdit* m_cameraUsernameEdit = nullptr;
    QSpinBox* m_onvifPortSpin = nullptr;
    QComboBox* m_rtspTransportCombo = nullptr;
    QSpinBox* m_rtspTimeoutSpin = nullptr;
};

#endif // PROTOCOL_SETTINGS_PAGE_H
