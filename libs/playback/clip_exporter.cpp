#include "clip_exporter.h"
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QThread>
#include <QUuid>
#include <QVector>
#include <atomic>
#include <memory>
#include "recording_store.h"

extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/mathematics.h>
}

namespace {

constexpr AVRational kMsBase = {1, 1000};
// 앞 세그먼트의 끝과 다음 세그먼트의 시작(PC 시각)이 이만큼 안쪽이면 이어진 녹화로 본다.
constexpr qint64 kContiguousMs = 2000;

QString avError(int code) {
    char text[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(code, text, sizeof(text));
    return QString::fromLatin1(text);
}

// 작업 스레드. FFmpeg 컨텍스트는 run() 안에서만 만들고 cleanup() 으로 모두 놓는다.
class ClipJob : public QThread {
public:
    ClipJob(QList<RecordingInfo> segments, qint64 fromMs, qint64 toMs, QString outputPath, QObject* parent)
        : QThread(parent), m_segments(std::move(segments)), m_fromMs(fromMs), m_toMs(toMs),
          m_outputPath(std::move(outputPath)) {}

    ~ClipJob() override {
        m_cancel = true;
        wait();
    }

    const ClipResult& result() const { return m_result; }

protected:
    void run() override {
        const bool ok = remux();
        cleanup(ok);
        if (!ok) {
            QFile::remove(m_outputPath);
            m_result.ok = false;
            m_result.filePath.clear();
            if (m_result.errorCode.isEmpty()) {
                m_result.httpStatus = 500;
                m_result.errorCode = "export_failed";
            }
        }
    }

private:
    bool fail(int status, const QString& code, const QString& message) {
        m_result.httpStatus = status;
        m_result.errorCode = code;
        m_result.errorMessage = message;
        return false;
    }

    bool openInput(const RecordingInfo& segment) {
        closeInput();
        const QByteArray path = QDir::toNativeSeparators(segment.filePath).toUtf8();
        int ret = avformat_open_input(&m_in, path.constData(), nullptr, nullptr);
        if (ret < 0) {
            m_in = nullptr;
            qWarning().noquote() << "Clip export: cannot open" << segment.filePath << ":" << avError(ret);
            return false;
        }
        ret = avformat_find_stream_info(m_in, nullptr);
        if (ret < 0) {
            qWarning().noquote() << "Clip export: cannot read" << segment.filePath << ":" << avError(ret);
            return false;
        }
        return true;
    }

    void closeInput() {
        if (m_in) {
            avformat_close_input(&m_in);
        }
    }

    // 첫 세그먼트의 영상·오디오 스트림으로 출력 파일을 만든다.
    bool openOutput() {
        const QByteArray path = QDir::toNativeSeparators(m_outputPath).toUtf8();
        int ret = avformat_alloc_output_context2(&m_out, nullptr, "matroska", path.constData());
        if (ret < 0 || !m_out) {
            m_out = nullptr;
            return fail(500, "export_failed", "cannot create the output: " + avError(ret));
        }
        m_map.fill(-1, int(m_in->nb_streams));
        for (unsigned i = 0; i < m_in->nb_streams; ++i) {
            const AVCodecParameters* par = m_in->streams[i]->codecpar;
            if (par->codec_type != AVMEDIA_TYPE_VIDEO && par->codec_type != AVMEDIA_TYPE_AUDIO) {
                continue;
            }
            AVStream* stream = avformat_new_stream(m_out, nullptr);
            if (!stream || avcodec_parameters_copy(stream->codecpar, par) < 0) {
                return fail(500, "export_failed", "cannot set up the output streams");
            }
            stream->codecpar->codec_tag = 0;
            stream->time_base = m_in->streams[i]->time_base;
            m_map[int(i)] = stream->index;
            m_codecs.append(par->codec_id);
            if (par->codec_type == AVMEDIA_TYPE_VIDEO && m_videoOut < 0) {
                m_videoOut = stream->index;
            }
        }
        if (m_codecs.isEmpty()) {
            return fail(500, "export_failed", "the recording has no video or audio stream");
        }
        m_lastDts.fill(AV_NOPTS_VALUE, m_codecs.size());
        ret = avio_open(&m_out->pb, path.constData(), AVIO_FLAG_WRITE);
        if (ret < 0) {
            return fail(500, "export_failed", "cannot write the clip file: " + avError(ret));
        }
        ret = avformat_write_header(m_out, nullptr);
        if (ret < 0) {
            return fail(500, "export_failed", "cannot write the clip header: " + avError(ret));
        }
        m_headerWritten = true;
        return true;
    }

    // 다음 세그먼트가 첫 세그먼트와 같은 구성(스트림 수·순서·코덱)인지.
    bool sameLayout() const {
        if (int(m_in->nb_streams) != m_map.size()) {
            return false;
        }
        for (int i = 0; i < m_map.size(); ++i) {
            const AVCodecParameters* par = m_in->streams[i]->codecpar;
            const bool media = par->codec_type == AVMEDIA_TYPE_VIDEO || par->codec_type == AVMEDIA_TYPE_AUDIO;
            if (media != (m_map[i] >= 0) || (media && par->codec_id != m_codecs[m_map[i]])) {
                return false;
            }
        }
        return true;
    }

    bool remux() {
        qint64 baseMs = -1;       // 클립의 0 이 되는 시각(UTC ms): 첫 영상 키프레임
        qint64 writtenEndMs = 0;  // 지금까지 쓴 것의 끝(클립 시각, ms)
        qint64 lastWallMs = 0;
        bool reachedEnd = false;

        for (int index = 0; index < m_segments.size() && !reachedEnd; ++index) {
            const RecordingInfo& segment = m_segments[index];
            const qint64 segmentStartMs = segment.startTime.toMSecsSinceEpoch();
            if (!openInput(segment)) {
                if (!m_out) {
                    continue;   // 아직 아무것도 쓰지 않았으면 다음 세그먼트부터 시작한다
                }
                break;          // 중간의 파일이 없으면 거기까지만 담는다
            }
            if (!m_out) {
                if (!openOutput()) {
                    return false;
                }
                if (m_fromMs > segmentStartMs) {
                    // 요청 시각 바로 앞의 키프레임으로 간다. 실패하면 세그먼트 처음부터 담는다.
                    const qint64 target = av_rescale_q(m_fromMs - segmentStartMs, kMsBase, AV_TIME_BASE_Q);
                    if (av_seek_frame(m_in, -1, target, AVSEEK_FLAG_BACKWARD) < 0) {
                        av_seek_frame(m_in, -1, 0, AVSEEK_FLAG_BACKWARD);
                    }
                }
            } else if (!sameLayout()) {
                qWarning().noquote() << "Clip export: the stream layout changes at" << segment.filePath << "- the clip ends there";
                break;
            }

            // 이 세그먼트의 0 이 클립의 어느 시각인지. 앞 세그먼트에 이어져 있으면 PC 시각 대신 앞의 끝에 붙인다
            // (세그먼트 시작 시각과 패킷 시각의 시계가 달라 몇 ms 씩 어긋나기 때문).
            qint64 offsetMs = 0;
            if (baseMs >= 0) {
                const qint64 wallOffset = segmentStartMs - baseMs;
                offsetMs = qAbs(wallOffset - writtenEndMs) <= kContiguousMs ? writtenEndMs : qMax(wallOffset, writtenEndMs);
            }

            AVPacket* packet = av_packet_alloc();
            while (!m_cancel) {
                const int ret = av_read_frame(m_in, packet);
                if (ret < 0) {
                    break;   // 세그먼트 끝(또는 읽기 오류): 다음 세그먼트로
                }
                const int out = packet->stream_index < m_map.size() ? m_map[packet->stream_index] : -1;
                if (out < 0) {
                    av_packet_unref(packet);
                    continue;
                }
                if (packet->dts == AV_NOPTS_VALUE) {
                    packet->dts = packet->pts;
                }
                if (packet->pts == AV_NOPTS_VALUE) {
                    packet->pts = packet->dts;
                }
                if (packet->dts == AV_NOPTS_VALUE) {
                    av_packet_unref(packet);
                    continue;
                }
                const AVRational inBase = m_in->streams[packet->stream_index]->time_base;
                const qint64 inFileMs = av_rescale_q(packet->dts, inBase, kMsBase);
                const qint64 wallMs = segmentStartMs + inFileMs;
                const bool video = out == m_videoOut;

                if (baseMs < 0) {
                    // 첫 영상 키프레임이 나올 때까지 버린다(영상이 없는 녹화면 첫 패킷부터).
                    if (m_videoOut >= 0 && !(video && (packet->flags & AV_PKT_FLAG_KEY))) {
                        av_packet_unref(packet);
                        continue;
                    }
                    baseMs = wallMs;
                    offsetMs = -inFileMs;
                }
                if (wallMs >= m_toMs && (video || m_videoOut < 0)) {
                    reachedEnd = true;
                    av_packet_unref(packet);
                    break;
                }
                if (wallMs >= m_toMs) {
                    av_packet_unref(packet);
                    continue;
                }

                AVStream* stream = m_out->streams[out];
                const qint64 shift = av_rescale_q(offsetMs, kMsBase, stream->time_base);
                qint64 dts = av_rescale_q(packet->dts, inBase, stream->time_base) + shift;
                qint64 pts = av_rescale_q(packet->pts, inBase, stream->time_base) + shift;
                if (m_lastDts[out] != AV_NOPTS_VALUE && dts <= m_lastDts[out]) {
                    dts = m_lastDts[out] + 1;   // MKV 쓰기는 뒤로 가는 dts 를 받지 않는다
                }
                if (pts < dts) {
                    pts = dts;
                }
                m_lastDts[out] = dts;
                const qint64 duration = av_rescale_q(packet->duration, inBase, stream->time_base);
                const qint64 endMs = av_rescale_q(dts + qMax<qint64>(duration, 0), stream->time_base, kMsBase);
                writtenEndMs = qMax(writtenEndMs, endMs);
                if (video || m_videoOut < 0) {
                    lastWallMs = wallMs + av_rescale_q(qMax<qint64>(packet->duration, 0), inBase, kMsBase);
                }

                packet->stream_index = out;
                packet->dts = dts;
                packet->pts = pts;
                packet->duration = duration;
                packet->pos = -1;
                const int written = av_interleaved_write_frame(m_out, packet);   // 패킷을 넘겨받아 비운다
                if (written < 0) {
                    av_packet_free(&packet);
                    return fail(500, "export_failed", "cannot write the clip (disk full?): " + avError(written));
                }
                ++m_packets;
            }
            av_packet_free(&packet);
            if (baseMs >= 0) {
                ++m_result.segments;
            }
        }

        if (m_cancel) {
            return fail(500, "export_failed", "cancelled");
        }
        if (!m_out || baseMs < 0 || m_packets == 0) {
            return fail(404, "no_recording", "There is no readable recording in this range");
        }
        const int ret = av_write_trailer(m_out);
        m_headerWritten = false;
        if (ret < 0) {
            return fail(500, "export_failed", "cannot finish the clip: " + avError(ret));
        }
        m_result.ok = true;
        m_result.httpStatus = 200;
        m_result.filePath = m_outputPath;
        m_result.startMs = baseMs;
        m_result.endMs = qMax(lastWallMs, baseMs);
        return true;
    }

    void cleanup(bool finished) {
        closeInput();
        if (m_out) {
            if (m_headerWritten && !finished) {
                av_write_trailer(m_out);
            }
            if (m_out->pb) {
                avio_closep(&m_out->pb);
            }
            avformat_free_context(m_out);
            m_out = nullptr;
        }
        m_headerWritten = false;
    }

    const QList<RecordingInfo> m_segments;
    const qint64 m_fromMs;
    const qint64 m_toMs;
    const QString m_outputPath;
    std::atomic<bool> m_cancel{false};
    ClipResult m_result;

    AVFormatContext* m_in = nullptr;
    AVFormatContext* m_out = nullptr;
    bool m_headerWritten = false;
    QVector<int> m_map;                 // 입력 스트림 번호 → 출력 스트림 번호(-1: 담지 않음)
    QVector<AVCodecID> m_codecs;        // 출력 스트림별 코덱
    QVector<qint64> m_lastDts;          // 출력 스트림별 마지막 dts
    int m_videoOut = -1;
    qint64 m_packets = 0;
};

} // namespace

ClipExporter::ClipExporter(RecordingStore* store, QObject* parent)
    : QObject(parent), m_store(store) {
    // 지난 실행이 남긴 임시 파일(받는 도중 엔진이 죽은 경우).
    QDir folder(workFolder());
    const QStringList leftovers = folder.entryList({"*.mkv"}, QDir::Files);
    for (const QString& name : leftovers) {
        folder.remove(name);
    }
}

ClipExporter::~ClipExporter() = default;   // 돌고 있는 작업은 자식이라 여기서 취소되고 끝날 때까지 기다린다

QString ClipExporter::workFolder() {
    return QDir(QDir::tempPath()).filePath("vms_engine_export");
}

void ClipExporter::exportClip(const QString& cameraId, qint64 fromMs, qint64 toMs, ClipCallback callback) {
    const auto reject = [&callback](int status, const QString& code, const QString& message) {
        ClipResult result;
        result.httpStatus = status;
        result.errorCode = code;
        result.errorMessage = message;
        callback(result);
    };
    if (toMs <= fromMs) {
        reject(400, "invalid_time_range", "to must be later than from");
        return;
    }
    if (toMs - fromMs > MAX_RANGE_MS) {
        reject(400, "range_too_long", QString("A clip can be at most %1 minutes long").arg(MAX_RANGE_MS / 60000));
        return;
    }
    if (m_jobs >= MAX_JOBS) {
        reject(503, "export_busy", "Other clips are being made. Try again in a moment");
        return;
    }

    // 닫힌 세그먼트만. 쓰는 중인 MKV 는 끝이 맺어지지 않아 읽을 수 없다.
    QList<RecordingInfo> segments;
    bool recordingNow = false;
    const QList<RecordingInfo> found = m_store->searchRecordings(cameraId, QDateTime::fromMSecsSinceEpoch(fromMs).toUTC(),
                                                                 QDateTime::fromMSecsSinceEpoch(toMs).toUTC());
    for (const RecordingInfo& info : found) {
        if (!info.endTime.isValid()) {
            recordingNow = true;
        } else if (info.endTime.toMSecsSinceEpoch() > fromMs && info.startTime.toMSecsSinceEpoch() < toMs) {
            segments.append(info);
        }
    }
    if (segments.isEmpty()) {
        if (recordingNow) {
            reject(409, "recording_in_progress", "This part is still being recorded. Try again after the segment is closed");
        } else {
            reject(404, "no_recording", "There is no recording in this range");
        }
        return;
    }
    if (!QDir().mkpath(workFolder())) {
        reject(500, "export_failed", "cannot create the work folder " + workFolder());
        return;
    }

    const QString output = QDir(workFolder()).filePath(QUuid::createUuid().toString(QUuid::WithoutBraces) + ".mkv");
    auto* job = new ClipJob(segments, fromMs, toMs, output, this);
    auto timer = std::make_shared<QElapsedTimer>();
    timer->start();
    ++m_jobs;
    connect(job, &QThread::finished, this, [this, job, cameraId, timer, callback = std::move(callback)]() {
        --m_jobs;
        const ClipResult result = job->result();
        job->deleteLater();
        if (result.ok) {
            qInfo().noquote() << QString("Clip export: camera %1, %2 - %3 UTC, %4 segment(s), %5 MB, made in %6 ms")
                .arg(cameraId,
                     QDateTime::fromMSecsSinceEpoch(result.startMs).toUTC().toString("yyyy-MM-dd HH:mm:ss.zzz"),
                     QDateTime::fromMSecsSinceEpoch(result.endMs).toUTC().toString("HH:mm:ss.zzz"))
                .arg(result.segments)
                .arg(QFileInfo(result.filePath).size() / (1024.0 * 1024.0), 0, 'f', 1)
                .arg(timer->elapsed());
        } else {
            qWarning().noquote() << "Clip export failed:" << cameraId << result.errorCode << result.errorMessage;
        }
        callback(result);
    });
    job->start();
}
