#ifndef PLAYBACK_SESSION_H
#define PLAYBACK_SESSION_H

#include <QList>
#include <QMutex>
#include <QString>
#include <QThread>
#include <QWaitCondition>
#include <atomic>
#include <deque>
#include <optional>
#include "playback_feed.h"

extern "C" {
#include <libavcodec/bsf.h>
#include <libavformat/avformat.h>
}

// 카메라 한 대의 녹화를 어느 시각부터 읽어 내보내는 재생 세션 (doc/engine-architecture.md 7.2절).
// 작업 스레드 하나가
//   세그먼트 찾기 → 파일 열기 → (탐색) → 패킷 읽기 → Annex B 변환 → 속도에 맞춰 대기열에 넣기
// 를 되풀이한다. 디코드하지 않는다. 세그먼트 끝에서는 다음 세그먼트로 넘어가고, 녹화가 없는 구간은
// Gap 을 알리고 건너뛰며, 더 없으면 End 를 알리고 탐색을 기다린다.
//
// 시각은 모두 UTC 밀리초다. 프레임의 실제 시각(wallClock)은 "세그먼트 시작 시각 + 파일 안의 pts" 이다
// (SegmentWriter 가 파일마다 타임스탬프를 0 부터 다시 매긴다).
//
// 속도: 2배 이하는 모든 프레임을, 4배 이상은 영상 키프레임만 보낸다. 보내는 시점을 여기서 맞추므로
// 받는 쪽은 오는 대로 보여 주면 된다. (설계의 "1초 분량 미리 보내기"는 하지 않는다.)
// 탐색 직후 키프레임부터 요청 시각까지의 프레임은 CatchUp 표시를 붙여 기다리지 않고 보낸다.
class PlaybackSession : public PlaybackFeed {
    Q_OBJECT

public:
    struct Segment {
        QString path;
        qint64 startMs = 0;
        qint64 endMs = -1;      // -1: 아직 녹화 중
    };

    static constexpr int MAX_QUEUE_ITEMS = 60;
    static constexpr qint64 MAX_QUEUE_BYTES = 8 * 1024 * 1024;
    // 다음 세그먼트가 이만큼 넘게 떨어져 있으면 녹화가 없는 구간으로 본다.
    static constexpr qint64 GAP_THRESHOLD_MS = 1500;

    PlaybackSession(const QString& cameraId, qint64 startMs, double speed, QObject* parent = nullptr);
    ~PlaybackSession() override;

    void begin() override;
    void end() override;
    void setWake(std::function<void()> wake) override;
    void beginDrain() override { m_wakePosted.store(false); }
    QList<StreamItem> take(int maxItems) override;

    void seek(qint64 wallClockMs) override;
    void setSpeed(double speed) override;
    void pause() override;
    void resume() override;
    void step() override;

    // segmentsRequested 의 답. 메인 스레드에서 부른다.
    void supplySegments(const QList<Segment>& segments);

signals:
    // fromMs 에 걸쳐 있거나 그 뒤에 시작하는 세그먼트를 달라. 작업 스레드에서 낸다.
    void segmentsRequested(qint64 fromMs);

private:
    void run();
    // 처리할 명령(탐색)이 있었으면 true. 그러면 읽던 것을 버리고 처음부터 다시 판단한다.
    bool applyCommands();
    bool openNext();
    bool openFile(const Segment& segment);
    void closeFile();
    void readOne();
    // 대기열에 자리가 날 때까지 기다렸다가 넣는다. 중단이나 탐색이 끼어들면 넣지 않고 false.
    bool push(StreamItem item);
    void pushNow(StreamItem item);   // 기다리지 않는다 (알림용)
    // dueMs(작업 스레드의 시계) 까지 기다린다. 중단이나 명령이 끼어들면 false.
    bool waitUntil(qint64 dueMs);
    bool interrupted() const;        // m_mutex 를 잡고 부른다
    void notifyConsumer();

    const QString m_cameraId;
    QThread* m_thread = nullptr;

    // --- m_mutex 로 지키는 것 ---
    mutable QMutex m_mutex;
    QWaitCondition m_cond;
    std::deque<StreamItem> m_queue;
    qint64 m_queueBytes = 0;
    bool m_abort = false;
    std::optional<qint64> m_pendingSeek;
    double m_speed = 1.0;
    bool m_speedChanged = false;
    bool m_paused = false;
    int m_steps = 0;
    bool m_segmentsPending = false;
    QList<Segment> m_supplied;
    std::function<void()> m_wake;
    std::atomic<bool> m_wakePosted{false};

    // --- 작업 스레드만 쓰는 것 ---
    qint64 m_position = 0;            // 다음에 보낼 시각
    bool m_ended = false;
    QList<Segment> m_segments;        // 앞으로 읽을 후보 (시작 시각 순)
    Segment m_current;
    AVFormatContext* m_input = nullptr;
    AVBSFContext* m_bsf = nullptr;
    AVPacket* m_packet = nullptr;
    int m_videoIndex = -1;
    int m_audioIndex = -1;
    QString m_sentVideoSignature;     // 마지막으로 알린 트랙 구성. 달라지면 Tracks 를 다시 보낸다
    bool m_discontinuity = true;      // 다음 영상 프레임에 Discontinuity 를 붙인다
    bool m_waitKeyframe = true;
    double m_runSpeed = 1.0;
    // 속도 조절의 기준점: 이 실제 시각(m_clockWallMs)의 프레임을 작업 스레드 시계의 m_clockRealMs 에 보냈다.
    bool m_clockValid = false;
    qint64 m_clockWallMs = 0;
    qint64 m_clockRealMs = 0;
    // 연결 안에서 pts 가 이어지게 하는 값.
    qint64 m_ptsBaseUs = 0;
    qint64 m_lastPtsUs = 0;
    bool m_ptsStarted = false;
    qint64 m_ptsOriginUs = 0;
};

#endif // PLAYBACK_SESSION_H
