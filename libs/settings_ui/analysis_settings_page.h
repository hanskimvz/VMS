#ifndef ANALYSIS_SETTINGS_PAGE_H
#define ANALYSIS_SETTINGS_PAGE_H

#include "settings_page.h"

#include <QTimer>

class EngineClient;
class QCheckBox;
class QLabel;
class QLineEdit;
class QSpinBox;

// AI 분석 설정: 주기 캡처(켜기, 간격, 보존 기간)와 Analyzer 서비스의 주소.
// 값은 vms_engine.exe 가 읽고, 바꾸면 10초 안에 따라간다(엔진을 다시 시작하지 않아도 된다).
// 아래쪽에는 엔진이 지금 하고 있는 일을 보여 준다 (GET /system/status 의 capture, analyzer. 보이는 동안 5초마다).
class AnalysisSettingsPage : public SettingsPage {
    Q_OBJECT

public:
    explicit AnalysisSettingsPage(QWidget* parent = nullptr);

    void setEngineClient(EngineClient* client);

    void load(const AppSettings& settings) override;
    bool validate(QString* error) override;
    void save(AppSettings& settings) override;

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void refreshStatus();

    QCheckBox* m_captureCheck = nullptr;
    QSpinBox* m_intervalSpin = nullptr;
    QSpinBox* m_retentionSpin = nullptr;
    QCheckBox* m_skipCheck = nullptr;
    QSpinBox* m_keepSpin = nullptr;
    QSpinBox* m_eventRepeatSpin = nullptr;
    QLineEdit* m_analyzerEdit = nullptr;
    QLabel* m_captureStatus = nullptr;
    QLabel* m_analyzerStatus = nullptr;
    QLabel* m_analyzerHealth = nullptr;
    EngineClient* m_client = nullptr;
    QTimer m_statusTimer;
};

#endif // ANALYSIS_SETTINGS_PAGE_H
