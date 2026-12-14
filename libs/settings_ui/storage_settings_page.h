#ifndef STORAGE_SETTINGS_PAGE_H
#define STORAGE_SETTINGS_PAGE_H

#include "settings_page.h"

#include <QList>
#include <QString>

class EngineClient;
class QCheckBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QTableWidget;

// 저장 공간 설정: 녹화 폴더, 세그먼트 길이, 디스크 할당(최대 용량·남길 여유 공간·보관 기간).
// 이 값들은 vms_engine.exe 가 읽는다. 아래 표는 엔진 PC 의 드라이브별 용량이다 (GET /system/storage).
class StorageSettingsPage : public SettingsPage {
    Q_OBJECT

public:
    explicit StorageSettingsPage(QWidget* parent = nullptr);

    // 엔진 PC 의 드라이브와 녹화 합계를 받아 오는 데 쓴다.
    void setEngineClient(EngineClient* client);

    void load(const AppSettings& settings) override;
    bool validate(QString* error) override;
    void save(AppSettings& settings) override;

private slots:
    void onBrowse();
    void refreshDrives();   // 엔진에서 다시 받는다

private:
    struct Drive {
        QString path;         // "D:/"
        QString name;
        QString fileSystem;
        qint64 totalBytes = 0;
        qint64 freeBytes = 0;
    };

    void showDrives();               // m_drives 를 표에 그린다
    int recordDriveIndex() const;    // 녹화 폴더가 놓인 드라이브. 없으면 -1

    QLineEdit* m_rootEdit = nullptr;
    QSpinBox* m_segmentMinutesSpin = nullptr;
    QSpinBox* m_quotaSpin = nullptr;
    QSpinBox* m_minFreeSpin = nullptr;
    QSpinBox* m_retentionSpin = nullptr;
    QCheckBox* m_overwriteCheck = nullptr;
    QTableWidget* m_driveTable = nullptr;
    QLabel* m_usageLabel = nullptr;

    EngineClient* m_client = nullptr;
    QList<Drive> m_drives;
    int m_recordingCount = 0;
    qint64 m_recordingBytes = 0;
    bool m_haveTotals = false;
    int m_requestSerial = 0;
};

#endif // STORAGE_SETTINGS_PAGE_H
