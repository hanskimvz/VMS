#include "playback_session.h"

#include <QDateTime>
#include <QDebug>
#include <QElapsedTimer>
#include <QFileInfo>

extern "C" {
#include <libavcodec/avcodec.h>
}

namespace {

// 작업 스레드의 시계 (ms, 단조 증가).
qint64 nowMs() {
    static QElapsedTimer timer = []() { QElapsedTimer t; t.start(); return t; }();
    return timer.elapsed();
}

QString avError(int code) {
    char buf[256];
    av_strerror(code, buf, sizeof(buf));
    return QString::fromUtf8(buf);
}

} // namespace

PlaybackSession::PlaybackSession(const QString& cameraId, qint64 startMs, double speed, QObject* parent)
    : PlaybackFeed(parent)
    , m_cameraId(cameraId)
    , m_speed(speed > 0 ? speed : 1.0)
    , m_position(startMs)
{
}

PlaybackSession::~PlaybackSession() {
    end();
}

void PlaybackSession::begin() {
    if (m_thread) {
        return;
    }
    m_thread = QThread::create([this]() { run(); });
    m_thread->start();
}

void PlaybackSession::end() {
    {
        QMutexLocker lock(&m_mutex);
        m_abort = true;
        m_wake = nullptr;
        m_cond.wakeAll();
    }
    if (m_thread) {
        m_thread->wait();
        delete m_thread;
        m_thread = nullptr;
    }
}

void PlaybackSession::setWake(std::function<void()> wake) {
    QMutexLocker lock(&m_mutex);
    m_wake = std::move(wake);
}

QList<StreamItem> PlaybackSession::take(int maxItems) {
    QList<StreamItem> items;
    QMutexLocker lock(&m_mutex);
    while (!m_queue.empty() && items.size() < maxItems) {
        if (m_queue.front().packet) {
            m_queueBytes -= m_queue.front().packet->payload.size();
        }
        items.append(std::move(m_queue.front()));
        m_queue.pop_front();
    }
    m_cond.wakeAll();   // 자리가 났다
    return items;
}

void PlaybackSession::seek(qint64 wallClockMs) {
    QMutexLocker lock(&m_mutex);
    m_pendingSeek = wallClockMs;
    // 아직 나가지 않은 옛 위치의 프레임은 버린다. 트랙 알림은 남긴다.
    for (auto it = m_queue.begin(); it != m_queue.end();) {
        it = it->type == StreamItem::Type::Tracks ? std::next(it) : m_queue.erase(it);
    }
    m_queueBytes = 0;
    m_cond.wakeAll();
}

void PlaybackSession::setSpeed(double speed) {
    if (speed <= 0) {
        return;
    }
    QMutexLocker lock(&m_mutex);
    m_speed = speed;
    m_speedChanged = true;
    m_cond.wakeAll();
}

void PlaybackSession::pause() {
    QMutexLocker lock(&m_mutex);
    m_paused = true;
    m_cond.wakeAll();
}

void PlaybackSession::resume() {
    QMutexLocker lock(&m_mutex);
    m_paused = false;
    m_steps = 0;
    m_cond.wakeAll();
}

void PlaybackSession::step() {
    QMutexLocker lock(&m_mutex);
    if (m_paused) {
        ++m_steps;
        m_cond.wakeAll();
    }
}

void PlaybackSession::supplySegments(const QList<Segment>& segments) {
    QMutexLocker lock(&m_mutex);
    m_supplied = segments;
    m_segmentsPending = false;
    m_cond.wakeAll();
}

// ---------------------------------------------------------------------------------------------
// 아래는 작업 스레드

bool PlaybackSession::interrupted() const {
    return m_abort || m_pendingSeek.has_value();
}

void PlaybackSession::notifyConsumer() {
    std::function<void()> wake;
    {
        QMutexLocker lock(&m_mutex);
        wake = m_wake;
    }
    if (wake && !m_wakePosted.exchange(true)) {
        wake();
    }
}

