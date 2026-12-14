#include "storage_settings_page.h"
#include "app_settings.h"
#include "engine_client.h"

#include <QCheckBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QJsonArray>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {

QString formatSize(qint64 bytes) {
    return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat);
}

} // namespace

StorageSettingsPage::StorageSettingsPage(QWidget* parent)
    : SettingsPage(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(15);

    // --- Recording ---
    QGroupBox* recordGroup = createGroup(tr("storage_settings_page.recording"), this);
    auto* recordForm = new QFormLayout(recordGroup);
    recordForm->setContentsMargins(15, 20, 15, 15);
    recordForm->setSpacing(10);

    auto* rootRow = new QHBoxLayout();
    m_rootEdit = new QLineEdit(recordGroup);
    auto* browseBtn = new QPushButton(tr("storage_settings_page.browse"), recordGroup);
    rootRow->addWidget(m_rootEdit, 1);
    rootRow->addWidget(browseBtn);
    recordForm->addRow(tr("storage_settings_page.recording_folder_label"), rootRow);

    m_segmentMinutesSpin = new QSpinBox(recordGroup);
    m_segmentMinutesSpin->setRange(1, 60);
    m_segmentMinutesSpin->setSuffix(tr("storage_settings_page.minutes_suffix"));
    m_segmentMinutesSpin->setToolTip(tr("storage_settings_page.segment_length_hint"));
    recordForm->addRow(tr("storage_settings_page.segment_length_label"), m_segmentMinutesSpin);

    recordForm->addRow(QString(), createHint(
        tr("storage_settings_page.recording_hint"), recordGroup));

    layout->addWidget(recordGroup);

    // --- Disk allocation ---
    QGroupBox* quotaGroup = createGroup(tr("storage_settings_page.disk_allocation"), this);
    auto* quotaForm = new QFormLayout(quotaGroup);
    quotaForm->setContentsMargins(15, 20, 15, 15);
    quotaForm->setSpacing(10);

    m_quotaSpin = new QSpinBox(quotaGroup);
    m_quotaSpin->setRange(0, 100000);
    m_quotaSpin->setSuffix(tr("storage_settings_page.gb_suffix"));
    m_quotaSpin->setSpecialValueText(tr("storage_settings_page.no_limit"));
    m_quotaSpin->setToolTip(tr("storage_settings_page.quota_hint"));
    quotaForm->addRow(tr("storage_settings_page.quota_label"), m_quotaSpin);

    m_minFreeSpin = new QSpinBox(quotaGroup);
    m_minFreeSpin->setRange(0, 100000);
    m_minFreeSpin->setSuffix(tr("storage_settings_page.gb_suffix"));
    m_minFreeSpin->setSpecialValueText(tr("storage_settings_page.not_checked"));
    m_minFreeSpin->setToolTip(tr("storage_settings_page.min_free_hint"));
    quotaForm->addRow(tr("storage_settings_page.min_free_label"), m_minFreeSpin);

    m_overwriteCheck = new QCheckBox(tr("storage_settings_page.delete_oldest"), quotaGroup);
    quotaForm->addRow(QString(), m_overwriteCheck);

    m_retentionSpin = new QSpinBox(quotaGroup);
    m_retentionSpin->setRange(0, 3650);
    m_retentionSpin->setSuffix(tr("storage_settings_page.days_suffix"));
    m_retentionSpin->setSpecialValueText(tr("storage_settings_page.keep_forever"));
    m_retentionSpin->setToolTip(tr("storage_settings_page.retention_hint"));
    quotaForm->addRow(tr("storage_settings_page.retention_label"), m_retentionSpin);

    quotaForm->addRow(QString(), createHint(
        tr("storage_settings_page.allocation_hint"), quotaGroup));

    layout->addWidget(quotaGroup);

    // --- Drives ---
    QGroupBox* driveGroup = createGroup(tr("storage_settings_page.drives"), this);
    auto* driveLayout = new QVBoxLayout(driveGroup);
    driveLayout->setContentsMargins(15, 20, 15, 15);
    driveLayout->setSpacing(10);

    auto* usageRow = new QHBoxLayout();
    m_usageLabel = new QLabel(driveGroup);
    m_usageLabel->setWordWrap(true);
    auto* refreshBtn = new QPushButton(tr("common.refresh"), driveGroup);
    usageRow->addWidget(m_usageLabel, 1);
    usageRow->addWidget(refreshBtn, 0, Qt::AlignTop);
    driveLayout->addLayout(usageRow);

    m_driveTable = new QTableWidget(driveGroup);
    m_driveTable->setColumnCount(6);
    m_driveTable->setHorizontalHeaderLabels(
        {tr("storage_settings_page.drive"), tr("common.name"), tr("storage_settings_page.file_system"), tr("storage_settings_page.total"), tr("storage_settings_page.free"), tr("storage_settings_page.used")});
    m_driveTable->setSelectionMode(QAbstractItemView::NoSelection);
    m_driveTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_driveTable->setFocusPolicy(Qt::NoFocus);
    m_driveTable->verticalHeader()->setVisible(false);
    m_driveTable->horizontalHeader()->setStretchLastSection(true);
    m_driveTable->setColumnWidth(0, 140);
    m_driveTable->setColumnWidth(1, 150);
    m_driveTable->setColumnWidth(2, 100);
    m_driveTable->setColumnWidth(3, 100);
    m_driveTable->setColumnWidth(4, 100);
    m_driveTable->setMinimumHeight(190);
    driveLayout->addWidget(m_driveTable, 1);

    layout->addWidget(driveGroup, 1);

    connect(browseBtn, &QPushButton::clicked, this, &StorageSettingsPage::onBrowse);
    connect(refreshBtn, &QPushButton::clicked, this, &StorageSettingsPage::refreshDrives);
    connect(m_rootEdit, &QLineEdit::textEdited, this, &SettingsPage::changed);
    connect(m_rootEdit, &QLineEdit::editingFinished, this, &StorageSettingsPage::refreshDrives);
    connect(m_segmentMinutesSpin, &QSpinBox::valueChanged, this, &SettingsPage::changed);
    connect(m_quotaSpin, &QSpinBox::valueChanged, this, &SettingsPage::changed);
    connect(m_minFreeSpin, &QSpinBox::valueChanged, this, &SettingsPage::changed);
    connect(m_retentionSpin, &QSpinBox::valueChanged, this, &SettingsPage::changed);
    connect(m_overwriteCheck, &QCheckBox::toggled, this, &SettingsPage::changed);
}

