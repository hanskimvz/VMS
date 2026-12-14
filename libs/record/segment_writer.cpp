#include "segment_writer.h"
#include <QFile>
#include <QDir>
#include <QFileInfo>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/mathematics.h>
}

namespace {
QString avError(int code) {
    char buf[256];
    av_strerror(code, buf, sizeof(buf));
    return QString::fromUtf8(buf);
}
} // namespace

SegmentWriter::~SegmentWriter() {
    close();
}

bool SegmentWriter::open(const QString& path, AVFormatContext* input, const std::vector<int>& streamMap, QString* error) {
    close();

    QDir dir = QFileInfo(path).absoluteDir();
    if (!dir.exists() && !dir.mkpath(".")) {
        *error = QString("Cannot create folder: %1").arg(dir.absolutePath());
        return false;
    }

    const QByteArray pathUtf8 = path.toUtf8();
    int ret = avformat_alloc_output_context2(&m_ctx, nullptr, "matroska", pathUtf8.constData());
    if (ret < 0 || !m_ctx) {
        *error = QString("Failed to create output context: %1").arg(avError(ret));
        m_ctx = nullptr;
        return false;
    }

    m_streamMap = streamMap;
    for (unsigned int i = 0; i < input->nb_streams && i < m_streamMap.size(); ++i) {
        if (m_streamMap[i] < 0) {
            continue;
        }
        AVStream* out = avformat_new_stream(m_ctx, nullptr);
        if (!out) {
            *error = "Failed to create output stream";
            cleanup();
            return false;
        }
        ret = avcodec_parameters_copy(out->codecpar, input->streams[i]->codecpar);
        if (ret < 0) {
            *error = QString("Failed to copy codec parameters: %1").arg(avError(ret));
            cleanup();
            return false;
        }
        out->codecpar->codec_tag = 0;   // 입력 컨테이너의 태그는 MKV 에서 의미가 없다
        out->time_base = input->streams[i]->time_base;
    }
    m_lastDts.assign(m_ctx->nb_streams, AV_NOPTS_VALUE);

    ret = avio_open(&m_ctx->pb, pathUtf8.constData(), AVIO_FLAG_WRITE);
    if (ret < 0) {
        *error = QString("Failed to open %1: %2").arg(path, avError(ret));
        cleanup();
        return false;
    }

    ret = avformat_write_header(m_ctx, nullptr);
    if (ret < 0) {
        *error = QString("Failed to write header: %1").arg(avError(ret));
        cleanup();
        return false;
    }

    m_headerWritten = true;
    m_startUs = AV_NOPTS_VALUE;
    return true;
}

bool SegmentWriter::write(AVPacket* packet, const AVStream* inputStream, QString* error) {
    if (!m_ctx || !m_headerWritten) {
        *error = "Segment is not open";
        return false;
    }
    const int in = packet->stream_index;
    if (in < 0 || in >= static_cast<int>(m_streamMap.size()) || m_streamMap[in] < 0) {
        return true;
    }
    // 시험용: VMS_TEST_WRITE_FAIL_FILE 에 적은 파일이 있는 동안 쓰기가 실패한 것으로 친다
    // (가득 찬 디스크를 만들지 않고 세그먼트 도중의 쓰기 실패를 일으켜 보려는 것).
    static const QString failFlag = qEnvironmentVariable("VMS_TEST_WRITE_FAIL_FILE");
    if (!failFlag.isEmpty() && QFile::exists(failFlag)) {
        *error = "Simulated write error (VMS_TEST_WRITE_FAIL_FILE)";
        return false;
    }
    const int outIndex = m_streamMap[in];
    const AVStream* out = m_ctx->streams[outIndex];

    // RTSP 는 dts 없이 pts 만 주는 경우가 있다.
    if (packet->dts == AV_NOPTS_VALUE) packet->dts = packet->pts;
    if (packet->pts == AV_NOPTS_VALUE) packet->pts = packet->dts;
    if (packet->dts == AV_NOPTS_VALUE) {
        return true;
    }

    if (m_startUs == AV_NOPTS_VALUE) {
        m_startUs = av_rescale_q(packet->dts, inputStream->time_base, AV_TIME_BASE_Q);
    }
    const int64_t offset = av_rescale_q(m_startUs, AV_TIME_BASE_Q, inputStream->time_base);
    packet->pts -= offset;
    packet->dts -= offset;
    av_packet_rescale_ts(packet, inputStream->time_base, out->time_base);

    // 세그먼트 시작(영상 키프레임)보다 앞선 오디오 패킷
    if (packet->dts < 0) {
        return true;
    }
    // 먹서는 스트림 안에서 dts 가 늘어나기를 요구한다. 카메라 타임스탬프가 뒤로 튀면 최소한으로 민다.
    int64_t& last = m_lastDts[outIndex];
    if (last != AV_NOPTS_VALUE && packet->dts <= last) {
        packet->dts = last + 1;
    }
    if (packet->pts < packet->dts) {
        packet->pts = packet->dts;
    }
    last = packet->dts;

    packet->stream_index = outIndex;
    packet->pos = -1;

    const int ret = av_interleaved_write_frame(m_ctx, packet);
    if (ret < 0) {
        *error = QString("Write failed: %1").arg(avError(ret));
        return false;
    }
    return true;
}

void SegmentWriter::close() {
    if (m_ctx && m_headerWritten) {
        av_write_trailer(m_ctx);
    }
    cleanup();
}

void SegmentWriter::cleanup() {
    if (m_ctx) {
        if (m_ctx->pb) {
            avio_closep(&m_ctx->pb);
        }
        avformat_free_context(m_ctx);
        m_ctx = nullptr;
    }
    m_headerWritten = false;
    m_streamMap.clear();
    m_lastDts.clear();
    m_startUs = AV_NOPTS_VALUE;
}
