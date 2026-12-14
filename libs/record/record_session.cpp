#include "record_session.h"
#include "app_settings.h"
#include "stream_hub.h"
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QtEndian>
#include <QUrl>
#include <QUuid>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/dict.h>
}

namespace {

QString avError(int code) {
    char buf[256];
    av_strerror(code, buf, sizeof(buf));
    return QString::fromUtf8(buf);
}

// rtsp://host/path → rtsp://user:pass@host/path. 특수문자가 든 자격 증명도 깨지지 않게 퍼센트 인코딩한다.
QString withCredentials(const QString& url, const QString& username, const QString& password) {
    if (username.isEmpty() || url.contains('@')) {
        return url;
    }
    const int protoEnd = url.indexOf("://");
    if (protoEnd <= 0) {
        return url;
    }
    return url.left(protoEnd + 3)
        + QString::fromLatin1(QUrl::toPercentEncoding(username)) + ':'
        + QString::fromLatin1(QUrl::toPercentEncoding(password)) + '@'
        + url.mid(protoEnd + 3);
}

// Annex B 바이트열에서 첫 슬라이스(VCL NAL) 앞에 SPS 가 있는지 본다.
bool hasParameterSets(AVCodecID codec, const uint8_t* data, int size) {
    for (int i = 0; i + 3 < size; ++i) {
        if (data[i] != 0 || data[i + 1] != 0) {
            continue;
        }
        int header = -1;
        if (data[i + 2] == 1) {
            header = i + 3;
        } else if (data[i + 2] == 0 && i + 4 < size && data[i + 3] == 1) {
            header = i + 4;
        }
        if (header < 0 || header >= size) {
            continue;
        }
        if (codec == AV_CODEC_ID_H264) {
            const int type = data[header] & 0x1f;
            if (type == 7) return true;                 // SPS
            if (type >= 1 && type <= 5) return false;   // 슬라이스가 먼저 나왔다
        } else {
            const int type = (data[header] >> 1) & 0x3f;
            if (type == 33) return true;                // SPS
            if (type < 32) return false;                // VCL
        }
        i = header;
    }
    return false;
}

bool isAnnexB(const uint8_t* data, int size) {
    return size >= 4 && data[0] == 0 && data[1] == 0 && (data[2] == 1 || (data[2] == 0 && data[3] == 1));
}

} // namespace

RecordSession::RecordSession(const Config& config, QObject* parent)
    : QThread(parent)
    , m_config(config)
{
}

RecordSession::~RecordSession() {
    stop();
}

void RecordSession::requestStop() {
    m_abortRequested = true;
}

void RecordSession::stop() {
    requestStop();
    if (isRunning()) {
        wait();
    }
}

// FFmpeg 이 블로킹 I/O 중에 주기적으로 부른다. 1 을 돌려주면 진행 중인 호출이 AVERROR_EXIT 로 끝난다.
int RecordSession::interruptCallback(void* opaque) {
    auto* self = static_cast<RecordSession*>(opaque);
    return (self && self->m_abortRequested.load()) ? 1 : 0;
}

void RecordSession::run() {
    m_liveClock.start();
    while (!m_abortRequested) {
        QString error;
        if (m_config.hub) {
            m_config.hub->setState(m_config.hubKey, "connecting");
        }
        if (openInput(&error)) {
            readLoop(&error);
        }
        finishSegment();
        closeInput();

        if (m_abortRequested) {
            break;
        }
        emit disconnected(m_config.cameraId, error);
        if (m_config.hub) {
            m_config.hub->setState(m_config.hubKey, "reconnecting", error);
        }

        for (int waited = 0; waited < RETRY_DELAY_MS && !m_abortRequested; waited += 100) {
            msleep(100);
        }
    }
}

