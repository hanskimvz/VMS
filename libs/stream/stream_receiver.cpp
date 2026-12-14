#include "stream_receiver.h"
#include "app_settings.h"
#include <QDebug>

extern "C" {
#include <libavutil/dict.h>
}

StreamReceiver::StreamReceiver(QObject* parent)
    : QThread(parent)
{
    m_fpsTimer.start();
}

StreamReceiver::~StreamReceiver() {
    stop();
    close();
}

// FFmpeg 이 블로킹 I/O 중에 주기적으로 호출한다. 1을 돌려주면 진행 중인 호출이
// AVERROR_EXIT 로 즉시 빠져나온다. 덕분에 stop() 이 스레드를 강제 종료할 필요가 없다.
int StreamReceiver::interruptCallback(void* opaque) {
    auto* self = static_cast<StreamReceiver*>(opaque);
    return (self && self->m_abortRequested.load()) ? 1 : 0;
}

// 주소만 기억한다. 접속은 스레드가 한다(connectDirect): 닿지 않는 주소에서 부른 쪽(GUI 스레드)이 멈추지 않게.
bool StreamReceiver::open(const QString& url, const QString& username, const QString& password) {
    QMutexLocker locker(&m_mutex);

    cleanup();
    m_abortRequested = false;

    m_url = url;
    m_username = username;
    m_password = password;
    m_direct = true;
    return true;
}

// 스레드에서 돈다. stop() 이 m_abortRequested 를 세우면 interrupt callback 으로 바로 풀린다
// (그래서 여기서는 그 플래그를 지우지 않는다: start() 가 지운다).
bool StreamReceiver::connectDirect() {
    QMutexLocker locker(&m_mutex);

    const QString url = m_url;
    const QString username = m_username;
    const QString password = m_password;

    QString fullUrl = url;
    if (!username.isEmpty() && !url.contains("@")) {
        int protoEnd = url.indexOf("://");
        if (protoEnd > 0) {
            QString proto = url.left(protoEnd + 3);
            QString rest = url.mid(protoEnd + 3);
            fullUrl = proto + username + ":" + password + "@" + rest;
        }
    }

    m_formatCtx = avformat_alloc_context();
    if (!m_formatCtx) {
        emit error("Failed to allocate format context");
        return false;
    }

    m_formatCtx->interrupt_callback.callback = &StreamReceiver::interruptCallback;
    m_formatCtx->interrupt_callback.opaque = this;

    AVDictionary* options = nullptr;
    // 전송 방식과 타임아웃은 시스템 설정(Network / ONVIF)에서 온다. 기본은 TCP, 5초.
    const AppSettings settings;
    av_dict_set(&options, "rtsp_transport", settings.rtspTransport().toLatin1().constData(), 0);
    // 소켓 I/O 타임아웃(µs). FFmpeg 5 부터 "stimeout" 이 아니라 "timeout" 이다.
    av_dict_set_int(&options, "timeout", static_cast<int64_t>(settings.rtspTimeoutMs()) * 1000, 0);
    av_dict_set(&options, "max_delay", "100000", 0);
    av_dict_set(&options, "buffer_size", "1024000", 0);
    av_dict_set(&options, "fflags", "nobuffer", 0);
    // (low_delay 는 코덱 옵션이라 여기서는 무시된다. initDecoder() 에서 AV_CODEC_FLAG_LOW_DELAY 로 직접 건다.)

    int ret = avformat_open_input(&m_formatCtx, fullUrl.toUtf8().constData(), nullptr, &options);

    // 열기에 성공했는데도 디먹서가 소비하지 않은 옵션은 이름이 틀린 것이다. 조용히 무시되지 않도록 남긴다.
    // (열기에 실패하면 옵션이 전혀 소비되지 않으므로 검사 의미가 없다.)
    if (ret >= 0) {
        const AVDictionaryEntry* entry = nullptr;
        while ((entry = av_dict_iterate(options, entry)) != nullptr) {
            qWarning() << "StreamReceiver: option not recognized by demuxer:" << entry->key;
        }
    }
    av_dict_free(&options);

    if (ret < 0) {
        char errbuf[256];
        av_strerror(ret, errbuf, sizeof(errbuf));
        emit error(QString("Failed to open stream: %1").arg(errbuf));
        cleanup();
        return false;
    }

    ret = avformat_find_stream_info(m_formatCtx, nullptr);
    if (ret < 0) {
        emit error("Failed to find stream info");
        cleanup();
        return false;
    }

    if (!initDecoder()) {
        cleanup();
        return false;
    }

    emit connected();
    return true;
}

