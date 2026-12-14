// stream_tester.exe: 엔진의 라이브 중계를 받아 디코드해 보여 주고, 1초마다 수치를 찍는다.
//
//   stream_tester --camera <id|이름>            창에 영상을 띄운다 (--stream sub 로 서브 스트림)
//   stream_tester --no-display --duration 20    창 없이 20초 동안 수치만 (자동 확인용)
//   stream_tester --playback 2026-12-10T08:00:00Z --speed 2     녹화 재생 (--seek-after 5 로 5초 뒤 30초 뒤로 탐색)
//   stream_tester --freeze 8                    5초 뒤 8초 동안 멈춘다 (느린 클라이언트 흉내)
//
// 수치의 뜻:
//   fps / kbps   받은 영상 프레임 수와 양
//   relay        엔진이 카메라에서 패킷을 받은 시각(wallClock)부터 이 프로그램이 받은 시각까지. 엔진과 같은 PC 에서
//                돌릴 때만 맞다(두 PC 의 시계가 다르면 그 차이가 섞인다). 접속 직후의 따라잡기 프레임은 뺀다.
//   gaps         sequence 번호가 건너뛴 횟수 (전송 중 누락)
//   disc         엔진이 불연속 표시를 붙인 횟수 (엔진이 일부러 건너뜀: 이쪽이 느렸거나 카메라 재접속)

#include <QApplication>
#include <QCommandLineParser>
#include <QDateTime>
#include <QElapsedTimer>
#include <QImage>
#include <QPainter>
#include <QThread>
#include <QTimeZone>
#include <QTimer>
#include <QWidget>
#include <cstdio>

#include "engine_client.h"
#include "media_stream.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

namespace {

void say(const QString& line) {
    std::printf("%s\n", line.toLocal8Bit().constData());
    std::fflush(stdout);
}

class View : public QWidget {
public:
    void setImage(const QImage& image) {
        m_image = image;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.fillRect(rect(), Qt::black);
        if (!m_image.isNull()) {
            const QSize size = m_image.size().scaled(this->size(), Qt::KeepAspectRatio);
            const QRect target(QPoint((width() - size.width()) / 2, (height() - size.height()) / 2), size);
            painter.drawImage(target, m_image);
        }
    }

private:
    QImage m_image;
};

// 영상 트랙 하나의 디코더. 프레임은 Annex B 로 오므로 extradata 없이도 키프레임부터 풀 수 있다.
class Decoder {
public:
    ~Decoder() { cleanup(); }

    bool open(const MediaTrackInfo& track) {
        cleanup();
        const AVCodec* codec = avcodec_find_decoder_by_name(track.codec.toLatin1().constData());
        if (!codec) {
            return false;
        }
        m_context = avcodec_alloc_context3(codec);
        m_context->flags |= AV_CODEC_FLAG_LOW_DELAY;
        m_context->thread_count = 1;   // 프레임 스레딩은 지연을 만든다
        if (!track.extradata.isEmpty()) {
            m_context->extradata = static_cast<uint8_t*>(
                av_mallocz(static_cast<size_t>(track.extradata.size()) + AV_INPUT_BUFFER_PADDING_SIZE));
            memcpy(m_context->extradata, track.extradata.constData(), static_cast<size_t>(track.extradata.size()));
            m_context->extradata_size = static_cast<int>(track.extradata.size());
        }
        if (avcodec_open2(m_context, codec, nullptr) < 0) {
            cleanup();
            return false;
        }
        m_packet = av_packet_alloc();
        m_frame = av_frame_alloc();
        m_needKeyframe = true;
        return true;
    }

    void flush() {
        if (m_context) {
            avcodec_flush_buffers(m_context);
        }
        m_needKeyframe = true;
    }

    // 디코드된 그림이 있으면 image 에 담고 true. 한 패킷에서 여러 장이 나오면 마지막 것만 남긴다.
    bool decode(const MediaFrameHeader& header, const QByteArray& payload, QImage* image) {
        if (!m_context) {
            return false;
        }
        if (m_needKeyframe) {
            if (!header.isKeyframe()) {
                return false;
            }
            m_needKeyframe = false;
        }
        if (av_new_packet(m_packet, static_cast<int>(payload.size())) < 0) {
            return false;
        }
        memcpy(m_packet->data, payload.constData(), static_cast<size_t>(payload.size()));
        m_packet->pts = header.pts;
        const int sent = avcodec_send_packet(m_context, m_packet);
        av_packet_unref(m_packet);
        if (sent < 0) {
            ++m_errors;
            return false;
        }
        bool got = false;
        while (avcodec_receive_frame(m_context, m_frame) == 0) {
            got = convert(image) || got;
            av_frame_unref(m_frame);
        }
        return got;
    }