void StorageSettingsPage::setEngineClient(EngineClient* client) {
    m_client = client;
    refreshDrives();
}

void StorageSettingsPage::load(const AppSettings& settings) {
    m_rootEdit->setText(QDir::toNativeSeparators(settings.storageRoot()));
    m_segmentMinutesSpin->setValue(qMax(1, settings.segmentSeconds() / 60));
    m_quotaSpin->setValue(settings.quotaGb());
    m_minFreeSpin->setValue(settings.minFreeGb());
    m_retentionSpin->setValue(settings.retentionDays());
    m_overwriteCheck->setChecked(settings.overwriteOldest());
    refreshDrives();
}

int StorageSettingsPage::recordDriveIndex() const {
    // 녹화 폴더는 엔진 PC 의 경로다. 엔진이 알려 준 드라이브 중에서 경로가 가장 길게 맞는 것을 고른다.
    const QString root = QDir::fromNativeSeparators(m_rootEdit->text().trimmed());
    int best = -1;
    for (int i = 0; i < m_drives.size(); ++i) {
        const QString& path = m_drives[i].path;
        if (!path.isEmpty() && root.startsWith(path, Qt::CaseInsensitive)
            && (best < 0 || path.size() > m_drives[best].path.size())) {
            best = i;
        }
    }
    return best;
}

bool StorageSettingsPage::validate(QString* error) {
    // 폴더를 만들 수 있는지는 엔진이 자기 PC 에서 확인한다 (invalid_storage_root).
    const QString root = m_rootEdit->text().trimmed();
    if (root.isEmpty() || !QDir::isAbsolutePath(root)) {
        *error = tr("storage_settings_page.folder_not_absolute");
        return false;
    }
    const int drive = recordDriveIndex();
    if (drive >= 0 && m_quotaSpin->value() > 0) {
        const qint64 quotaBytes = static_cast<qint64>(m_quotaSpin->value()) * 1024 * 1024 * 1024;
        if (quotaBytes > m_drives[drive].totalBytes) {
            *error = tr("storage_settings_page.quota_larger_than_drive")
                         .arg(m_quotaSpin->value())
                         .arg(formatSize(m_drives[drive].totalBytes));
            return false;
        }
    }
    return true;
}

void StorageSettingsPage::save(AppSettings& settings) {
    settings.setStorageRoot(QDir::fromNativeSeparators(m_rootEdit->text().trimmed()));
    settings.setSegmentSeconds(m_segmentMinutesSpin->value() * 60);
    settings.setQuotaGb(m_quotaSpin->value());
    settings.setMinFreeGb(m_minFreeSpin->value());
    settings.setRetentionDays(m_retentionSpin->value());
    settings.setOverwriteOldest(m_overwriteCheck->isChecked());
}