bool StreamReceiver::initDecoder() {
    m_videoStreamIndex = -1;

    for (unsigned int i = 0; i < m_formatCtx->nb_streams; i++) {
        if (m_formatCtx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
            m_videoStreamIndex = static_cast<int>(i);
            break;
        }
    }

    if (m_videoStreamIndex == -1) {
        emit error("No video stream found");
        return false;
    }

    AVCodecParameters* codecpar = m_formatCtx->streams[m_videoStreamIndex]->codecpar;
    const AVCodec* codec = avcodec_find_decoder(codecpar->codec_id);

    if (!codec) {
        emit error("Unsupported codec");
        return false;
    }

    m_codecCtx = avcodec_alloc_context3(codec);
    if (!m_codecCtx) {
        emit error("Failed to allocate codec context");
        return false;
    }

    if (avcodec_parameters_to_context(m_codecCtx, codecpar) < 0) {
        emit error("Failed to copy codec parameters");
        return false;
    }

    if (!finishDecoderSetup(codec, codecpar->width * codecpar->height)) {
        return false;
    }

    AVStream* stream = m_formatCtx->streams[m_videoStreamIndex];
    if (stream->avg_frame_rate.den > 0 && stream->avg_frame_rate.num > 0) {
        m_fps = av_q2d(stream->avg_frame_rate);
    } else if (stream->r_frame_rate.den > 0 && stream->r_frame_rate.num > 0) {
        m_fps = av_q2d(stream->r_frame_rate);
    } else {
        m_fps = 25.0;
    }
    return true;
}

// m_codecCtx 에 코덱 파라미터를 채운 뒤의 공통 부분: 스레드 설정, 열기, 프레임과 스케일러 준비.
bool StreamReceiver::finishDecoderSetup(const AVCodec* codec, int pixels) {
    // 채널당 디코더 스레드. 16채널 × 4 = 64개는 과하므로 서브스트림급 해상도는 2개로 제한한다.
    m_codecCtx->thread_count = (pixels > 1280 * 720) ? 4 : 2;
    m_codecCtx->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
    m_codecCtx->flags |= AV_CODEC_FLAG_LOW_DELAY;
    m_codecCtx->flags2 |= AV_CODEC_FLAG2_FAST;

    if (avcodec_open2(m_codecCtx, codec, nullptr) < 0) {
        emit error("Failed to open codec");
        return false;
    }

    m_width = m_codecCtx->width;
    m_height = m_codecCtx->height;

    m_frame = av_frame_alloc();
    m_frameRGB = av_frame_alloc();

    if (!m_frame || !m_frameRGB) {
        emit error("Failed to allocate frames");
        return false;
    }

    // 일부 스트림은 첫 프레임을 디코드하기 전까지 해상도/픽셀 포맷을 모른다.
    // 그 경우 스케일러는 convertToQImage() 에서 첫 프레임을 보고 만든다.
    if (m_width > 0 && m_height > 0 && m_codecCtx->pix_fmt != AV_PIX_FMT_NONE) {
        if (!initScaler(m_width, m_height, m_codecCtx->pix_fmt)) {
            return false;
        }
    }

    return true;
}

bool StreamReceiver::initScaler(int width, int height, AVPixelFormat format) {
    if (m_swsCtx) {
        sws_freeContext(m_swsCtx);
        m_swsCtx = nullptr;
    }
    if (m_buffer) {
        av_free(m_buffer);
        m_buffer = nullptr;
    }
    m_swsWidth = 0;
    m_swsHeight = 0;
    m_swsSrcFormat = AV_PIX_FMT_NONE;

    if (width <= 0 || height <= 0 || format == AV_PIX_FMT_NONE || !m_frameRGB) {
        emit error("Invalid frame format");
        return false;
    }

    int numBytes = av_image_get_buffer_size(AV_PIX_FMT_RGB32, width, height, 1);
    if (numBytes <= 0) {
        emit error("Invalid frame size");
        return false;
    }

    m_buffer = static_cast<uint8_t*>(av_malloc(static_cast<size_t>(numBytes)));
    if (!m_buffer) {
        emit error("Failed to allocate RGB buffer");
        return false;
    }

    av_image_fill_arrays(m_frameRGB->data, m_frameRGB->linesize,
                         m_buffer, AV_PIX_FMT_RGB32, width, height, 1);

    m_swsCtx = sws_getContext(
        width, height, format,
        width, height, AV_PIX_FMT_RGB32,
        SWS_BILINEAR, nullptr, nullptr, nullptr
    );

    if (!m_swsCtx) {
        emit error("Failed to create scaling context");
        return false;
    }

    m_swsWidth = width;
    m_swsHeight = height;
    m_swsSrcFormat = format;
    m_width = width;
    m_height = height;
    return true;
}