    int errors() const { return m_errors; }

private:
    bool convert(QImage* image) {
        m_scaler = sws_getCachedContext(m_scaler, m_frame->width, m_frame->height,
                                        static_cast<AVPixelFormat>(m_frame->format),
                                        m_frame->width, m_frame->height, AV_PIX_FMT_BGRA,
                                        SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
        if (!m_scaler) {
            return false;
        }
        QImage out(m_frame->width, m_frame->height, QImage::Format_RGB32);
        uint8_t* dst[4] = {out.bits(), nullptr, nullptr, nullptr};
        int dstStride[4] = {static_cast<int>(out.bytesPerLine()), 0, 0, 0};
        sws_scale(m_scaler, m_frame->data, m_frame->linesize, 0, m_frame->height, dst, dstStride);
        *image = out;
        return true;
    }

    void cleanup() {
        if (m_scaler) {
            sws_freeContext(m_scaler);
            m_scaler = nullptr;
        }
        av_frame_free(&m_frame);
        av_packet_free(&m_packet);
        avcodec_free_context(&m_context);
    }

    AVCodecContext* m_context = nullptr;
    AVPacket* m_packet = nullptr;
    AVFrame* m_frame = nullptr;
    SwsContext* m_scaler = nullptr;
    bool m_needKeyframe = true;
    int m_errors = 0;
};

struct Stats {
    // 1초 구간
    int videoFrames = 0;
    int audioFrames = 0;
    int decoded = 0;
    qint64 bytes = 0;
    qint64 relaySum = 0;
    qint64 relayMax = 0;
    int relayCount = 0;
    // 누적
    qint64 totalVideo = 0;
    qint64 totalDecoded = 0;
    qint64 totalRelaySum = 0;
    qint64 totalRelayCount = 0;
    qint64 totalRelayMax = 0;
    int gaps = 0;
    int discontinuities = 0;
    int catchUp = 0;
    qint64 firstFrameMs = -1;
    qint64 firstPictureMs = -1;
};

} // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QCoreApplication::setApplicationName("stream_tester");

    QCommandLineParser parser;
    parser.setApplicationDescription("Receives a live stream relayed by the VMS engine, decodes it and prints statistics.");
    parser.addHelpOption();
    QCommandLineOption urlOpt("url", "Engine address.", "url", EngineClient::defaultServerUrl().toString());
    QCommandLineOption cameraOpt("camera", "Camera id or name (default: the first camera).", "id|name");
    QCommandLineOption streamOpt("stream", "main or sub.", "main|sub", "main");
    QCommandLineOption playbackOpt("playback", "Play recordings from this time (ISO 8601 UTC) instead of live.", "time");
    QCommandLineOption speedOpt("speed", "Playback speed.", "x", "1");
    QCommandLineOption seekAfterOpt("seek-after", "Playback: after N seconds, seek 30 s back.", "seconds", "0");
    QCommandLineOption durationOpt("duration", "Exit after N seconds.", "seconds", "0");
    QCommandLineOption noDisplayOpt("no-display", "Do not open a window (still decodes).");
    QCommandLineOption noDecodeOpt("no-decode", "Do not decode (measure the relay only).");
    QCommandLineOption freezeOpt("freeze", "After 5 s, block for N seconds to imitate a slow client.", "seconds", "0");
    parser.addOptions({urlOpt, cameraOpt, streamOpt, playbackOpt, speedOpt, seekAfterOpt, durationOpt, noDisplayOpt, noDecodeOpt, freezeOpt});
    parser.process(app);

    const int durationSeconds = qMax(0, parser.value(durationOpt).toInt());
    const int freezeSeconds = qMax(0, parser.value(freezeOpt).toInt());
    const bool display = !parser.isSet(noDisplayOpt);
    const bool decode = !parser.isSet(noDecodeOpt);
    const QString wanted = parser.value(cameraOpt);
    const bool subStream = parser.value(streamOpt) == "sub";
    const QDateTime playbackStart = QDateTime::fromString(parser.value(playbackOpt), Qt::ISODate);
    const bool playback = parser.isSet(playbackOpt);
    const double speed = parser.value(speedOpt).toDouble();
    const int seekAfter = parser.value(seekAfterOpt).toInt();
    qint64 lastWallClock = 0;
    qint64 firstWallClock = 0;

