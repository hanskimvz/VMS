#include "playback_service.h"

#include <QDateTime>
#include <QPointer>
#include <QTimeZone>

#include "recording_store.h"
#include "playback_session.h"

PlaybackService::PlaybackService(RecordingStore* database, QObject* parent)
    : QObject(parent)
    , m_database(database)
{
}

PlaybackFeed* PlaybackService::createFeed(const QString& cameraId, qint64 startMs, double speed) {
    if (m_sessions >= MAX_SESSIONS) {
        return nullptr;
    }
    auto* session = new PlaybackSession(cameraId, startMs, speed);
    ++m_sessions;
    connect(session, &QObject::destroyed, this, [this]() { --m_sessions; });

    // 세션의 작업 스레드가 내는 시그널이다. 메인 스레드에서 DB 를 읽어 답한다.
    connect(session, &PlaybackSession::segmentsRequested, this,
        [this, cameraId, guard = QPointer<PlaybackSession>(session)](qint64 fromMs) {
            if (!guard) {
                return;
            }
            const QList<RecordingInfo> rows = m_database->nextRecordings(
                cameraId, QDateTime::fromMSecsSinceEpoch(fromMs, QTimeZone::UTC), SEGMENT_BATCH);
            QList<PlaybackSession::Segment> segments;
            for (const RecordingInfo& row : rows) {
                PlaybackSession::Segment segment;
                segment.path = row.filePath;
                segment.startMs = row.startTime.toMSecsSinceEpoch();
                segment.endMs = row.endTime.isValid() ? row.endTime.toMSecsSinceEpoch() : -1;
                segments.append(segment);
            }
            guard->supplySegments(segments);
        }, Qt::QueuedConnection);
    return session;
}