bool RecordSession::openInput(QString* error) {
    m_input = avformat_alloc_context();
    if (!m_input) {
        *error = "Failed to allocate format context";
        return false;
    }
    m_input->interrupt_callback.callback = &RecordSession::interruptCallback;
    m_input->interrupt_callback.opaque = this;

    AVDictionary* options = nullptr;
    // 전송 방식과 타임아웃은 시스템 설정(Network / ONVIF)에서 온다. 재접속할 때마다 다시 읽는다. 기본은 TCP, 5초.
    const AppSettings settings;
    av_dict_set(&options, "rtsp_transport", settings.rtspTransport().toLatin1().constData(), 0);
    // 소켓 I/O 타임아웃(µs). 이 시간 동안 아무것도 안 오면 끊긴 것으로 본다.
    av_dict_set_int(&options, "timeout", static_cast<int64_t>(settings.rtspTimeoutMs()) * 1000, 0);

    const QString fullUrl = withCredentials(m_config.url, m_config.username, m_config.password);
    int ret = avformat_open_input(&m_input, fullUrl.toUtf8().constData(), nullptr, &options);
    av_dict_free(&options);
    if (ret < 0) {
        m_input = nullptr;   // 실패하면 avformat_open_input 이 컨텍스트를 해제한다
        *error = QString("Failed to open stream: %1").arg(avError(ret));
        return false;
    }

    // 코덱 파라미터(SPS/PPS, 해상도)를 채운다. 접속 직후 잠깐 스트림을 들여다볼 뿐, 이후 녹화 중에는 디코드하지 않는다.
    ret = avformat_find_stream_info(m_input, nullptr);
    if (ret < 0) {
        *error = QString("Failed to read stream info: %1").arg(avError(ret));
        return false;
    }

    const AVOutputFormat* mkv = av_guess_format("matroska", nullptr, nullptr);
    m_videoIndex = -1;
    m_hasAudio = false;
    m_liveAudioIndex = -1;
    m_streamMap.assign(m_input->nb_streams, -1);
    m_isMetadata.assign(m_input->nb_streams, false);
    m_metadataSeen = false;
    m_parser.reset();

    QStringList summary;
    int nextOut = 0;
    for (unsigned int i = 0; i < m_input->nb_streams; ++i) {
        const AVCodecParameters* par = m_input->streams[i]->codecpar;
        const char* codecName = avcodec_get_name(par->codec_id);

        if (par->codec_type == AVMEDIA_TYPE_VIDEO && m_videoIndex < 0) {
            m_videoIndex = static_cast<int>(i);
            m_streamMap[i] = nextOut++;
            summary << QString("video %1 %2x%3").arg(codecName).arg(par->width).arg(par->height);
        } else if (par->codec_type == AVMEDIA_TYPE_AUDIO && !m_hasAudio) {
            if (m_liveAudioIndex < 0) {
                m_liveAudioIndex = static_cast<int>(i);
            }
            // MKV 에 그대로 담을 수 있는 오디오만 담는다. 아니면 영상만 녹화한다.
            if (mkv && avformat_query_codec(mkv, par->codec_id, FF_COMPLIANCE_NORMAL) == 1) {
                m_hasAudio = true;
                m_streamMap[i] = nextOut++;
                summary << QString("audio %1").arg(codecName);
            } else {
                summary << QString("audio %1 (skipped)").arg(codecName);
            }
        } else if (par->codec_type == AVMEDIA_TYPE_DATA) {
            // ONVIF 메타데이터 트랙. FFmpeg 은 내용을 해석하지 않고 페이로드만 넘겨준다.
            m_isMetadata[i] = true;
            summary << "metadata";
        }
    }

    if (m_videoIndex < 0) {
        *error = "No video stream found";
        return false;
    }

    emit connected(m_config.cameraId, summary.join(", "));
    publishTracks();
    return true;
}

void RecordSession::closeInput() {
    if (m_input) {
        avformat_close_input(&m_input);
    }
    m_videoIndex = -1;
    m_streamMap.clear();
    m_isMetadata.clear();
}

void RecordSession::readLoop(QString* error) {
    AVPacket* packet = av_packet_alloc();
    if (!packet) {
        *error = "Failed to allocate packet";
        return;
    }

    while (!m_abortRequested) {
        const int ret = av_read_frame(m_input, packet);
        if (ret < 0) {
            *error = QString("Stream ended: %1").arg(avError(ret));
            break;
        }

        const int index = packet->stream_index;
        // 중계를 먼저 한다. 디스크 쓰기가 느려져도 라이브가 그만큼 늦어지지 않는다.
        if (m_config.hub && (index == m_videoIndex || index == m_liveAudioIndex)) {
            publishPacket(packet);
        }
        if (m_config.record && index >= 0 && index < static_cast<int>(m_streamMap.size())) {
            if (m_isMetadata[index]) {
                handleMetadataPacket(packet);
            } else if (m_streamMap[index] >= 0) {
                handleMediaPacket(packet);
            }
        }
        av_packet_unref(packet);
    }

    av_packet_free(&packet);
}

// 디스크에 쓰지 못해도 접속은 끊지 않는다. 예전에는 쓰기 실패가 "카메라 끊김"으로 처리되어
// 5초마다 다시 붙었다 끊기기를 되풀이했고, 그동안 라이브도 함께 끊겼다.
void RecordSession::onWriteFailed(const QString& reason) {
    m_writeRetryClock.restart();
    if (!m_writeFailed) {
        m_writeFailed = true;
        emit recordingFailed(m_config.cameraId, reason);
    }
}

