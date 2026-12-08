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

extern "C" {
#include <libavformat/avformat.h>
}

// 카메라 한 대의 상시 녹화 세션. 스레드 하나가 RTSP 를 읽어
//   영상·오디오 패킷 → 디코드 없이 세그먼트 파일(MKV)로,
//   메타데이터 트랙 패킷 → OnvifMetadataParser 를 거쳐 CameraEvent 로
// 나눠 보낸다. 접속이 끊기면 세그먼트를 닫고 RETRY_DELAY_MS 뒤에 다시 붙는다.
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
    };

    explicit RecordSession(const Config& config, QObject* parent = nullptr);
    ~RecordSession();

    const Config& config() const { return m_config; }

    // 스레드에 종료를 요청만 한다. 블로킹 중인 FFmpeg 호출은 interrupt 콜백으로 빠져나온다.
    void requestStop();
    // 종료를 요청하고 스레드가 끝날 때까지 기다린다.
    void stop();

    static constexpr int RETRY_DELAY_MS = 5000;

signals:
    // streams: "video h264 1920x1080, audio pcm_mulaw, metadata" 같은 사람이 읽는 요약
    void connected(const QString& cameraId, const QString& streams);
    void disconnected(const QString& cameraId, const QString& reason);
    void segmentStarted(const RecordingInfo& info);
    void segmentFinished(const RecordingInfo& info);
    void cameraEvent(const CameraEvent& event);

protected:
    void run() override;

private:
    static int interruptCallback(void* opaque);

    bool openInput(QString* error);
    void closeInput();
    void readLoop(QString* error);
    bool handleMediaPacket(AVPacket* packet, QString* error);
    void handleMetadataPacket(const AVPacket* packet);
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
    OnvifMetadataParser m_parser;
    bool m_metadataSeen = false;
    QFile m_metadataDump;                // dumpMetadata 일 때 세그먼트와 함께 열고 닫는다
};

#endif // RECORD_SESSION_H
