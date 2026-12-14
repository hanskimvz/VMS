#ifndef MEDIA_FRAME_H
#define MEDIA_FRAME_H

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QString>

// 미디어 채널(WebSocket)의 전송 형식 (doc/engine-architecture.md 6.6절).
// 엔진(LiveChannel)이 만들고 클라이언트(MediaStream)가 푼다. 양쪽이 같은 코드를 쓰도록 여기에 둔다.

// "info" 메시지의 트랙 하나.
struct MediaTrackInfo {
    int index = 0;
    QString kind;          // "video" | "audio"
    QString codec;         // FFmpeg 코덱 이름: h264, hevc, mjpeg, aac, pcm_mulaw, pcm_alaw ...
    int width = 0;
    int height = 0;
    int sampleRate = 0;
    int channels = 0;
    QByteArray extradata;  // H.264/H.265 는 Annex B 형식의 파라미터 세트. 없을 수 있다
};

// 바이너리 프레임 앞의 24바이트 헤더 (리틀 엔디언).
struct MediaFrameHeader {
    quint8 version = 1;
    quint8 track = 0;        // MediaTrackInfo::index
    quint8 flags = 0;        // MediaFrame::Flag 의 조합
    quint32 sequence = 0;    // 트랙별로 1씩 증가. 빠진 번호가 있으면 전송 중 누락이다
    qint64 pts = 0;          // 표시 시각, 마이크로초
    qint64 wallClock = 0;    // 실제 시각, UTC 밀리초 (라이브는 엔진이 카메라에서 받은 시각)

    bool isKeyframe() const;
    bool isDiscontinuity() const;
    bool isCatchUp() const;
};

namespace MediaFrame {

enum Flag : quint8 {
    Keyframe = 0x01,
    // 앞 프레임과 이어지지 않는다. 디코더를 비우고 이 프레임부터 다시 시작한다.
    Discontinuity = 0x02,
    // 라이브 연결 직후 보내는 보관 GOP. 화면을 바로 띄우기 위한 것이라 지연 계산에서 뺀다.
    CatchUp = 0x04,
};

constexpr int HEADER_SIZE = 24;
constexpr quint8 VERSION = 1;

QByteArray encode(const MediaFrameHeader& header, const QByteArray& payload);
// 형식이 맞지 않으면(짧거나 버전이 다르면) false.
bool decode(const QByteArray& frame, MediaFrameHeader* header, QByteArray* payload);

// { "type": "info", "tracks": [ ... ] }
QJsonObject infoMessage(const QList<MediaTrackInfo>& tracks);
QList<MediaTrackInfo> tracksFromInfo(const QJsonObject& message);

} // namespace MediaFrame

inline bool MediaFrameHeader::isKeyframe() const { return flags & MediaFrame::Keyframe; }
inline bool MediaFrameHeader::isDiscontinuity() const { return flags & MediaFrame::Discontinuity; }
inline bool MediaFrameHeader::isCatchUp() const { return flags & MediaFrame::CatchUp; }

#endif // MEDIA_FRAME_H
