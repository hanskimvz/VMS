#ifndef RECORD_SESSION_H
#define RECORD_SESSION_H

#include <QThread>
#include <QString>
#include <QElapsedTimer>
#include <QFile>
#include <atomic>
#include <vector>
#include "camera_event.h"
#include "recording_info.h"
#include "onvif_metadata_parser.h"
#include "segment_writer.h"

class StreamHub;

extern "C" {
#include <libavformat/avformat.h>
}

// 카메라 한 대의 상시 녹화 세션. 스레드 하나가 RTSP 를 읽어
//   영상·오디오 패킷 → 디코드 없이 세그먼트 파일(MKV)로,
//   메타데이터 트랙 패킷 → OnvifMetadataParser 를 거쳐 CameraEvent 로
// 나눠 보낸다. 접속이 끊기면 세그먼트를 닫고 RETRY_DELAY_MS 뒤에 다시 붙는다.
//
// 받은 영상·오디오 패킷은 StreamHub 에도 넣는다(Config::hub). 라이브로 보는 클라이언트가 이 세션의 패킷을
// 함께 받으므로 카메라 입장에서 메인 스트림 접속은 하나로 유지된다. 허브에 넣는 일은 기다리지 않는다.
//
// DB 에는 직접 쓰지 않는다. 시그널을 받은 RecordManager 가 메인 스레드에서 쓴다.
class RecordSession : public QThread {
    Q_OBJECT

public:
    struct Config {
        QString cameraId;
        QString cameraName;     // 로그용
        QString url;            // 자격 증명이 없는 RTSP URL
        QString username;
        QString password;
        QString storageRoot;    // 세그먼트는 <storageRoot>/<cameraId>/<yyyy-MM-dd>/<HHmmss>.mkv
        int segmentSeconds = 600;
        // 메타데이터 트랙의 원본 페이로드를 세그먼트 옆 <HHmmss>.meta 에 그대로 남긴다 (형식 분석용).
        // 레코드: [수신 시각 ms since epoch, int64 LE][길이, uint32 LE][페이로드]
        bool dumpMetadata = false;
        // false 면 녹화하지 않고 메타데이터도 읽지 않는다. 받은 패킷을 허브에 넣기만 하는
        // 라이브 전용 세션이다(서브 스트림, 녹화하지 않는 카메라). LiveSessionManager 가 쓴다.
        bool record = true;
        // 라이브 중계용. nullptr 이면 중계하지 않는다. 세션보다 오래 살아야 하고,
        // 허브의 스트림(hubKey)은 만드는 쪽(RecordManager)이 열고 닫는다.
        StreamHub* hub = nullptr;
        QString hubKey;
    };

    explicit RecordSession(const Config& config, QObject* parent = nullptr);
    ~RecordSession();

    const Config& config() const { return m_config; }

    // 스레드에 종료를 요청만 한다. 블로킹 중인 FFmpeg 호출은 interrupt 콜백으로 빠져나온다.
    void requestStop();
    // 종료를 요청하고 스레드가 끝날 때까지 기다린다.
    void stop();

    static constexpr int RETRY_DELAY_MS = 5000;
    static constexpr int WRITE_RETRY_MS = 15000;
    static constexpr int WRITE_HEALTHY_MS = 10000;

signals:
    // streams: "video h264 1920x1080, audio pcm_mulaw, metadata" 같은 사람이 읽는 요약
    void connected(const QString& cameraId, const QString& streams);
    void disconnected(const QString& cameraId, const QString& reason);
    void segmentStarted(const RecordingInfo& info);
    void segmentFinished(const RecordingInfo& info);
    // 열기는 했지만 패킷을 하나도 쓰지 못한 세그먼트: 파일은 이미 지웠다. 색인에서도 빼야 한다.
    void segmentDiscarded(const RecordingInfo& info);
    void cameraEvent(const CameraEvent& event);
    // 세그먼트를 열거나 쓰지 못했다 (폴더를 만들 수 없음, 디스크가 가득 참 등). 카메라 접속은 유지하고(라이브 중계는 계속된다)
    // WRITE_RETRY_MS 마다 다음 키프레임에서 다시 열어 본다. 실패가 이어지는 동안 한 번만 알린다.
    void recordingFailed(const QString& cameraId, const QString& reason);
    // 실패 뒤에 다시 쓰기 시작해 WRITE_HEALTHY_MS 동안 문제가 없었다.
    void recordingResumed(const QString& cameraId);

protected:
    void run() override;

private:
    static int interruptCallback(void* opaque);

    bool openInput(QString* error);
    void closeInput();
    void readLoop(QString* error);
    void handleMediaPacket(AVPacket* packet);
    void onWriteFailed(const QString& reason);
    void handleMetadataPacket(const AVPacket* packet);
    void publishTracks();
    void publishPacket(const AVPacket* packet);
    bool startSegment(QString* error);
    void finishSegment();
    QString buildSegmentPath(const QDateTime& localStart) const;

    const Config m_config;
    std::atomic<bool> m_abortRequested{false};

    // 아래는 run() 스레드만 건드린다.
    AVFormatContext* m_input = nullptr;
    int m_videoIndex = -1;
    bool m_hasAudio = false;
    std::vector<int> m_streamMap;        // 입력 스트림 → 세그먼트 출력 스트림, 담지 않으면 -1
    std::vector<bool> m_isMetadata;      // 입력 스트림이 메타데이터 트랙인지
    SegmentWriter m_writer;
    RecordingInfo m_segment;
    QElapsedTimer m_segmentClock;
    int m_segmentPackets = 0;            // 이번 세그먼트에 쓴 패킷 수
    bool m_writeFailed = false;          // 쓰기 실패 상태 (재접속을 넘어 유지한다)
    QElapsedTimer m_writeRetryClock;     // 마지막 실패 뒤 흐른 시간
    OnvifMetadataParser m_parser;
    bool m_metadataSeen = false;
    QFile m_metadataDump;
    // 라이브 중계
    int m_liveAudioIndex = -1;           // 허브로 보내는 오디오 입력 스트림 (MKV 에 담지 못하는 코덱이어도 보낸다)
    QElapsedTimer m_liveClock;           // 세션이 시작된 뒤 흐른 시간. 재접속을 넘어 pts 가 이어지게 하는 기준
    qint64 m_livePtsBaseUs = 0;          // 이번 접속의 첫 패킷이 놓일 pts
    qint64 m_livePtsOriginUs = 0;        // 이번 접속의 첫 패킷의 원래 pts
    bool m_livePtsStarted = false;
    qint64 m_liveLastPtsUs = 0;                // dumpMetadata 일 때 세그먼트와 함께 열고 닫는다
};

#endif // RECORD_SESSION_H
