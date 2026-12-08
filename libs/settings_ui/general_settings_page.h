#ifndef GENERAL_SETTINGS_PAGE_H
#define GENERAL_SETTINGS_PAGE_H

#include "settings_page.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;

// 일반 설정: 시스템 이름, 언어, 시작 동작, 그리고 디버깅에 필요한 경로 정보.
class GeneralSettingsPage : public SettingsPage {
    Q_OBJECT

public:
    explicit GeneralSettingsPage(QWidget* parent = nullptr);

    void load(const AppSettings& settings) override;
    void save(AppSettings& settings) override;

private slots:
    void onLanguageChanged();
    void onOpenDataFolder();

private:
    QLineEdit* m_systemNameEdit = nullptr;
    QComboBox* m_languageCombo = nullptr;
    QLabel* m_languageHint = nullptr;
    QCheckBox* m_startMaximizedCheck = nullptr;
};

#endif // GENERAL_SETTINGS_PAGE_H
