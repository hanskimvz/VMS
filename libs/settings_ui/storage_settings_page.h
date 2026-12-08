#ifndef STORAGE_SETTINGS_PAGE_H
#define STORAGE_SETTINGS_PAGE_H

#include "settings_page.h"

class Database;
class QCheckBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QTableWidget;

// 저장 공간 설정: 녹화 폴더, 세그먼트 길이, 디스크 할당(최대 용량·남길 여유 공간·보관 기간).
// 이 값들은 vms_engine.exe 가 읽는다. 아래 표는 PC 의 드라이브별 용량을 보여 준다.
class StorageSettingsPage : public SettingsPage {
    Q_OBJECT

public:
    explicit StorageSettingsPage(QWidget* parent = nullptr);

    // 녹화 인덱스의 합계(개수, 용량)를 보여 주는 데 쓴다. 없어도 된다.
    void setDatabase(Database* database);

    void load(const AppSettings& settings) override;
    bool validate(QString* error) override;
    void save(AppSettings& settings) override;

private slots:
    void onBrowse();
    void refreshDrives();

private:
    QLineEdit* m_rootEdit = nullptr;
    QSpinBox* m_segmentMinutesSpin = nullptr;
    QSpinBox* m_quotaSpin = nullptr;
    QSpinBox* m_minFreeSpin = nullptr;
    QSpinBox* m_retentionSpin = nullptr;
    QCheckBox* m_overwriteCheck = nullptr;
    QTableWidget* m_driveTable = nullptr;
    QLabel* m_usageLabel = nullptr;

    Database* m_database = nullptr;
};

#endif // STORAGE_SETTINGS_PAGE_H
