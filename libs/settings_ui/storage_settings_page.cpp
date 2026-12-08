#include "storage_settings_page.h"
#include "app_settings.h"
#include "database.h"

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
#include <QStorageInfo>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {

QString formatSize(qint64 bytes) {
    return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat);
}

// 아직 없는 폴더는 QStorageInfo 가 볼륨을 찾지 못한다. 존재하는 가장 가까운 상위 폴더로 올라간다.
QStorageInfo volumeOf(const QString& path) {
    QDir dir(QDir::cleanPath(path));
    while (!dir.exists()) {
        if (!dir.cdUp()) {
            return QStorageInfo();
        }
    }
    return QStorageInfo(dir);
}

} // namespace

StorageSettingsPage::StorageSettingsPage(QWidget* parent)
    : SettingsPage(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(15);

    // --- Recording ---
    QGroupBox* recordGroup = createGroup(tr("Recording"), this);
    auto* recordForm = new QFormLayout(recordGroup);
    recordForm->setContentsMargins(15, 20, 15, 15);
    recordForm->setSpacing(10);

    auto* rootRow = new QHBoxLayout();
    m_rootEdit = new QLineEdit(recordGroup);
    auto* browseBtn = new QPushButton(tr("Browse..."), recordGroup);
    rootRow->addWidget(m_rootEdit, 1);
    rootRow->addWidget(browseBtn);
    recordForm->addRow(tr("Recording folder:"), rootRow);

    m_segmentMinutesSpin = new QSpinBox(recordGroup);
    m_segmentMinutesSpin->setRange(1, 60);
    m_segmentMinutesSpin->setSuffix(tr(" min"));
    m_segmentMinutesSpin->setToolTip(tr("Each camera's recording is split into files of this length."));
    recordForm->addRow(tr("Segment length:"), m_segmentMinutesSpin);

    recordForm->addRow(QString(), createHint(
        tr("Used by the recording engine (vms_engine.exe). The folder and segment length apply "
           "the next time the engine starts."), recordGroup));

    layout->addWidget(recordGroup);

    // --- Disk allocation ---
    QGroupBox* quotaGroup = createGroup(tr("Disk Allocation"), this);
    auto* quotaForm = new QFormLayout(quotaGroup);
    quotaForm->setContentsMargins(15, 20, 15, 15);
    quotaForm->setSpacing(10);

    m_quotaSpin = new QSpinBox(quotaGroup);
    m_quotaSpin->setRange(0, 100000);
    m_quotaSpin->setSuffix(tr(" GB"));
    m_quotaSpin->setSpecialValueText(tr("No limit"));
    m_quotaSpin->setToolTip(tr("Maximum disk space the recordings may use in total."));
    quotaForm->addRow(tr("Maximum space for recordings:"), m_quotaSpin);

    m_minFreeSpin = new QSpinBox(quotaGroup);
    m_minFreeSpin->setRange(0, 100000);
    m_minFreeSpin->setSuffix(tr(" GB"));
    m_minFreeSpin->setSpecialValueText(tr("Not checked"));
    m_minFreeSpin->setToolTip(tr("Free space to keep on the recording drive for other programs."));
    quotaForm->addRow(tr("Keep free on the drive:"), m_minFreeSpin);

    m_overwriteCheck = new QCheckBox(tr("When a limit above is reached, delete the oldest recordings"), quotaGroup);
    quotaForm->addRow(QString(), m_overwriteCheck);

    m_retentionSpin = new QSpinBox(quotaGroup);
    m_retentionSpin->setRange(0, 3650);
    m_retentionSpin->setSuffix(tr(" days"));
    m_retentionSpin->setSpecialValueText(tr("Keep forever"));
    m_retentionSpin->setToolTip(tr("Recordings older than this are deleted."));
    quotaForm->addRow(tr("Keep recordings for:"), m_retentionSpin);

    quotaForm->addRow(QString(), createHint(
        tr("The running engine checks these limits about once a minute. Without the delete option, "
           "reaching a limit only writes a warning to the engine log."), quotaGroup));

    layout->addWidget(quotaGroup);

    // --- Drives ---
    QGroupBox* driveGroup = createGroup(tr("Drives"), this);
    auto* driveLayout = new QVBoxLayout(driveGroup);
    driveLayout->setContentsMargins(15, 20, 15, 15);
    driveLayout->setSpacing(10);

    auto* usageRow = new QHBoxLayout();
    m_usageLabel = new QLabel(driveGroup);
    m_usageLabel->setWordWrap(true);
    auto* refreshBtn = new QPushButton(tr("Refresh"), driveGroup);
    usageRow->addWidget(m_usageLabel, 1);
    usageRow->addWidget(refreshBtn, 0, Qt::AlignTop);
    driveLayout->addLayout(usageRow);

    m_driveTable = new QTableWidget(driveGroup);
    m_driveTable->setColumnCount(6);
    m_driveTable->setHorizontalHeaderLabels(
        {tr("Drive"), tr("Name"), tr("File System"), tr("Total"), tr("Free"), tr("Used")});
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

void StorageSettingsPage::setDatabase(Database* database) {
    m_database = database;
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

bool StorageSettingsPage::validate(QString* error) {
    const QString root = m_rootEdit->text().trimmed();
    if (root.isEmpty() || !QDir::isAbsolutePath(root)) {
        *error = tr("The recording folder must be an absolute path, for example D:\\Recordings.");
        return false;
    }
    if (!QDir().mkpath(root)) {
        *error = tr("The recording folder could not be created:\n%1").arg(QDir::toNativeSeparators(root));
        return false;
    }

    const QStorageInfo volume = volumeOf(root);
    if (volume.isValid() && m_quotaSpin->value() > 0) {
        const qint64 quotaBytes = static_cast<qint64>(m_quotaSpin->value()) * 1024 * 1024 * 1024;
        if (quotaBytes > volume.bytesTotal()) {
            *error = tr("The maximum space for recordings (%1 GB) is larger than the drive itself (%2).")
                         .arg(m_quotaSpin->value())
                         .arg(formatSize(volume.bytesTotal()));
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
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Select Recording Folder"),
                                                          m_rootEdit->text().trimmed());
    if (!dir.isEmpty()) {
        m_rootEdit->setText(QDir::toNativeSeparators(dir));
        refreshDrives();
        emit changed();
    }
}

void StorageSettingsPage::refreshDrives() {
    const QStorageInfo recordVolume = volumeOf(m_rootEdit->text().trimmed());

    m_driveTable->setRowCount(0);
    const QList<QStorageInfo> volumes = QStorageInfo::mountedVolumes();
    for (const QStorageInfo& volume : volumes) {
        if (!volume.isValid() || !volume.isReady() || volume.bytesTotal() <= 0) {
            continue;
        }
        const int row = m_driveTable->rowCount();
        m_driveTable->insertRow(row);

        const bool isRecordDrive = recordVolume.isValid() && volume.rootPath() == recordVolume.rootPath();
        QString driveText = QDir::toNativeSeparators(volume.rootPath());
        if (isRecordDrive) {
            driveText += tr("  (recording)");
        }

        const qint64 total = volume.bytesTotal();
        const qint64 free = volume.bytesAvailable();
        const int usedPercent = static_cast<int>((total - free) * 100 / total);

        const QStringList cells = {driveText, volume.name(), QString::fromLatin1(volume.fileSystemType()),
                                   formatSize(total), formatSize(free)};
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
    if (recordVolume.isValid()) {
        lines << tr("Recording drive %1: %2 free of %3.")
                     .arg(QDir::toNativeSeparators(recordVolume.rootPath()),
                          formatSize(recordVolume.bytesAvailable()),
                          formatSize(recordVolume.bytesTotal()));
    } else {
        lines << tr("The drive of the recording folder was not found.");
    }
    if (m_database && m_database->isOpen()) {
        lines << tr("Indexed recordings: %1 segment(s), %2.")
                     .arg(m_database->recordingCount())
                     .arg(formatSize(m_database->totalRecordingSize()));
    }
    m_usageLabel->setText(lines.join("\n"));
}
