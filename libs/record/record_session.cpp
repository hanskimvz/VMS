#include "record_session.h"
#include "app_settings.h"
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
    while (!m_abortRequested) {
        QString error;
        if (openInput(&error)) {
            readLoop(&error);
        }
        finishSegment();
        closeInput();

        if (m_abortRequested) {
            break;
        }
        emit disconnected(m_config.cameraId, error);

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
        bool ok = true;
        if (index >= 0 && index < static_cast<int>(m_streamMap.size())) {
            if (m_isMetadata[index]) {
                handleMetadataPacket(packet);
            } else if (m_streamMap[index] >= 0) {
                ok = handleMediaPacket(packet, error);
            }
        }
        av_packet_unref(packet);

        if (!ok) {
            break;
        }
    }

    av_packet_free(&packet);
}

bool RecordSession::handleMediaPacket(AVPacket* packet, QString* error) {
    const bool videoKeyframe = packet->stream_index == m_videoIndex && (packet->flags & AV_PKT_FLAG_KEY);

    // 세그먼트는 영상 키프레임에서만 나눈다. 그래야 각 파일이 처음부터 단독으로 재생된다.
    if (m_writer.isOpen() && videoKeyframe
        && m_segmentClock.elapsed() >= static_cast<qint64>(m_config.segmentSeconds) * 1000) {
        finishSegment();
    }
    if (!m_writer.isOpen()) {
        if (!videoKeyframe) {
            return true;   // 첫 키프레임을 기다린다
        }
        if (!startSegment(error)) {
            return false;
        }
    }

    return m_writer.write(packet, m_input->streams[packet->stream_index], error);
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
    m_segment.endTime = QDateTime::currentDateTimeUtc();
    m_segment.fileSize = QFileInfo(m_segment.filePath).size();
    emit segmentFinished(m_segment);
}
