#ifndef STORAGE_CLEANER_H
#define STORAGE_CLEANER_H

#include <QObject>
#include <QString>
#include <QTimer>
#include "recording_info.h"

class Database;

// 시스템 설정의 "Disk Allocation" 을 집행한다 (엔진에서 돈다).
//   - 보관 기간(retentionDays)이 지난 세그먼트는 지운다.
//   - 녹화 합계가 최대 용량(quotaGb)을 넘거나 드라이브 여유가 minFreeGb 아래로 내려가면,
//     overwriteOldest 가 켜져 있을 때 가장 오래된 세그먼트부터 지운다. 꺼져 있으면 경고만 남긴다.
// 닫힌 세그먼트(end_time 이 있는 행)만 지운다. 녹화 중인 파일은 건드리지 않는다.
// 설정은 돌 때마다 다시 읽으므로 엔진을 다시 시작하지 않아도 바뀐 한도가 반영된다.
class StorageCleaner : public QObject {
    Q_OBJECT

public:
    StorageCleaner(Database* database, const QString& storageRoot, QObject* parent = nullptr);

    // 바로 한 번 돌고, 그 뒤로 intervalSeconds 마다 돈다.
    void start(int intervalSeconds = 60);

public slots:
    // 한 번 검사한다. 지운 세그먼트 수를 돌려준다.
    int runOnce();

private:
    // 파일과 인덱스 행을 지운다. 파일을 지우지 못하면(재생 중 등) 행을 남기고 false.
    bool removeSegment(const RecordingInfo& rec, const char* reason);
    // 한도를 넘었으면 그 이유를, 아니면 빈 문자열을 돌려준다.
    QString limitExceeded(qint64 quotaBytes, qint64 minFreeBytes) const;

    Database* m_database;
    QString m_storageRoot;
    QTimer m_timer;
    bool m_warnedOverLimit = false;   // 같은 경고를 1분마다 되풀이하지 않는다
};

#endif // STORAGE_CLEANER_H