void StreamReceiver::close() {
    QMutexLocker locker(&m_mutex);
    cleanup();
    m_relay = false;
    m_direct = false;
    QMutexLocker relayLock(&m_relayMutex);
    m_relayQueue.clear();
    m_relayQueuedFrames = 0;
}

// ---------------------------------------------------------------------------------------------
// 엔진 중계 입력

bool StreamReceiver::openRelay() {
    QMutexLocker locker(&m_mutex);
    cleanup();
    m_abortRequested = false;
    m_url = "engine relay";
    {
        QMutexLocker relayLock(&m_relayMutex);
        m_relayQueue.clear();
        m_relayQueuedFrames = 0;
        m_relayVideoTrack = -1;
        m_relayWaitKeyframe = true;
        m_relayFlushNext = false;
    }
    m_relay = true;
    return true;
}

void StreamReceiver::setRelayTracks(const QList<MediaTrackInfo>& tracks) {
    QMutexLocker relayLock(&m_relayMutex);
    // 앞 접속의 프레임은 새 디코더로 풀 수 없다. 버린다.
    for (auto it = m_relayQueue.begin(); it != m_relayQueue.end();) {
        it = it->isTracks ? std::next(it) : m_relayQueue.erase(it);
    }
    m_relayQueuedFrames = 0;
    m_relayVideoTrack = -1;
    for (const MediaTrackInfo& track : tracks) {
        if (track.kind == "video") {
            m_relayVideoTrack = track.index;
            break;
        }
    }
    m_relayWaitKeyframe = true;
    m_relayFlushNext = false;

    RelayItem item;
    item.isTracks = true;
    item.tracks = tracks;
    m_relayQueue.push_back(std::move(item));
    m_relayWake.wakeOne();
}

void StreamReceiver::clearRelayQueue() {
    QMutexLocker relayLock(&m_relayMutex);
    for (auto it = m_relayQueue.begin(); it != m_relayQueue.end();) {
        it = it->isTracks ? std::next(it) : m_relayQueue.erase(it);
    }
    m_relayQueuedFrames = 0;
    m_relayWaitKeyframe = true;
    m_relayFlushNext = true;
}

void StreamReceiver::pushRelayFrame(const MediaFrameHeader& header, const QByteArray& payload) {
    QMutexLocker relayLock(&m_relayMutex);
    if (header.track != m_relayVideoTrack) {
        return;   // 오디오는 아직 쓰지 않는다
    }
    {
        QMutexLocker statsLock(&m_statsMutex);
        m_stats.framesReceived++;
        m_stats.totalBytesReceived += payload.size();
    }

    if (header.isDiscontinuity()) {
        // 엔진이 중간을 건너뛰었다. 앞의 것과 이어지지 않으므로 쌓인 것도 버리고 여기서 다시 시작한다.
        for (auto it = m_relayQueue.begin(); it != m_relayQueue.end();) {
            it = it->isTracks ? std::next(it) : m_relayQueue.erase(it);
        }
        m_relayQueuedFrames = 0;
        m_relayWaitKeyframe = true;
        m_relayFlushNext = true;
    } else if (m_relayQueuedFrames >= RELAY_MAX_QUEUE) {
        // 디코드가 수신을 따라가지 못한다. 쌓인 것을 버리고 다음 키프레임부터 다시 받는다.
        for (auto it = m_relayQueue.begin(); it != m_relayQueue.end();) {
            it = it->isTracks ? std::next(it) : m_relayQueue.erase(it);
        }
        m_relayQueuedFrames = 0;
        m_relayWaitKeyframe = true;
        m_relayFlushNext = true;
    }
    if (m_relayWaitKeyframe) {
        if (!header.isKeyframe()) {
            return;
        }
        m_relayWaitKeyframe = false;
    }

    RelayItem item;
    item.header = header;
    item.payload = payload;
    item.flush = m_relayFlushNext;
    m_relayFlushNext = false;
    m_relayQueue.push_back(std::move(item));
    ++m_relayQueuedFrames;
    m_relayWake.wakeOne();
}

