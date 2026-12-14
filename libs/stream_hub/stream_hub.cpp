#include "stream_hub.h"

#include <QMutexLocker>

// ---------------------------------------------------------------------------------------------
// StreamSubscription

QList<StreamItem> StreamSubscription::take(int maxItems) {
    QList<StreamItem> items;
    QMutexLocker lock(&m_mutex);
    while (!m_queue.empty() && items.size() < maxItems) {
        if (m_queue.front().packet) {
            m_queueBytes -= m_queue.front().packet->payload.size();
        }
        items.append(std::move(m_queue.front()));
        m_queue.pop_front();
    }
    return items;
}

void StreamSubscription::push(const StreamItem& item) {
    QMutexLocker lock(&m_mutex);
    m_queue.push_back(item);
}

void StreamSubscription::dropQueuedPackets() {
    // 트랙·상태 알림은 남긴다. 순서가 바뀌어도 뜻이 달라지지 않는다.
    quint64 dropped = 0;
    for (auto it = m_queue.begin(); it != m_queue.end();) {
        if (it->type == StreamItem::Type::Packet) {
            it = m_queue.erase(it);
            ++dropped;
        } else {
            ++it;
        }
    }
    m_queueBytes = 0;
    m_dropped.fetch_add(dropped);
}

void StreamSubscription::pushPacket(const MediaPacketPtr& packet, quint8 flags) {
    QMutexLocker lock(&m_mutex);

    const bool catchUp = flags & MediaFrame::CatchUp;
    if (!catchUp) {
        // 받는 쪽이 밀렸는지: 쌓인 양, 또는 가장 오래된 "실시간" 패킷의 나이.
        // 따라잡기용 GOP 는 원래 과거의 것이라 나이 계산에서 뺀다.
        bool overflow = m_queueBytes + packet->payload.size() > MAX_QUEUE_BYTES;
        if (!overflow) {
            for (const StreamItem& queued : m_queue) {
                if (queued.type == StreamItem::Type::Packet && !(queued.flags & MediaFrame::CatchUp)) {
                    overflow = packet->wallClockMs - queued.packet->wallClockMs > MAX_QUEUE_MS;
                    break;
                }
            }
        }
        if (overflow) {
            dropQueuedPackets();
            m_waitKeyframe = true;
            m_markDiscontinuity = true;
        }
        if (m_waitKeyframe) {
            if (!(packet->video && packet->keyframe)) {
                m_dropped.fetch_add(1);
                return;
            }
            m_waitKeyframe = false;
        }
    }

    StreamItem item;
    item.type = StreamItem::Type::Packet;
    item.packet = packet;
    item.flags = flags;
    if (m_markDiscontinuity) {
        item.flags |= MediaFrame::Discontinuity;
        m_markDiscontinuity = false;
    }
    m_queueBytes += packet->payload.size();
    m_queue.push_back(std::move(item));
}

// ---------------------------------------------------------------------------------------------
// StreamHub

StreamHub::StreamHub() = default;

StreamHub::~StreamHub() {
    QMutexLocker lock(&m_mutex);
    for (Stream& stream : m_streams) {
        for (const auto& subscription : std::as_const(stream.subscribers)) {
            QMutexLocker subLock(&subscription->m_mutex);
            subscription->m_wake = nullptr;
        }
    }
}

QString StreamHub::key(const QString& cameraId, bool subStream) {
    return cameraId + (subStream ? QStringLiteral("/sub") : QStringLiteral("/main"));
}

void StreamHub::notify(const std::shared_ptr<StreamSubscription>& subscription) {
    if (!subscription->m_wakePosted.exchange(true) && subscription->m_wake) {
        subscription->m_wake();
    }
}

void StreamHub::openStream(const QString& key) {
    QMutexLocker lock(&m_mutex);
    if (!m_streams.contains(key)) {
        m_streams.insert(key, Stream());
    }
}

void StreamHub::closeStream(const QString& key, const QString& reason) {
    QMutexLocker lock(&m_mutex);
    auto it = m_streams.find(key);
    if (it == m_streams.end()) {
        return;
    }
    StreamItem item;
    item.type = StreamItem::Type::Closed;
    item.error = reason;
    for (const auto& subscription : std::as_const(it->subscribers)) {
        subscription->push(item);
        notify(subscription);
        // 더는 넣을 것이 없다. 받는 쪽은 남은 항목을 꺼낸 뒤 Closed 를 보고 정리한다.
        QMutexLocker subLock(&subscription->m_mutex);
        subscription->m_wake = nullptr;
    }
    m_streams.erase(it);
}

bool StreamHub::hasStream(const QString& key) const {
    QMutexLocker lock(&m_mutex);
    return m_streams.contains(key);
}