void PlaybackSession::pushNow(StreamItem item) {
    {
        QMutexLocker lock(&m_mutex);
        if (m_abort) {
            return;
        }
        if (item.packet) {
            m_queueBytes += item.packet->payload.size();
        }
        m_queue.push_back(std::move(item));
    }
    notifyConsumer();
}

bool PlaybackSession::push(StreamItem item) {
    {
        QMutexLocker lock(&m_mutex);
        // 받는 쪽이 느리면 여기서 기다린다. 재생은 버리지 않는다.
        while (!interrupted()
               && (static_cast<int>(m_queue.size()) >= MAX_QUEUE_ITEMS || m_queueBytes >= MAX_QUEUE_BYTES)) {
            m_cond.wait(&m_mutex, 200);
        }
        if (interrupted()) {
            return false;
        }
        if (item.packet) {
            m_queueBytes += item.packet->payload.size();
        }
        m_queue.push_back(std::move(item));
    }
    notifyConsumer();
    return true;
}

bool PlaybackSession::waitUntil(qint64 dueMs) {
    QMutexLocker lock(&m_mutex);
    while (true) {
        if (interrupted() || m_speedChanged || m_paused) {
            return false;
        }
        const qint64 remaining = dueMs - nowMs();
        if (remaining <= 0) {
            return true;
        }
        m_cond.wait(&m_mutex, static_cast<unsigned long>(qMin<qint64>(remaining, 200)));
    }
}

bool PlaybackSession::applyCommands() {
    QMutexLocker lock(&m_mutex);
    if (m_speedChanged) {
        m_speedChanged = false;
        m_runSpeed = m_speed;
        m_clockValid = false;
        // 키프레임만 보내다가 모든 프레임으로 돌아올 때는 키프레임부터 이어야 디코더가 깨지지 않는다.
        m_waitKeyframe = true;
        m_discontinuity = true;
    }
    if (m_pendingSeek) {
        m_position = *m_pendingSeek;
        m_pendingSeek.reset();
        lock.unlock();
        closeFile();
        m_segments.clear();
        m_ended = false;
        m_discontinuity = true;
        m_waitKeyframe = true;
        m_clockValid = false;
        return true;
    }
    return false;
}

void PlaybackSession::run() {
    m_packet = av_packet_alloc();
    {
        QMutexLocker lock(&m_mutex);
        m_runSpeed = m_speed;
    }

    while (true) {
        {
            QMutexLocker lock(&m_mutex);
            if (m_abort) {
                break;
            }
        }
        if (applyCommands()) {
            continue;
        }

        bool idle = false;
        {
            QMutexLocker lock(&m_mutex);
            // 끝에 닿았거나 멈춘 상태면 명령을 기다린다. step 요청이 있으면 한 프레임만 더 간다.
            idle = m_ended || (m_paused && m_steps == 0);
            if (idle) {
                m_cond.wait(&m_mutex, 200);
            }
        }
        if (idle) {
            m_clockValid = false;   // 다시 갈 때 그동안 멈춘 시간을 따라잡으려 하지 않게
            continue;
        }

        if (!m_input && !openNext()) {
            continue;
        }
        readOne();
    }

    closeFile();
    av_packet_free(&m_packet);
}

