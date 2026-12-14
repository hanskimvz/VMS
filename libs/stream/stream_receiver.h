#ifndef STREAM_RECEIVER_H
#define STREAM_RECEIVER_H

#include <QObject>
#include <QThread>
#include <QMutex>
#include <QImage>
#include <QElapsedTimer>
#include <QList>
#include <QWaitCondition>
#include <atomic>
#include <deque>
#include <memory>
#include "media_frame.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

struct VideoFrame {
    QImage image;
    int64_t pts = 0;
    int64_t dts = 0;
    bool isKeyFrame = false;
    // 이 그림의 실제 시각 (UTC ms). 엔진 중계로 받은 프레임에만 있다(라이브는 엔진 수신 시각, 재생은 녹화된 시각).
    qint64 wallClockMs = 0;
};

struct StreamStats {
    int64_t framesReceived = 0;
    int64_t framesDecoded = 0;
    int64_t framesDropped = 0;
    int64_t decodeErrors = 0;
    int64_t networkErrors = 0;
    double currentFps = 0;
    double avgDecodeTimeMs = 0;
    int64_t totalBytesReceived = 0;
};

// 영상 스트림 하나를 디코드해 frameReady(VideoFrame) 로 내는 스레드. 입력은 둘 중 하나다.
//
//   open(url, ...)   이 프로세스가 RTSP 로 직접 붙는다. 스레드가 접속하고, 읽고, 디코드한다.
//                    (카메라 추가 대화상자에서 비밀번호를 직접 넣었을 때의 미리보기)
//                    open() 은 주소만 기억하고 바로 돌아온다(네트워크를 건드리지 않는다). 접속은 start() 뒤에
//                    스레드에서 하고, 결과는 connected() 또는 error() + disconnected() 로 온다.
//   openRelay()      엔진이 중계해 주는 패킷을 받는다. 메인 스레드의 MediaStream 이 받은 것을
//                    setRelayTracks / pushRelayFrame 으로 넣어 주면 스레드는 디코드만 한다.
//                    VMS.exe 의 라이브 화면이 이 방식이다(StreamManager 가 연결해 준다).
class StreamReceiver : public QThread {
    Q_OBJECT

public:
    explicit StreamReceiver(QObject* parent = nullptr);
    ~StreamReceiver();

    bool open(const QString& url, const QString& username = "", const QString& password = "");
    void close();

    // --- 엔진 중계 입력 ---
    // 중계 모드로 연다. 네트워크는 건드리지 않으므로 항상 성공한다. 그다음 start() 를 부른다.
    bool openRelay();
    // 트랙 구성을 받았다(접속 직후, 카메라 재접속 뒤). 디코더를 다시 만든다. 어느 스레드에서 불러도 된다.
    void setRelayTracks(const QList<MediaTrackInfo>& tracks);
    // 압축 프레임 하나. 영상 트랙이 아니면 버린다. 디코드가 밀려 대기열이 RELAY_MAX_QUEUE 를 넘으면
    // 쌓인 것을 버리고 다음 키프레임부터 다시 받는다(화면이 뒤처지는 것보다 건너뛰는 편이 낫다).
    void pushRelayFrame(const MediaFrameHeader& header, const QByteArray& payload);

    static constexpr int RELAY_MAX_QUEUE = 90;   // 프레임 수. 30 fps 에서 3초
    // false 면 CatchUp 표시가 붙은 프레임은 디코드만 하고 화면에 내지 않는다. 재생에서 쓴다: 탐색 직후
    // 키프레임부터 요청 시각까지를 빨리 감기처럼 보여 주지 않기 위함이다. 기본은 true(라이브는 바로 보여 준다).
    void setShowCatchUpFrames(bool show) { m_showCatchUp = show; }
    // 대기열에서 디코드를 기다리는 프레임을 버린다. 재생에서 탐색할 때 옛 위치의 그림이 더 나오지 않게 한다.
    void clearRelayQueue();

    void start();
    void stop();

    // 수신 루프가 돌고 있는지. 스레드 자체의 실행 여부는 QThread::isRunning() 을 쓴다.
    bool isStreaming() const { return m_running; }
    bool isOpened() const { return m_formatCtx != nullptr || m_relay || m_direct; }

    int width() const { return m_width; }
    int height() const { return m_height; }
    double fps() const { return m_fps; }

    StreamStats getStats() const;
    void resetStats();

signals:
    void frameReady(const VideoFrame& frame);
    void error(const QString& message);
    void connected();
    void disconnected();
    void statsUpdated(const StreamStats& stats);

protected:
    void run() override;

private:
    static int interruptCallback(void* opaque);
    bool connectDirect();   // run() 에서: RTSP 접속과 디코더 준비 (최대 rtspTimeoutMs 동안 막힌다)

    bool initDecoder();
    bool finishDecoderSetup(const AVCodec* codec, int pixels);
    bool initRelayDecoder(const MediaTrackInfo& track);
    void runRelay();
    bool initScaler(int width, int height, AVPixelFormat format);
    void cleanup();
    int decodePacket(AVPacket* packet);
    QImage convertToQImage(AVFrame* frame);
    void updateStats();

    QString m_url;
    QString m_username;
    QString m_password;

    AVFormatContext* m_formatCtx = nullptr;
    AVCodecContext* m_codecCtx = nullptr;
    SwsContext* m_swsCtx = nullptr;
    AVFrame* m_frame = nullptr;
    AVFrame* m_frameRGB = nullptr;
    uint8_t* m_buffer = nullptr;

    int m_videoStreamIndex = -1;
    int m_width = 0;
    int m_height = 0;
    double m_fps = 0;

    // 현재 스케일러가 받아들이는 입력 형식. 스트림 중간에 해상도/픽셀 포맷이 바뀌면 재생성한다.
    int m_swsWidth = 0;
    int m_swsHeight = 0;
    AVPixelFormat m_swsSrcFormat = AV_PIX_FMT_NONE;

    // 중계 입력. 대기열은 m_relayMutex 로 지킨다 (넣는 쪽: 메인 스레드, 꺼내는 쪽: run()).
    struct RelayItem {
        bool isTracks = false;
        QList<MediaTrackInfo> tracks;
        MediaFrameHeader header;
        QByteArray payload;
        bool flush = false;        // 이 프레임 앞에서 디코더를 비운다
    };
    std::atomic<bool> m_relay{false};
    std::atomic<bool> m_showCatchUp{true};
    QMutex m_relayMutex;
    QWaitCondition m_relayWake;
    std::deque<RelayItem> m_relayQueue;
    int m_relayQueuedFrames = 0;
    int m_relayVideoTrack = -1;
    bool m_relayWaitKeyframe = true;   // 다음 키프레임까지 프레임을 받지 않는다
    bool m_relayFlushNext = false;

    std::atomic<bool> m_running{false};
    std::atomic<bool> m_abortRequested{false};
    bool m_direct = false;   // open(url) 로 열었다: run() 이 접속부터 한다
    QMutex m_mutex;

    mutable QMutex m_statsMutex;
    StreamStats m_stats;
    QElapsedTimer m_fpsTimer;
    int64_t m_fpsFrameCount = 0;
    double m_totalDecodeTime = 0;
};

#endif // STREAM_RECEIVER_H