// run() 스레드에서, m_mutex 를 잡고 부른다.
bool StreamReceiver::initRelayDecoder(const MediaTrackInfo& track) {
    cleanup();

    const AVCodec* codec = avcodec_find_decoder_by_name(track.codec.toLatin1().constData());
    if (!codec) {
        emit error(QString("Unsupported codec: %1").arg(track.codec));
        return false;
    }
    m_codecCtx = avcodec_alloc_context3(codec);
    if (!m_codecCtx) {
        emit error("Failed to allocate codec context");
        return false;
    }
    m_codecCtx->width = track.width;
    m_codecCtx->height = track.height;
    if (!track.extradata.isEmpty()) {
        m_codecCtx->extradata = static_cast<uint8_t*>(
            av_mallocz(static_cast<size_t>(track.extradata.size()) + AV_INPUT_BUFFER_PADDING_SIZE));
        if (m_codecCtx->extradata) {
            memcpy(m_codecCtx->extradata, track.extradata.constData(), static_cast<size_t>(track.extradata.size()));
            m_codecCtx->extradata_size = static_cast<int>(track.extradata.size());
        }
    }
    if (!finishDecoderSetup(codec, track.width * track.height)) {
        cleanup();
        return false;
    }
    m_fps = 0;   // 중계에서는 스트림 정보에 프레임률이 없다. 통계의 currentFps 를 쓴다.
    return true;
}

void StreamReceiver::runRelay() {
    AVPacket* packet = av_packet_alloc();
    QElapsedTimer decodeTimer;
    int statsCounter = 0;
    bool announced = false;
    bool firstPicture = false;

    while (m_running) {
        RelayItem item;
        {
            QMutexLocker relayLock(&m_relayMutex);
            if (m_relayQueue.empty()) {
                m_relayWake.wait(&m_relayMutex, 200);
                continue;   // m_running 을 다시 본다
            }
            item = std::move(m_relayQueue.front());
            m_relayQueue.pop_front();
            if (!item.isTracks) {
                --m_relayQueuedFrames;
            }
        }

        if (item.isTracks) {
            QMutexLocker locker(&m_mutex);
            bool ready = false;
            for (const MediaTrackInfo& track : std::as_const(item.tracks)) {
                if (track.kind == "video") {
                    ready = initRelayDecoder(track);
                    break;
                }
            }
            if (ready && !announced) {
                announced = true;
                emit connected();
            }
            continue;
        }

        int decodedFrames = -1;
        decodeTimer.start();
        {
            QMutexLocker locker(&m_mutex);
            if (!m_codecCtx) {
                continue;   // 디코더를 만들지 못한 코덱
            }
            if (item.flush) {
                avcodec_flush_buffers(m_codecCtx);
            }
            if (av_new_packet(packet, static_cast<int>(item.payload.size())) == 0) {
                memcpy(packet->data, item.payload.constData(), static_cast<size_t>(item.payload.size()));
                // 디코더는 pts 를 그림에 그대로 실어 돌려준다. 그 자리에 실제 시각을 실어 보내 그림마다 시각을 안다.
                // 화면에 내지 않을 따라잡기 프레임은 음수로 표시한다.
                const bool hidden = item.header.isCatchUp() && !m_showCatchUp;
                packet->pts = hidden ? -item.header.wallClock : item.header.wallClock;
                packet->dts = AV_NOPTS_VALUE;
                if (item.header.isKeyframe()) {
                    packet->flags |= AV_PKT_FLAG_KEY;
                }
                decodedFrames = decodePacket(packet);
                av_packet_unref(packet);
            }
        }

        if (decodedFrames < 0) {
            QMutexLocker statsLock(&m_statsMutex);
            m_stats.decodeErrors++;
        } else if (decodedFrames > 0) {
            if (!firstPicture) {
                firstPicture = true;
                qInfo() << "StreamReceiver: first picture from the engine relay," << m_width << "x" << m_height;
            }
            const double decodeTime = static_cast<double>(decodeTimer.elapsed());
            QMutexLocker statsLock(&m_statsMutex);
            m_totalDecodeTime += decodeTime;
            if (m_stats.framesDecoded > 0) {
                m_stats.avgDecodeTimeMs = m_totalDecodeTime / static_cast<double>(m_stats.framesDecoded);
            }
        }
        if (++statsCounter >= 30) {
            updateStats();
            statsCounter = 0;
        }
    }

    av_packet_free(&packet);
}