void RecordSession::handleMediaPacket(AVPacket* packet) {
    const bool videoKeyframe = packet->stream_index == m_videoIndex && (packet->flags & AV_PKT_FLAG_KEY);
    if (m_writeFailed && !m_writer.isOpen() && m_writeRetryClock.elapsed() < WRITE_RETRY_MS) {
        return;   // 조금 뒤에 다시 열어 본다
    }

    // 세그먼트는 영상 키프레임에서만 나눈다. 그래야 각 파일이 처음부터 단독으로 재생된다.
    if (m_writer.isOpen() && videoKeyframe
        && m_segmentClock.elapsed() >= static_cast<qint64>(m_config.segmentSeconds) * 1000) {
        finishSegment();
    }
    if (!m_writer.isOpen()) {
        if (!videoKeyframe) {
            return;   // 첫 키프레임을 기다린다
        }
        QString error;
        if (!startSegment(&error)) {
            onWriteFailed(error);
            return;
        }
    }

    QString error;
    if (!m_writer.write(packet, m_input->streams[packet->stream_index], &error)) {
        finishSegment();
        onWriteFailed(error);
        return;
    }
    ++m_segmentPackets;
    if (m_writeFailed && m_segmentClock.elapsed() >= WRITE_HEALTHY_MS) {
        m_writeFailed = false;
        emit recordingResumed(m_config.cameraId);
    }
}

// 라이브 트랙 번호는 고정이다: 0 = 영상, 1 = 오디오(있을 때).
void RecordSession::publishTracks() {
    if (!m_config.hub) {
        return;
    }
    QList<MediaTrackInfo> tracks;
    const auto extradataOf = [](const AVCodecParameters* par) {
        return par->extradata_size > 0
            ? QByteArray(reinterpret_cast<const char*>(par->extradata), par->extradata_size) : QByteArray();
    };

    const AVCodecParameters* video = m_input->streams[m_videoIndex]->codecpar;
    MediaTrackInfo videoTrack;
    videoTrack.index = 0;
    videoTrack.kind = "video";
    videoTrack.codec = avcodec_get_name(video->codec_id);
    videoTrack.width = video->width;
    videoTrack.height = video->height;
    videoTrack.extradata = extradataOf(video);
    tracks.append(videoTrack);

    if (m_liveAudioIndex >= 0) {
        const AVCodecParameters* audio = m_input->streams[m_liveAudioIndex]->codecpar;
        MediaTrackInfo audioTrack;
        audioTrack.index = 1;
        audioTrack.kind = "audio";
        audioTrack.codec = avcodec_get_name(audio->codec_id);
        audioTrack.sampleRate = audio->sample_rate;
        audioTrack.channels = audio->ch_layout.nb_channels;
        audioTrack.extradata = extradataOf(audio);
        tracks.append(audioTrack);
    }

    // 재접속하면 카메라의 pts 는 새로 시작한다. 연결 안에서 pts 가 뒤로 가지 않도록 이어 붙일 자리를 정한다.
    m_livePtsStarted = false;
    m_livePtsBaseUs = qMax(m_liveLastPtsUs + 1, m_liveClock.nsecsElapsed() / 1000);

    m_config.hub->setTracks(m_config.hubKey, tracks);
    m_config.hub->setState(m_config.hubKey, "streaming");
}

void RecordSession::publishPacket(const AVPacket* packet) {
    if (packet->size <= 0) {
        return;
    }
    const AVStream* stream = m_input->streams[packet->stream_index];
    const bool video = packet->stream_index == m_videoIndex;

    auto media = std::make_shared<MediaPacket>();
    media->track = video ? 0 : 1;
    media->video = video;
    media->keyframe = packet->flags & AV_PKT_FLAG_KEY;
    media->wallClockMs = QDateTime::currentMSecsSinceEpoch();

    const int64_t rawPts = packet->pts != AV_NOPTS_VALUE ? packet->pts : packet->dts;
    if (rawPts == AV_NOPTS_VALUE) {
        media->ptsUs = m_liveLastPtsUs + 1;
    } else {
        const qint64 ptsUs = av_rescale_q(rawPts, stream->time_base, AVRational{1, 1000000});
        if (!m_livePtsStarted) {
            m_livePtsStarted = true;
            m_livePtsOriginUs = ptsUs;
        }
        media->ptsUs = qMax<qint64>(0, m_livePtsBaseUs + (ptsUs - m_livePtsOriginUs));
    }
    m_liveLastPtsUs = qMax(m_liveLastPtsUs, media->ptsUs);

    // 받는 쪽이 어느 키프레임에서든 디코드를 시작할 수 있게, 키프레임에 파라미터 세트가 없으면 앞에 붙인다.
    // (RTSP 로 받은 H.264/H.265 는 Annex B 이고, 카메라 대부분은 키프레임마다 SPS/PPS 를 함께 보낸다.)
    const AVCodecParameters* par = stream->codecpar;
    const bool needsCheck = video && media->keyframe && par->extradata_size > 0
        && (par->codec_id == AV_CODEC_ID_H264 || par->codec_id == AV_CODEC_ID_HEVC)
        && isAnnexB(par->extradata, par->extradata_size)
        && isAnnexB(packet->data, packet->size)
        && !hasParameterSets(par->codec_id, packet->data, packet->size);
    if (needsCheck) {
        media->payload.reserve(par->extradata_size + packet->size);
        media->payload.append(reinterpret_cast<const char*>(par->extradata), par->extradata_size);
        media->payload.append(reinterpret_cast<const char*>(packet->data), packet->size);
    } else {
        media->payload = QByteArray(reinterpret_cast<const char*>(packet->data), packet->size);
    }

    m_config.hub->publish(m_config.hubKey, media);
}

