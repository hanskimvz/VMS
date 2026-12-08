#include "storage_cleaner.h"
#include "app_settings.h"
#include "database.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStorageInfo>

namespace {

const qint64 kGb = 1024LL * 1024 * 1024;
const int kBatch = 20;

} // namespace

StorageCleaner::StorageCleaner(Database* database, const QString& storageRoot, QObject* parent)
    : QObject(parent)
    , m_database(database)
    , m_storageRoot(storageRoot)
{
    connect(&m_timer, &QTimer::timeout, this, &StorageCleaner::runOnce);
}

void StorageCleaner::start(int intervalSeconds) {
    runOnce();
    m_timer.start(qMax(10, intervalSeconds) * 1000);
}

bool StorageCleaner::removeSegment(const RecordingInfo& rec, const char* reason) {
    if (QFile::exists(rec.filePath) && !QFile::remove(rec.filePath)) {
        qWarning().noquote() << "StorageCleaner: could not delete" << rec.filePath << "(in use?)";
        return false;
    }

    // --dump-metadata 로 만든 곁 파일(.meta)과, 비게 된 날짜 폴더도 정리한다. rmdir 은 빈 폴더일 때만 성공한다.
    QString metaPath = rec.filePath;
    if (metaPath.endsWith(".mkv")) {
        metaPath.replace(metaPath.size() - 4, 4, ".meta");
        QFile::remove(metaPath);
    }
    const QDir dayDir = QFileInfo(rec.filePath).absoluteDir();
    QDir().rmdir(dayDir.absolutePath());

    m_database->removeRecording(rec.id);
    qInfo().noquote() << QString("StorageCleaner: deleted %1 (%2, %3 MB, started %4)")
        .arg(rec.filePath, reason)
        .arg(rec.fileSize / (1024 * 1024))
        .arg(rec.startTime.toString(Qt::ISODate));
    return true;
}

QString StorageCleaner::limitExceeded(qint64 quotaBytes, qint64 minFreeBytes) const {
    if (quotaBytes > 0) {
        const qint64 used = m_database->totalRecordingSize();
        if (used > quotaBytes) {
            return QString("recordings use %1 GB, limit is %2 GB")
                .arg(used / double(kGb), 0, 'f', 1).arg(quotaBytes / kGb);
        }
    }
    if (minFreeBytes > 0) {
        const QStorageInfo volume(m_storageRoot);   // 만들 때마다 현재 값을 읽는다
        if (volume.isValid() && volume.isReady() && volume.bytesAvailable() < minFreeBytes) {
            return QString("drive %1 has %2 GB free, should keep %3 GB")
                .arg(volume.rootPath())
                .arg(volume.bytesAvailable() / double(kGb), 0, 'f', 1).arg(minFreeBytes / kGb);
        }
    }
    return QString();
}

int StorageCleaner::runOnce() {
    if (!m_database || !m_database->isOpen()) {
        return 0;
    }

    const AppSettings settings;
    int deleted = 0;

    // 1. 보관 기간이 지난 세그먼트
    if (settings.retentionDays() > 0) {
        const QDateTime cutoff = QDateTime::currentDateTimeUtc().addDays(-settings.retentionDays());
        while (true) {
            const QList<RecordingInfo> batch = m_database->getOldestRecordings(kBatch, cutoff);
            int removed = 0;
            for (const RecordingInfo& rec : batch) {
                removed += removeSegment(rec, "older than the retention period") ? 1 : 0;
            }
            deleted += removed;
            if (removed == 0 || batch.size() < kBatch) {
                break;   // 더 없거나, 남은 것은 지금 지울 수 없는 파일이다
            }
        }
    }

    // 2. 용량 한도
    const qint64 quotaBytes = settings.quotaGb() * kGb;
    const qint64 minFreeBytes = settings.minFreeGb() * kGb;
    QString reason = limitExceeded(quotaBytes, minFreeBytes);
    if (reason.isEmpty()) {
        m_warnedOverLimit = false;
        return deleted;
    }

    if (!settings.overwriteOldest()) {
        if (!m_warnedOverLimit) {
            qWarning().noquote() << "StorageCleaner: storage limit reached (" + reason + "). "
                                    "Deleting the oldest recordings is turned off in System Settings, "
                                    "so nothing is deleted.";
            m_warnedOverLimit = true;
        }
        return deleted;
    }

    while (!reason.isEmpty()) {
        const QList<RecordingInfo> batch = m_database->getOldestRecordings(kBatch);
        int removed = 0;
        for (const RecordingInfo& rec : batch) {
            removed += removeSegment(rec, "storage limit") ? 1 : 0;
            reason = limitExceeded(quotaBytes, minFreeBytes);
            if (reason.isEmpty()) {
                break;
            }
        }
        deleted += removed;
        if (removed == 0) {
            // 지울 닫힌 세그먼트가 없다. 드라이브를 채운 것이 녹화가 아니거나, 파일이 모두 사용 중이다.
            if (!m_warnedOverLimit) {
                qWarning().noquote() << "StorageCleaner: storage limit reached (" + reason + ") "
                                        "but there is no finished recording left to delete.";
                m_warnedOverLimit = true;
            }
            break;
        }
    }
    if (reason.isEmpty()) {
        m_warnedOverLimit = false;
    }
    return deleted;
}