void StreamReceiver::cleanup() {
    if (m_swsCtx) {
        sws_freeContext(m_swsCtx);
        m_swsCtx = nullptr;
    }

    if (m_buffer) {
        av_free(m_buffer);
        m_buffer = nullptr;
    }

    if (m_frameRGB) {
        av_frame_free(&m_frameRGB);
    }

    if (m_frame) {
        av_frame_free(&m_frame);
    }

    if (m_codecCtx) {
        avcodec_free_context(&m_codecCtx);
    }

    if (m_formatCtx) {
        avformat_close_input(&m_formatCtx);
    }

    m_videoStreamIndex = -1;
    m_width = 0;
    m_height = 0;
    m_swsWidth = 0;
    m_swsHeight = 0;
    m_swsSrcFormat = AV_PIX_FMT_NONE;
}

void StreamReceiver::start() {
    if (QThread::isRunning()) {
        return;
    }
    m_abortRequested = false;
    m_running = true;
    QThread::start();
}

void StreamReceiver::stop() {
    m_running = false;
    m_abortRequested = true;

    if (QThread::isRunning()) {
        // interrupt callback 덕분에 av_read_frame 은 곧 AVERROR_EXIT 로 돌아온다.
        // terminate() 는 뮤텍스를 잠근 채 스레드를 죽여 close() 를 영원히 막으므로 쓰지 않는다.
        if (!wait(5000)) {
            qWarning() << "StreamReceiver: worker did not stop within 5s, waiting further";
            wait();
        }
    }
}

void StreamReceiver::run() {
    if (m_relay) {
        resetStats();
        m_fpsTimer.restart();
        runRelay();
        m_running = false;
        emit disconnected();
        return;
    }

    if (!connectDirect()) {
        // 까닭은 connectDirect 가 error() 로 알렸다 (stop() 으로 그만둔 경우에는 부른 쪽이 이미 듣지 않는다).
        m_running = false;
        emit disconnected();
        return;
    }

    AVPacket* packet = av_packet_alloc();
    QElapsedTimer decodeTimer;
    int statsCounter = 0;

    resetStats();
    m_fpsTimer.restart();

    while (m_running) {
        int ret;
        {
            QMutexLocker locker(&m_mutex);

            if (!m_formatCtx) {
                break;
            }

            ret = av_read_frame(m_formatCtx, packet);
        }

        if (ret < 0) {
            if (ret == AVERROR(EAGAIN)) {
                QThread::msleep(1);
                continue;
            }
            if (ret == AVERROR_EXIT || m_abortRequested) {
                break;  // stop() 요청
            }

            {
                QMutexLocker statsLock(&m_statsMutex);
                m_stats.networkErrors++;
            }

            if (ret == AVERROR_EOF) {
                qWarning() << "StreamReceiver: stream ended:" << m_url;
                emit error("Stream ended");
            } else {
                char errbuf[256];
                av_strerror(ret, errbuf, sizeof(errbuf));
                qWarning() << "StreamReceiver: read error:" << errbuf << m_url;
                emit error(QString("Read frame error: %1").arg(errbuf));
            }
            break;
        }

        if (packet->stream_index == m_videoStreamIndex) {
            {
                QMutexLocker statsLock(&m_statsMutex);
                m_stats.framesReceived++;
                m_stats.totalBytesReceived += packet->size;
            }

            decodeTimer.start();

            int decodedFrames;
            {
                QMutexLocker locker(&m_mutex);
                decodedFrames = decodePacket(packet);
            }

            if (decodedFrames < 0) {
                QMutexLocker statsLock(&m_statsMutex);
                m_stats.decodeErrors++;
            } else if (decodedFrames > 0) {
                double decodeTime = static_cast<double>(decodeTimer.elapsed());
                QMutexLocker statsLock(&m_statsMutex);
                m_totalDecodeTime += decodeTime;
                if (m_stats.framesDecoded > 0) {
                    m_stats.avgDecodeTimeMs = m_totalDecodeTime / static_cast<double>(m_stats.framesDecoded);
                }
            }

            statsCounter++;
            if (statsCounter >= 30) {
                updateStats();
                statsCounter = 0;
            }
        }

        av_packet_unref(packet);
    }

    av_packet_free(&packet);
    m_running = false;
    emit disconnected();
}