void RecordSession::handleMetadataPacket(const AVPacket* packet) {
    if (packet->size <= 0) {
        return;
    }
    const QByteArray chunk(reinterpret_cast<const char*>(packet->data), packet->size);

    if (!m_metadataSeen) {
        m_metadataSeen = true;
        // ONVIF 메타데이터는 XML 이다. 그 밖의 것은 제조사 전용 형식이라 지금 파서로는 이벤트가 나오지 않는다.
        const QByteArray head = chunk.left(64).trimmed();
        if (head.startsWith('<')) {
            qInfo().noquote() << QString("[%1] metadata track: XML (ONVIF)").arg(m_config.cameraName);
        } else {
            qWarning().noquote() << QString("[%1] metadata track is not ONVIF XML (first bytes: %2). "
                                            "No events will be parsed; use --dump-metadata to capture it.")
                .arg(m_config.cameraName, QString::fromLatin1(chunk.left(16).toHex(' ')));
        }
    }

    if (m_metadataDump.isOpen()) {
        const qint64 ms = qToLittleEndian(QDateTime::currentMSecsSinceEpoch());
        const quint32 size = qToLittleEndian(static_cast<quint32>(chunk.size()));
        m_metadataDump.write(reinterpret_cast<const char*>(&ms), sizeof(ms));
        m_metadataDump.write(reinterpret_cast<const char*>(&size), sizeof(size));
        m_metadataDump.write(chunk);
    }

    const QList<CameraEvent> events = m_parser.feed(chunk);
    for (CameraEvent event : events) {
        event.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        event.cameraId = m_config.cameraId;
        emit cameraEvent(event);
    }
}

QString RecordSession::buildSegmentPath(const QDateTime& localStart) const {
    // 폴더와 파일 이름은 운영자가 탐색기에서 찾기 쉽도록 PC 지역 시각으로 짓는다. DB 의 시각은 UTC 다.
    return QDir(m_config.storageRoot).filePath(
        QString("%1/%2/%3.mkv")
            .arg(m_config.cameraId,
                 localStart.toString("yyyy-MM-dd"),
                 localStart.toString("HHmmss")));
}

bool RecordSession::startSegment(QString* error) {
    const QDateTime now = QDateTime::currentDateTimeUtc();

    m_segment = RecordingInfo();
    m_segment.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_segment.cameraId = m_config.cameraId;
    m_segment.filePath = buildSegmentPath(now.toLocalTime());
    m_segment.startTime = now;
    m_segment.hasAudio = m_hasAudio;

    if (!m_writer.open(m_segment.filePath, m_input, m_streamMap, error)) {
        return false;
    }
    m_segmentClock.start();
    m_segmentPackets = 0;

    if (m_config.dumpMetadata) {
        QString dumpPath = m_segment.filePath;
        dumpPath.replace(dumpPath.size() - 4, 4, ".meta");
        m_metadataDump.setFileName(dumpPath);
        if (!m_metadataDump.open(QIODevice::WriteOnly)) {
            qWarning() << "RecordSession: cannot write metadata dump" << dumpPath;
        }
    }

    emit segmentStarted(m_segment);
    return true;
}

void RecordSession::finishSegment() {
    if (!m_writer.isOpen()) {
        return;
    }
    m_writer.close();
    if (m_metadataDump.isOpen()) {
        m_metadataDump.close();
    }
    if (m_segmentPackets == 0) {
        // 디스크가 가득 차면 파일은 열리고 첫 쓰기에서 실패한다. 다시 시도할 때마다 빈 녹화가 쌓이지 않게 한다.
        QFile::remove(m_segment.filePath);
        emit segmentDiscarded(m_segment);
        return;
    }
    m_segment.endTime = QDateTime::currentDateTimeUtc();
    m_segment.fileSize = QFileInfo(m_segment.filePath).size();
    emit segmentFinished(m_segment);
}