void StreamHub::setState(const QString& key, const QString& state, const QString& error) {
    QMutexLocker lock(&m_mutex);
    auto it = m_streams.find(key);
    if (it == m_streams.end()) {
        return;
    }
    it->state = state;
    it->error = error;
    if (state != "streaming") {
        // 끊겼다. 옛 GOP 로 새 구독자의 화면을 띄우면 멈춘 그림이 살아 있는 것처럼 보인다.
        it->gop.clear();
        it->gopBytes = 0;
        it->gopValid = false;
    }
    StreamItem item;
    item.type = StreamItem::Type::State;
    item.state = state;
    item.error = error;
    for (const auto& subscription : std::as_const(it->subscribers)) {
        subscription->push(item);
        notify(subscription);
    }
}

void StreamHub::setTracks(const QString& key, const QList<MediaTrackInfo>& tracks) {
    QMutexLocker lock(&m_mutex);
    auto it = m_streams.find(key);
    if (it == m_streams.end()) {
        return;
    }
    it->tracks = tracks;
    it->gop.clear();
    it->gopBytes = 0;
    it->gopValid = false;

    StreamItem item;
    item.type = StreamItem::Type::Tracks;
    item.tracks = tracks;
    for (const auto& subscription : std::as_const(it->subscribers)) {
        {
            // 새 접속의 첫 프레임은 앞의 것과 이어지지 않는다. 키프레임부터 다시 시작한다.
            QMutexLocker subLock(&subscription->m_mutex);
            subscription->dropQueuedPackets();
            subscription->m_waitKeyframe = true;
            subscription->m_markDiscontinuity = true;
        }
        subscription->push(item);
        notify(subscription);
    }
}

void StreamHub::publish(const QString& key, const MediaPacketPtr& packet) {
    QMutexLocker lock(&m_mutex);
    auto it = m_streams.find(key);
    if (it == m_streams.end()) {
        return;
    }
    Stream& stream = *it;

    if (packet->video && packet->keyframe) {
        stream.gop.clear();
        stream.gopBytes = 0;
        stream.gopValid = true;
    }
    if (stream.gopValid) {
        stream.gop.push_back(packet);
        stream.gopBytes += packet->payload.size();
        if (stream.gopBytes > MAX_GOP_BYTES) {
            // 키프레임 간격이 너무 길다. 보관을 포기하고 다음 키프레임부터 다시 모은다.
            stream.gop.clear();
            stream.gopBytes = 0;
            stream.gopValid = false;
        }
    }

    for (const auto& subscription : std::as_const(stream.subscribers)) {
        subscription->pushPacket(packet, 0);
        notify(subscription);
    }
}

std::shared_ptr<StreamSubscription> StreamHub::subscribe(const QString& key, std::function<void()> wake) {
    QMutexLocker lock(&m_mutex);
    auto it = m_streams.find(key);
    if (it == m_streams.end()) {
        return nullptr;
    }
    Stream& stream = *it;

    auto subscription = std::make_shared<StreamSubscription>();
    subscription->m_key = key;
    subscription->m_wake = std::move(wake);

    if (!stream.tracks.isEmpty()) {
        StreamItem tracks;
        tracks.type = StreamItem::Type::Tracks;
        tracks.tracks = stream.tracks;
        subscription->push(tracks);
    }
    StreamItem state;
    state.type = StreamItem::Type::State;
    state.state = stream.state;
    state.error = stream.error;
    subscription->push(state);

    if (stream.gopValid && !stream.gop.empty()) {
        for (const MediaPacketPtr& packet : stream.gop) {
            subscription->pushPacket(packet, MediaFrame::CatchUp);
        }
    } else {
        QMutexLocker subLock(&subscription->m_mutex);
        subscription->m_waitKeyframe = true;   // 보관한 GOP 가 없으면 다음 키프레임부터
    }

    stream.subscribers.append(subscription);
    notify(subscription);
    return subscription;
}

void StreamHub::unsubscribe(const std::shared_ptr<StreamSubscription>& subscription) {
    if (!subscription) {
        return;
    }
    QMutexLocker lock(&m_mutex);
    auto it = m_streams.find(subscription->m_key);
    if (it != m_streams.end()) {
        it->subscribers.removeAll(subscription);
    }
    // wake 는 허브 잠금 안에서만 불리므로, 여기서 비우면 돌아간 뒤에는 불리지 않는다.
    QMutexLocker subLock(&subscription->m_mutex);
    subscription->m_wake = nullptr;
}

int StreamHub::subscriberCount(const QString& key) const {
    QMutexLocker lock(&m_mutex);
    const auto it = m_streams.constFind(key);
    return it == m_streams.constEnd() ? 0 : static_cast<int>(it->subscribers.size());
}

int StreamHub::subscriberCount() const {
    QMutexLocker lock(&m_mutex);
    int count = 0;
    for (const Stream& stream : m_streams) {
        count += stream.subscribers.size();
    }
    return count;
}