    EngineClient client;
    client.setServerUrl(QUrl(parser.value(urlOpt)));
    client.setEventTopics({"camera.removed"});   // 이벤트는 쓰지 않는다. 최소한만 받는다
    MediaStream stream(&client);

    View view;
    if (display) {
        view.resize(960, 540);
        view.setWindowTitle("stream_tester");
        view.show();
    }

    Decoder decoder;
    Stats stats;
    QElapsedTimer sinceOpen;
    QHash<int, quint32> lastSequence;
    int videoTrack = -1;
    int exitCode = 0;

    const auto openStream = [&](const QString& cameraId) {
        sinceOpen.start();
        lastSequence.clear();
        if (playback) {
            stream.openPlayback(cameraId, playbackStart, speed > 0 ? speed : 1.0);
        } else {
            stream.openLive(cameraId, subStream);
        }
    };

    QObject::connect(&client, &EngineClient::connectFailed, &app, [&](const ApiResult& error) {
        say(QString("cannot connect to the engine: %1 %2").arg(error.errorCode, error.errorMessage));
        exitCode = 2;
        app.quit();
    });
    QObject::connect(&client, &EngineClient::connected, &app, [&]() {
        client.fetchCameras(&app, [&](const ApiResult& result, const QList<CameraInfo>& cameras) {
            if (!result.ok || cameras.isEmpty()) {
                say("no cameras on the engine");
                exitCode = 2;
                app.quit();
                return;
            }
            CameraInfo chosen = cameras.first();
            if (!wanted.isEmpty()) {
                bool found = false;
                for (const CameraInfo& camera : cameras) {
                    if (camera.id == wanted || camera.name == wanted) {
                        chosen = camera;
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    say(QString("no such camera: %1").arg(wanted));
                    exitCode = 2;
                    app.quit();
                    return;
                }
            }
            say(QString("camera: %1 (%2)").arg(chosen.name, chosen.id));
            view.setWindowTitle(QString("stream_tester - %1").arg(chosen.name));
            openStream(chosen.id);
        });
    });

    QObject::connect(&stream, &MediaStream::infoReceived, &app, [&](const QList<MediaTrackInfo>& tracks) {
        videoTrack = -1;
        for (const MediaTrackInfo& track : tracks) {
            if (track.kind == "video") {
                say(QString("info: track %1 video %2 %3x%4 extradata %5 B")
                    .arg(track.index).arg(track.codec).arg(track.width).arg(track.height).arg(track.extradata.size()));
                if (videoTrack < 0) {
                    videoTrack = track.index;
                    if (decode && !decoder.open(track)) {
                        say(QString("no decoder for %1").arg(track.codec));
                    }
                }
            } else {
                say(QString("info: track %1 audio %2 %3 Hz %4 ch")
                    .arg(track.index).arg(track.codec).arg(track.sampleRate).arg(track.channels));
            }
        }
    });
    QObject::connect(&stream, &MediaStream::stateChanged, &app, [&](const QString& state, const QString& error) {
        say(QString("state: %1 %2").arg(state, error));
    });
    QObject::connect(&stream, &MediaStream::gapReceived, &app, [&](const QDateTime& from, const QDateTime& to) {
        say(QString("gap: %1 -> %2").arg(from.toString(Qt::ISODateWithMs), to.toString(Qt::ISODateWithMs)));
    });
    QObject::connect(&stream, &MediaStream::endReceived, &app, [&]() {
        say(QString("end of recordings (last frame at %1)")
            .arg(QDateTime::fromMSecsSinceEpoch(lastWallClock, QTimeZone::UTC).toString(Qt::ISODateWithMs)));
    });
    QObject::connect(&stream, &MediaStream::failed, &app, [&](const QString& code, const QString& message) {
        say(QString("error: %1 %2").arg(code, message));
    });
    QObject::connect(&stream, &MediaStream::closed, &app, [&]() {
        say("closed by the engine");
        exitCode = 3;
        app.quit();
    });

    QObject::connect(&stream, &MediaStream::frameReceived, &app, [&](const MediaFrameHeader& header, const QByteArray& payload) {
        const auto last = lastSequence.constFind(header.track);
        if (last != lastSequence.constEnd() && header.sequence != last.value() + 1) {
            ++stats.gaps;
        }
        lastSequence.insert(header.track, header.sequence);

        if (header.track != videoTrack) {
            ++stats.audioFrames;
            return;
        }
        ++stats.videoFrames;
        ++stats.totalVideo;
        stats.bytes += payload.size();
        if (stats.firstFrameMs < 0) {
            stats.firstFrameMs = sinceOpen.elapsed();
        }
        if (header.isDiscontinuity()) {
            ++stats.discontinuities;
            decoder.flush();
        }
        lastWallClock = header.wallClock;
        if (firstWallClock == 0) {
            firstWallClock = header.wallClock;
            say(QString("first frame is from %1%2").arg(
                QDateTime::fromMSecsSinceEpoch(header.wallClock, QTimeZone::UTC).toString(Qt::ISODateWithMs),
                header.isCatchUp() ? " (catch-up)" : ""));
        }
        if (header.isCatchUp()) {
            ++stats.catchUp;
        } else if (!playback) {
            const qint64 relay = QDateTime::currentMSecsSinceEpoch() - header.wallClock;
            stats.relaySum += relay;
            stats.relayMax = qMax(stats.relayMax, relay);
            ++stats.relayCount;
            stats.totalRelaySum += relay;
            stats.totalRelayMax = qMax(stats.totalRelayMax, relay);
            ++stats.totalRelayCount;
        }
        if (decode) {
            QImage image;
            if (decoder.decode(header, payload, &image)) {
                ++stats.decoded;
                ++stats.totalDecoded;
                if (stats.firstPictureMs < 0) {
                    stats.firstPictureMs = sinceOpen.elapsed();
                    say(QString("first picture after %1 ms (%2x%3)").arg(stats.firstPictureMs).arg(image.width()).arg(image.height()));
                }
                if (display) {
                    view.setImage(image);
                }
            }
        }
    });

    QElapsedTimer running;
    running.start();
    QTimer statsTimer;
    QObject::connect(&statsTimer, &QTimer::timeout, &app, [&]() {
        if (!stream.isOpen()) {
            return;
        }
        if (playback) {
            say(QString("t=%1s video %2 fps, decoded %3, at %4, gaps %5 disc %6")
                .arg(running.elapsed() / 1000).arg(stats.videoFrames).arg(stats.decoded)
                .arg(QDateTime::fromMSecsSinceEpoch(lastWallClock, QTimeZone::UTC).toString("HH:mm:ss.zzz"))
                .arg(stats.gaps).arg(stats.discontinuities));
            stats.videoFrames = stats.audioFrames = stats.decoded = 0;
            stats.bytes = 0;
            return;
        }
        say(QString("t=%1s video %2 fps %3 kbps, decoded %4, audio %5, relay avg %6 ms max %7 ms, gaps %8 disc %9")
            .arg(running.elapsed() / 1000)
            .arg(stats.videoFrames)
            .arg(stats.bytes * 8 / 1000)
            .arg(stats.decoded)
            .arg(stats.audioFrames)
            .arg(stats.relayCount ? stats.relaySum / stats.relayCount : 0)
            .arg(stats.relayMax)
            .arg(stats.gaps)
            .arg(stats.discontinuities));
        stats.videoFrames = stats.audioFrames = stats.decoded = stats.relayCount = 0;
        stats.bytes = stats.relaySum = stats.relayMax = 0;
    });
    statsTimer.start(1000);

    if (freezeSeconds > 0) {
        QTimer::singleShot(5000, &app, [&]() {
            say(QString("freezing for %1 s ...").arg(freezeSeconds));
            QThread::sleep(static_cast<unsigned long>(freezeSeconds));
            say("... resumed");
        });
    }
    if (playback && seekAfter > 0) {
        QTimer::singleShot(seekAfter * 1000, &app, [&]() {
            const QDateTime target = QDateTime::fromMSecsSinceEpoch(lastWallClock - 30000, QTimeZone::UTC);
            say(QString("seeking to %1 ...").arg(target.toString(Qt::ISODateWithMs)));
            firstWallClock = 0;
            sinceOpen.start();
            stream.seek(target);
        });
    }
    if (durationSeconds > 0) {
        QTimer::singleShot(durationSeconds * 1000, &app, &QCoreApplication::quit);
    }

    client.connectToEngine();
    const int result = app.exec();

    say(QString("summary: video frames %1 (catch-up %2), decoded %3, decode errors %4, first frame %5 ms, first picture %6 ms, "
                "relay avg %7 ms max %8 ms, gaps %9, discontinuities %10")
        .arg(stats.totalVideo).arg(stats.catchUp).arg(stats.totalDecoded).arg(decoder.errors())
        .arg(stats.firstFrameMs).arg(stats.firstPictureMs)
        .arg(stats.totalRelayCount ? stats.totalRelaySum / stats.totalRelayCount : 0)
        .arg(stats.totalRelayMax).arg(stats.gaps).arg(stats.discontinuities));
    stream.close();
    return exitCode != 0 ? exitCode : result;
}