void StorageSettingsPage::onBrowse() {
    // 이 대화상자는 이 PC 의 폴더를 보여 준다. 엔진이 다른 PC 에 있으면 경로를 직접 입력해야 한다.
    const QString dir = QFileDialog::getExistingDirectory(this, tr("storage_settings_page.select_recording_folder"),
                                                          m_rootEdit->text().trimmed());
    if (!dir.isEmpty()) {
        m_rootEdit->setText(QDir::toNativeSeparators(dir));
        showDrives();
        emit changed();
    }
}

void StorageSettingsPage::refreshDrives() {
    if (!m_client || !m_client->isConnected()) {
        ++m_requestSerial;
        m_drives.clear();
        m_haveTotals = false;
        showDrives();
        return;
    }
    showDrives();   // 폴더 칸이 바뀌었을 수 있다. 가진 목록으로 먼저 그린다
    const int serial = ++m_requestSerial;
    m_client->get("/system/storage", QUrlQuery(), this, [this, serial](const ApiResult& result) {
        if (serial != m_requestSerial) {
            return;
        }
        if (!result.ok) {
            qWarning() << "Storage: cannot read the engine drives:" << result.errorCode << result.errorMessage;
            return;
        }
        m_drives.clear();
        const QJsonArray drives = result.body.value("drives").toArray();
        for (const QJsonValue& value : drives) {
            const QJsonObject json = value.toObject();
            Drive drive;
            drive.path = json.value("path").toString();
            drive.name = json.value("name").toString();
            drive.fileSystem = json.value("fileSystem").toString();
            drive.totalBytes = static_cast<qint64>(json.value("totalBytes").toDouble());
            drive.freeBytes = static_cast<qint64>(json.value("freeBytes").toDouble());
            m_drives.append(drive);
        }
        m_recordingCount = result.body.value("recordingCount").toInt();
        m_recordingBytes = static_cast<qint64>(result.body.value("recordingBytes").toDouble());
        m_haveTotals = true;
        showDrives();
    });
}

void StorageSettingsPage::showDrives() {
    const int recordDrive = recordDriveIndex();

    m_driveTable->setRowCount(0);
    for (int i = 0; i < m_drives.size(); ++i) {
        const Drive& drive = m_drives[i];
        if (drive.totalBytes <= 0) {
            continue;
        }
        const int row = m_driveTable->rowCount();
        m_driveTable->insertRow(row);

        const bool isRecordDrive = (i == recordDrive);
        QString driveText = QDir::toNativeSeparators(drive.path);
        if (isRecordDrive) {
            driveText += tr("storage_settings_page.recording_drive_suffix");
        }
        const int usedPercent = static_cast<int>((drive.totalBytes - drive.freeBytes) * 100 / drive.totalBytes);

        const QStringList cells = {driveText, drive.name, drive.fileSystem,
                                   formatSize(drive.totalBytes), formatSize(drive.freeBytes)};
        for (int col = 0; col < cells.size(); ++col) {
            auto* item = new QTableWidgetItem(cells[col]);
            if (isRecordDrive) {
                item->setForeground(QColor("#4da6ff"));
            }
            m_driveTable->setItem(row, col, item);
        }

        auto* bar = new QProgressBar(m_driveTable);
        bar->setRange(0, 100);
        bar->setValue(usedPercent);
        bar->setFormat("%p%");
        bar->setAlignment(Qt::AlignCenter);
        // 거의 찬 드라이브는 색으로 알린다.
        bar->setStyleSheet(QString(
            "QProgressBar { border: 1px solid #3a3a3a; background: #1e1e1e; color: white; } "
            "QProgressBar::chunk { background-color: %1; }")
            .arg(usedPercent >= 90 ? "#c0392b" : "#2a82da"));
        m_driveTable->setCellWidget(row, 5, bar);
    }

    QStringList lines;
    if (recordDrive >= 0) {
        lines << tr("storage_settings_page.recording_drive_status")
                     .arg(QDir::toNativeSeparators(m_drives[recordDrive].path),
                          formatSize(m_drives[recordDrive].freeBytes),
                          formatSize(m_drives[recordDrive].totalBytes));
    } else {
        lines << tr("storage_settings_page.recording_drive_not_found");
    }
    if (m_haveTotals) {
        lines << tr("storage_settings_page.indexed_recordings")
                     .arg(m_recordingCount)
                     .arg(formatSize(m_recordingBytes));
    }
    m_usageLabel->setText(lines.join("\n"));
}