bool PlaybackSession::openNext() {
    const auto pick = [this]() -> int {
        for (int i = 0; i < m_segments.size(); ++i) {
            if (m_segments[i].endMs < 0 || m_segments[i].endMs > m_position) {
                return i;
            }
        }
        return -1;
    };

    int index = pick();
    if (index < 0) {
        // 가진 후보가 없다. DB 에 묻고 답을 기다린다.
        {
            QMutexLocker lock(&m_mutex);
            m_segmentsPending = true;
        }
        emit segmentsRequested(m_position);
        {
            QMutexLocker lock(&m_mutex);
            while (m_segmentsPending && !interrupted()) {
                m_cond.wait(&m_mutex, 200);
            }
            if (interrupted()) {
                return false;
            }
            m_segments = m_supplied;
            m_supplied.clear();
        }
        index = pick();
    }
    if (index < 0) {
        StreamItem item;
        item.type = StreamItem::Type::End;
        pushNow(item);
        m_ended = true;
        return false;
    }

    const Segment segment = m_segments.takeAt(index);
    m_segments.erase(m_segments.begin(), m_segments.begin() + index);   // 지나간 것들

    if (segment.startMs > m_position + GAP_THRESHOLD_MS) {
        StreamItem gap;
        gap.type = StreamItem::Type::Gap;
        gap.gapFromMs = m_position;
        gap.gapToMs = segment.startMs;
        pushNow(gap);
        m_position = segment.startMs;
        m_discontinuity = true;
        m_waitKeyframe = true;
        m_clockValid = false;
    }

    if (!openFile(segment)) {
        // 읽을 수 없는 파일(지워졌거나 깨짐)은 건너뛴다. 녹화 중이던 것이면 그 뒤는 없다.
        if (segment.endMs < 0) {
            StreamItem item;
            item.type = StreamItem::Type::End;
            pushNow(item);
            m_ended = true;
        } else {
            m_position = qMax(m_position, segment.endMs);
            m_discontinuity = true;
            m_waitKeyframe = true;
        }
        return false;
    }
    return true;
}

bool PlaybackSession::openFile(const Segment& segment) {
    if (!QFileInfo::exists(segment.path)) {
        qWarning().noquote() << "Playback: segment file is missing:" << segment.path;
        return false;
    }
    int ret = avformat_open_input(&m_input, segment.path.toUtf8().constData(), nullptr, nullptr);
    if (ret < 0) {
        m_input = nullptr;
        qWarning().noquote() << "Playback: cannot open" << segment.path << avError(ret);
        return false;
    }
    if (avformat_find_stream_info(m_input, nullptr) < 0) {
        closeFile();
        return false;
    }

    m_videoIndex = -1;
    m_audioIndex = -1;
    for (unsigned int i = 0; i < m_input->nb_streams; ++i) {
        const AVMediaType type = m_input->streams[i]->codecpar->codec_type;
        if (type == AVMEDIA_TYPE_VIDEO && m_videoIndex < 0) {
            m_videoIndex = static_cast<int>(i);
        } else if (type == AVMEDIA_TYPE_AUDIO && m_audioIndex < 0) {
            m_audioIndex = static_cast<int>(i);
        }
    }
    if (m_videoIndex < 0) {
        closeFile();
        return false;
    }

    // MKV 안의 H.264/H.265 는 길이 접두 형식이다. 미디어 채널의 규칙(Annex B, 키프레임 앞에 파라미터 세트)으로 바꾼다.
    const AVStream* video = m_input->streams[m_videoIndex];
    const char* filterName = video->codecpar->codec_id == AV_CODEC_ID_H264 ? "h264_mp4toannexb"
                           : video->codecpar->codec_id == AV_CODEC_ID_HEVC ? "hevc_mp4toannexb" : nullptr;
    if (filterName) {
        const AVBitStreamFilter* filter = av_bsf_get_by_name(filterName);
        if (!filter || av_bsf_alloc(filter, &m_bsf) < 0) {
            closeFile();
            return false;
        }
        avcodec_parameters_copy(m_bsf->par_in, video->codecpar);
        m_bsf->time_base_in = video->time_base;
        if (av_bsf_init(m_bsf) < 0) {
            closeFile();
            return false;
        }
    }

    // 트랙 구성이 앞 세그먼트와 같으면 다시 알리지 않는다(받는 쪽이 디코더를 다시 만들지 않게).
    const AVCodecParameters* outPar = m_bsf ? m_bsf->par_out : video->codecpar;
    QString signature = QString("%1 %2x%3").arg(avcodec_get_name(video->codecpar->codec_id))
        .arg(video->codecpar->width).arg(video->codecpar->height);
    QList<MediaTrackInfo> tracks;
    MediaTrackInfo videoTrack;
    videoTrack.index = 0;
    videoTrack.kind = "video";
    videoTrack.codec = avcodec_get_name(video->codecpar->codec_id);
    videoTrack.width = video->codecpar->width;
    videoTrack.height = video->codecpar->height;
    if (outPar->extradata_size > 0) {
        videoTrack.extradata = QByteArray(reinterpret_cast<const char*>(outPar->extradata), outPar->extradata_size);
    }
    tracks.append(videoTrack);
    if (m_audioIndex >= 0) {
        const AVCodecParameters* audio = m_input->streams[m_audioIndex]->codecpar;
        MediaTrackInfo audioTrack;
        audioTrack.index = 1;
        audioTrack.kind = "audio";
        audioTrack.codec = avcodec_get_name(audio->codec_id);
        audioTrack.sampleRate = audio->sample_rate;
        audioTrack.channels = audio->ch_layout.nb_channels;
        if (audio->extradata_size > 0) {
            audioTrack.extradata = QByteArray(reinterpret_cast<const char*>(audio->extradata), audio->extradata_size);
        }
        tracks.append(audioTrack);
        signature += QString(" + %1").arg(audioTrack.codec);
    }
    if (signature != m_sentVideoSignature) {
        m_sentVideoSignature = signature;
        StreamItem item;
        item.type = StreamItem::Type::Tracks;
        item.tracks = tracks;
        pushNow(item);
        m_discontinuity = true;
        m_waitKeyframe = true;
    }

    // 세그먼트 중간부터면 그 앞의 키프레임으로 간다. 거기서 요청 시각까지는 CatchUp 으로 보낸다.
    const qint64 offsetMs = m_position - segment.startMs;
    if (offsetMs > 300) {
        const int64_t target = av_rescale_q(offsetMs, AVRational{1, 1000}, video->time_base);
        if (av_seek_frame(m_input, m_videoIndex, target, AVSEEK_FLAG_BACKWARD) < 0) {
            qWarning().noquote() << "Playback: seek failed in" << segment.path;
        }
        m_discontinuity = true;
        m_waitKeyframe = true;
    }

    m_current = segment;
    m_ptsStarted = false;
    m_ptsBaseUs = m_lastPtsUs + 1;
    return true;
}

