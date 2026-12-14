#ifndef PLAYBACK_SERVICE_H
#define PLAYBACK_SERVICE_H

#include <QObject>
#include <QString>

class RecordingStore;
class PlaybackFeed;

// 재생 세션을 만들어 주고, 세션이 다음에 읽을 세그먼트를 물으면 DB 에서 찾아 답한다.
// DB 연결은 메인 스레드의 것이라 세션의 작업 스레드가 직접 쓰지 못한다. 그래서 질의는 여기(메인)에서 한다.
// 메인 스레드에서만 쓴다. database 는 이 객체보다 오래 살아야 한다.
class PlaybackService : public QObject {
    Q_OBJECT

public:
    static constexpr int MAX_SESSIONS = 16;
    static constexpr int SEGMENT_BATCH = 32;   // 한 번에 답하는 세그먼트 수

    explicit PlaybackService(RecordingStore* database, QObject* parent = nullptr);

    // cameraId 의 녹화를 startMs(UTC ms)부터 재생하는 세션. 부른 쪽이 소유한다(지우면 끝난다).
    // 동시 세션이 MAX_SESSIONS 에 닿았으면 nullptr.
    PlaybackFeed* createFeed(const QString& cameraId, qint64 startMs, double speed);

    int sessionCount() const { return m_sessions; }

private:
    RecordingStore* m_database;
    int m_sessions = 0;
};

#endif // PLAYBACK_SERVICE_H
