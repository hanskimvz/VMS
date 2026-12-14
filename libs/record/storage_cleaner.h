#ifndef STORAGE_CLEANER_H
#define STORAGE_CLEANER_H

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>
#include "camera_event.h"
#include "recording_info.h"

class EventStore;
class RecordingStore;

// 시스템 설정의 "Disk Allocation" 을 집행한다 (엔진에서 돈다).
//   - 보관 기간(retentionDays)이 지난 세그먼트는 지운다.
//   - 녹화 합계가 최대 용량(quotaGb)을 넘거나 드라이브 여유가 minFreeGb 아래로 내려가면,
//     overwriteOldest 가 켜져 있을 때 가장 오래된 세그먼트부터 지운다. 꺼져 있으면 경고만 남긴다.
// 닫힌 세그먼트(end_time 이 있는 행)만 지운다. 녹화 중인 파일은 건드리지 않는다.
// 설정은 돌 때마다 다시 읽으므로 엔진을 다시 시작하지 않아도 바뀐 한도가 반영된다.
//
// 이벤트(camera_events)도 여기서 정리한다 (setEventStore 를 준 경우, 시작할 때와 그 뒤로 한 시간마다):
//   - AI 분석이 만든 이벤트(topic "ai:..."): 캡처와 같은 analysis/retentionDays 가 지나면 지운다 (가리키는 캡처도 그때 지워진다).
//   - 카메라가 보낸 이벤트: 남아 있는 가장 오래된 녹화보다 오래되면 지운다 (볼 녹화가 없는 타임라인 표시는 쓸모가 없다).
//     녹화가 하나도 없으면 AI 이벤트와 같은 기간을 쓴다.
class StorageCleaner : public QObject {
    Q_OBJECT

public:
    StorageCleaner(RecordingStore* database, const QString& storageRoot, QObject* parent = nullptr);

    // 바로 한 번 돌고, 그 뒤로 intervalSeconds 마다 돈다.
    void start(int intervalSeconds = 60);
    // start() 앞에 부른다. events 는 이 객체보다 오래 살아야 한다.
    void setEventStore(EventStore* events) { m_events = events; }
    quint64 removedEventCount() const { return m_removedEvents; }

signals:
    // 저장 공간 한도에 걸려 더 지울 수 없게 됐거나("sys:Storage/Full", data = 사유), 다시 한도 안으로 들어왔다
    // ("sys:Storage/Recovered"). camera_events 에 cameraId 없이 저장한 뒤에 낸다 (엔진이 event.camera 로 알린다).
    void systemEventStored(const CameraEvent& event);

public slots:
    // 한 번 검사한다. 지운 세그먼트 수를 돌려준다.
    int runOnce();

private:
    // 파일과 인덱스 행을 지운다. 파일을 지우지 못하면(재생 중 등) 행을 남기고 false.
    bool removeSegment(const RecordingInfo& rec, const char* reason);
    void purgeEvents();
    // 한도에 걸린 상태가 바뀌면 로그와 이벤트로 남긴다 (같은 경고를 1분마다 되풀이하지 않는다).
    void setOverLimit(bool over, const QString& text);
    // 한도를 넘었으면 그 이유를, 아니면 빈 문자열을 돌려준다.
    QString limitExceeded(qint64 quotaBytes, qint64 minFreeBytes) const;

    RecordingStore* m_database;
    EventStore* m_events = nullptr;
    QElapsedTimer m_clock;
    qint64 m_eventPurgeAtMs = 0;      // 이 시각(m_clock)부터 이벤트 정리를 다시 한다
    quint64 m_removedEvents = 0;
    QString m_storageRoot;
    QTimer m_timer;
    bool m_warnedOverLimit = false;   // 같은 경고를 1분마다 되풀이하지 않는다
};

#endif // STORAGE_CLEANER_H