void PlaybackSession::closeFile() {
    if (m_bsf) {
        av_bsf_free(&m_bsf);
    }
    if (m_input) {
        avformat_close_input(&m_input);
    }
    m_videoIndex = -1;
    m_audioIndex = -1;
}

void PlaybackSession::readOne() {
    const int ret = av_read_frame(m_input, m_packet);
    if (ret < 0) {
        // 파일 끝. 다 쓴 세그먼트면 다음으로 넘어가고, 녹화 중이던 것이면 여기가 끝이다.
        const bool stillRecording = m_current.endMs < 0;
        closeFile();
        if (stillRecording) {
            StreamItem item;
            item.type = StreamItem::Type::End;
            pushNow(item);
            m_ended = true;
        } else {
            // 다음 세그먼트의 시작과 정확히 맞춘다. 파일 안의 시간이 색인의 길이보다 조금 길 수 있는데
            // (접속 직후 카메라가 밀린 프레임을 한꺼번에 보낸 경우), 그만큼 다음 파일의 앞을 건너뛰면 안 된다.
            m_position = m_current.endMs;
        }
        return;
    }

    const bool video = m_packet->stream_index == m_videoIndex;
    const bool audio = m_packet->stream_index == m_audioIndex;
    const int64_t rawPts = m_packet->pts != AV_NOPTS_VALUE ? m_packet->pts : m_packet->dts;
    if ((!video && !audio) || rawPts == AV_NOPTS_VALUE || m_packet->size <= 0) {
        av_packet_unref(m_packet);
        return;
    }

    const AVStream* stream = m_input->streams[m_packet->stream_index];
    const qint64 fileUs = av_rescale_q(rawPts, stream->time_base, AVRational{1, 1000000});
    qint64 wallMs = m_current.startMs + fileUs / 1000;
    if (m_current.endMs >= 0) {
        wallMs = qMin(wallMs, m_current.endMs);   // 같은 이유로 세그먼트의 끝 시각을 넘기지 않는다
    }
    const bool keyframe = m_packet->flags & AV_PKT_FLAG_KEY;
    const bool keyframesOnly = m_runSpeed >= 4.0;

    bool stepping = false;
    {
        QMutexLocker lock(&m_mutex);
        stepping = m_paused && m_steps > 0;
    }

    // 보낼지 정한다.
    if (m_waitKeyframe) {
        if (!(video && keyframe)) {
            av_packet_unref(m_packet);
            return;
        }
        m_waitKeyframe = false;
    }
    if (keyframesOnly && !(video && keyframe)) {
        av_packet_unref(m_packet);
        return;
    }
    if (audio && (stepping || wallMs < m_position)) {
        av_packet_unref(m_packet);   // 따라잡는 중이거나 한 프레임씩 넘길 때 소리는 뺀다
        return;
    }

    // 탐색 직후: 키프레임부터 요청 시각까지는 디코더를 채우기 위한 것이라 기다리지 않고 보낸다.
    const bool catchUp = video && wallMs < m_position;

    if (!catchUp && !stepping) {
        if (!m_clockValid) {
            m_clockValid = true;
            m_clockWallMs = wallMs;
            m_clockRealMs = nowMs();
        }
        const qint64 due = m_clockRealMs + static_cast<qint64>(static_cast<double>(wallMs - m_clockWallMs) / m_runSpeed);
        if (nowMs() - due > 500) {
            // 받는 쪽이 느려 밀렸다. 밀린 만큼을 빨리 감아 따라잡지 않고 여기서 기준을 다시 잡는다.
            m_clockWallMs = wallMs;
            m_clockRealMs = nowMs();
        } else if (!waitUntil(due)) {
            av_packet_unref(m_packet);
            // 탐색·속도 변경·일시 정지가 끼어들었다. 읽은 패킷은 버리고 그 자리로 되돌아가 다시 읽는다.
            bool reposition = false;
            {
                QMutexLocker lock(&m_mutex);
                reposition = !interrupted();
            }
            if (reposition) {
                closeFile();
                m_segments.prepend(m_current);
                m_waitKeyframe = true;
                m_discontinuity = true;
                m_clockValid = false;
            }
            return;
        }
    }

    auto media = std::make_shared<MediaPacket>();
    media->track = video ? 0 : 1;
    media->video = video;
    media->keyframe = keyframe;
    media->wallClockMs = wallMs;
    if (!m_ptsStarted) {
        m_ptsStarted = true;
        m_ptsOriginUs = fileUs;
    }
    media->ptsUs = qMax<qint64>(0, m_ptsBaseUs + (fileUs - m_ptsOriginUs));
    m_lastPtsUs = qMax(m_lastPtsUs, media->ptsUs);

    bool havePayload = false;
    if (video && m_bsf) {
        if (av_bsf_send_packet(m_bsf, m_packet) == 0 && av_bsf_receive_packet(m_bsf, m_packet) == 0) {
            media->payload = QByteArray(reinterpret_cast<const char*>(m_packet->data), m_packet->size);
            havePayload = true;
        }
    } else {
        media->payload = QByteArray(reinterpret_cast<const char*>(m_packet->data), m_packet->size);
        havePayload = true;
    }
    av_packet_unref(m_packet);
    if (!havePayload) {
        return;
    }

    StreamItem item;
    item.type = StreamItem::Type::Packet;
    item.packet = media;
    if (catchUp) {
        item.flags |= MediaFrame::CatchUp;
    }
    if (video && (m_discontinuity || keyframesOnly)) {
        // 키프레임만 보낼 때는 프레임마다 앞의 것과 이어지지 않는다.
        item.flags |= MediaFrame::Discontinuity;
        m_discontinuity = false;
    }
    if (!push(std::move(item))) {
        return;
    }

    if (video && !catchUp) {
        m_position = wallMs + 1;
        if (stepping) {
            QMutexLocker lock(&m_mutex);
            if (m_steps > 0) {
                --m_steps;
            }
        }
    }
}
