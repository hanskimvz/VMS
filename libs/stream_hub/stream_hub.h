#ifndef STREAM_HUB_H
#define STREAM_HUB_H

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QMutex>
#include <QString>
#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include "media_frame.h"

// 카메라에서 받은 압축 패킷 하나. 한 번 복사해 만들고 구독자들이 참조로 함께 쓴다(구독자가 늘어도 복사는 늘지 않는다).
struct MediaPacket {
    quint8 track = 0;          // MediaTrackInfo::index
    bool video = false;
    bool keyframe = false;
    qint64 ptsUs = 0;
    qint64 wallClockMs = 0;    // 엔진이 받은 시각 (UTC ms)
    QByteArray payload;        // H.264/H.265 는 Annex B, 키프레임 앞에 파라미터 세트 포함
};
using MediaPacketPtr = std::shared_ptr<const MediaPacket>;

// 구독자에게 순서대로 전해지는 것 하나.
struct StreamItem {
    enum class Type {
        Tracks,   // 스트림 구성이 정해졌거나 바뀌었다 (카메라에 (다시) 붙음)
        State,    // "connecting" | "streaming" | "reconnecting"
        Packet,
        Closed,   // 스트림이 없어졌다 (카메라 삭제, 세션 재생성, 재생 오류). 이 뒤로는 아무것도 오지 않는다
        // 아래 둘은 재생(PlaybackFeed)에서만 나온다.
        Gap,      // 녹화가 없는 구간 [gapFromMs, gapToMs) 을 건너뛴다
        End       // 재생할 녹화가 더 없다. 탐색(seek)하면 다시 이어진다
    };
    Type type = Type::Packet;
    QList<MediaTrackInfo> tracks;
    QString state;
    QString error;
    MediaPacketPtr packet;
    quint8 flags = 0;          // MediaFrame::Discontinuity / CatchUp (Keyframe 은 packet 에서 온다)
    qint64 gapFromMs = 0;      // Gap: UTC ms
    qint64 gapToMs = 0;
};

class StreamHub;

// 구독 하나의 대기열. StreamHub::subscribe 가 만들어 주고, 받는 쪽(LiveChannel)이 take 로 꺼낸다.
// 받는 쪽이 느려 대기열이 MAX_QUEUE_BYTES 나 MAX_QUEUE_MS 를 넘으면 허브가 쌓인 패킷을 버리고
// 다음 키프레임부터 다시 넣는다(그 프레임에 Discontinuity 표시). 그래서 느린 구독자가 메모리를 먹지 않는다.
class StreamSubscription {
public:
    static constexpr qint64 MAX_QUEUE_BYTES = 4 * 1024 * 1024;
    static constexpr qint64 MAX_QUEUE_MS = 2000;

    // 꺼내기 시작할 때 부른다. 이 뒤에 들어오는 항목은 wake 를 다시 부른다.
    void beginDrain() { m_wakePosted.store(false); }
    QList<StreamItem> take(int maxItems);
    // 대기열이 넘쳐 버린 패킷 수 (누적).
    quint64 droppedPackets() const { return m_dropped.load(); }

private:
    friend class StreamHub;

    void push(const StreamItem& item);            // 허브 잠금 안에서
    void pushPacket(const MediaPacketPtr& packet, quint8 flags);
    void dropQueuedPackets();

    mutable QMutex m_mutex;
    std::deque<StreamItem> m_queue;
    qint64 m_queueBytes = 0;
    bool m_waitKeyframe = false;       // 다음 영상 키프레임까지 패킷을 받지 않는다
    bool m_markDiscontinuity = false;  // 다음에 넣는 패킷에 Discontinuity 를 붙인다
    std::atomic<bool> m_wakePosted{false};
    std::atomic<quint64> m_dropped{0};
    std::function<void()> m_wake;
    QString m_key;
};

// (카메라, 메인/서브) 스트림별 구독자 관리와 패킷 분배, 최근 GOP 보관.
//
//   넣는 쪽 (카메라 세션 스레드)   openStream → setState/setTracks → publish ... → closeStream
//   받는 쪽 (API 스레드)           subscribe → [wake] → StreamSubscription::take ... → unsubscribe
//
// publish 는 기다리지 않는다. 잠금 안에서 참조를 대기열에 넣고 wake 를 부를 뿐이다(녹화가 우선이다).
// 새 구독자는 보관해 둔 GOP(가장 최근 키프레임부터)를 먼저 받아 다음 키프레임을 기다리지 않고 화면이 나온다.
// 모든 함수는 어느 스레드에서 불러도 된다.
class StreamHub {
public:
    static constexpr qint64 MAX_GOP_BYTES = 8 * 1024 * 1024;

    StreamHub();
    ~StreamHub();

    static QString key(const QString& cameraId, bool subStream);

    void openStream(const QString& key);
    // 구독자에게 Closed 를 전하고 떼어 낸다.
    void closeStream(const QString& key, const QString& reason);
    bool hasStream(const QString& key) const;

    void setState(const QString& key, const QString& state, const QString& error = QString());
    // 카메라에 (다시) 붙어 트랙 구성을 알게 됐을 때. 보관한 GOP 는 버린다.
    void setTracks(const QString& key, const QList<MediaTrackInfo>& tracks);
    void publish(const QString& key, const MediaPacketPtr& packet);

    // wake 는 대기열에 새 항목이 생겼을 때 넣는 쪽 스레드에서 불린다. 그 안에서 받는 쪽 스레드로
    // 넘기는 일(queued 호출)만 해야 한다. 스트림이 없으면 nullptr.
    std::shared_ptr<StreamSubscription> subscribe(const QString& key, std::function<void()> wake);
    // 돌아온 뒤에는 wake 가 불리지 않는다.
    void unsubscribe(const std::shared_ptr<StreamSubscription>& subscription);

    int subscriberCount() const;
    int subscriberCount(const QString& key) const;

private:
    struct Stream {
        QList<MediaTrackInfo> tracks;
        QString state = "connecting";
        QString error;
        std::deque<MediaPacketPtr> gop;   // 가장 최근 영상 키프레임부터
        qint64 gopBytes = 0;
        bool gopValid = false;
        QList<std::shared_ptr<StreamSubscription>> subscribers;
    };

    static void notify(const std::shared_ptr<StreamSubscription>& subscription);

    mutable QMutex m_mutex;
    QHash<QString, Stream> m_streams;
};

#endif // STREAM_HUB_H