StreamStats StreamReceiver::getStats() const {
    QMutexLocker locker(&m_statsMutex);
    return m_stats;
}

void StreamReceiver::resetStats() {
    QMutexLocker locker(&m_statsMutex);
    m_stats = StreamStats();
    m_fpsFrameCount = 0;
    m_totalDecodeTime = 0;
    m_fpsTimer.restart();
}

void StreamReceiver::updateStats() {
    QMutexLocker locker(&m_statsMutex);

    qint64 elapsed = m_fpsTimer.elapsed();
    if (elapsed > 0) {
        m_stats.currentFps = (static_cast<double>(m_fpsFrameCount) * 1000.0) / static_cast<double>(elapsed);
    }

    m_fpsFrameCount = 0;
    m_fpsTimer.restart();

    m_stats.framesDropped = m_stats.framesReceived - m_stats.framesDecoded - m_stats.decodeErrors;
    if (m_stats.framesDropped < 0) m_stats.framesDropped = 0;

    StreamStats statsCopy = m_stats;
    locker.unlock();

    emit statsUpdated(statsCopy);

    if (statsCopy.framesReceived > 0) {
        double errorRate = (static_cast<double>(statsCopy.decodeErrors) * 100.0) / static_cast<double>(statsCopy.framesReceived);
        if (errorRate > 5.0) {
            qWarning() << "High decode error rate:" << errorRate << "% - Received:"
                       << statsCopy.framesReceived << "Decoded:" << statsCopy.framesDecoded
                       << "Errors:" << statsCopy.decodeErrors
                       << "FPS:" << statsCopy.currentFps
                       << "Avg decode time:" << statsCopy.avgDecodeTimeMs << "ms";
        }
    }
}

// 패킷 하나를 디코더에 넣고, 나오는 프레임을 전부 꺼내 emit 한다.
// 프레임 스레딩이 켜져 있으면 초기 몇 패킷은 프레임 없이 EAGAIN 만 돌려주는데, 이는 오류가 아니다.
// 반환값: emit 한 프레임 수, 디코더 오류면 -1.
int StreamReceiver::decodePacket(AVPacket* packet) {
    int ret = avcodec_send_packet(m_codecCtx, packet);
    if (ret < 0 && ret != AVERROR(EAGAIN)) {
        return -1;
    }

    int count = 0;
    while (true) {
        ret = avcodec_receive_frame(m_codecCtx, m_frame);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
            break;
        }
        if (ret < 0) {
            return count > 0 ? count : -1;
        }

        if (m_relay && m_frame->pts < 0 && m_frame->pts != AV_NOPTS_VALUE) {
            av_frame_unref(m_frame);   // 화면에 내지 않는 따라잡기 프레임
            count++;
            continue;
        }

        VideoFrame outFrame;
        outFrame.image = convertToQImage(m_frame);
        outFrame.wallClockMs = (m_relay && m_frame->pts != AV_NOPTS_VALUE) ? m_frame->pts : 0;
        outFrame.pts = m_frame->pts;
        outFrame.dts = m_frame->pkt_dts;
        outFrame.isKeyFrame = (m_frame->flags & AV_FRAME_FLAG_KEY) != 0;
        av_frame_unref(m_frame);

        if (outFrame.image.isNull()) {
            continue;
        }

        {
            QMutexLocker statsLock(&m_statsMutex);
            m_stats.framesDecoded++;
            m_fpsFrameCount++;
        }
        count++;
        emit frameReady(outFrame);
    }

    return count;
}

QImage StreamReceiver::convertToQImage(AVFrame* frame) {
    if (frame->width <= 0 || frame->height <= 0 || frame->format < 0) {
        return QImage();
    }

    AVPixelFormat format = static_cast<AVPixelFormat>(frame->format);
    if (!m_swsCtx || frame->width != m_swsWidth || frame->height != m_swsHeight || format != m_swsSrcFormat) {
        // 스트림 도중 해상도나 픽셀 포맷이 바뀌면 이전 크기로 만든 버퍼에 쓰면 안 된다.
        if (!initScaler(frame->width, frame->height, format)) {
            return QImage();
        }
    }

    sws_scale(m_swsCtx,
              frame->data, frame->linesize, 0, m_swsHeight,
              m_frameRGB->data, m_frameRGB->linesize);

    QImage img(m_frameRGB->data[0], m_swsWidth, m_swsHeight,
               m_frameRGB->linesize[0], QImage::Format_RGB32);

    return img.copy();
}
