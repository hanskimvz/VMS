#ifndef ONVIF_METADATA_PARSER_H
#define ONVIF_METADATA_PARSER_H

#include <QByteArray>
#include <QList>
#include "camera_event.h"

// RTSP 메타데이터 트랙(application/vnd.onvif.metadata)의 페이로드를 이어 붙여 이벤트를 꺼낸다.
//
// 카메라는 <tt:MetadataStream> XML 문서를 RTP 패킷 여러 개에 나눠 보낸다. FFmpeg 은 이 트랙을 해석하지 않고
// 패킷 페이로드를 그대로 넘겨주므로, 여기서 닫는 태그가 올 때까지 모았다가 문서 단위로 파싱한다.
// 문서 안의 NotificationMessage 만 이벤트로 만든다. VideoAnalytics(객체 박스), PTZ 상태는 버린다.
//
// 스레드 안전하지 않다. 세션(스레드) 하나가 인스턴스 하나를 쓴다.
class OnvifMetadataParser {
public:
    // 받은 조각을 넣는다. 그 결과 완성된 문서가 있으면 그 안의 이벤트를 돌려준다.
    // cameraId 와 id 는 채우지 않는다. time 은 호출 시점의 UTC 로 채운다.
    QList<CameraEvent> feed(const QByteArray& chunk);

    void reset();

    // 진단용 누적값
    qint64 documentCount() const { return m_documentCount; }
    qint64 parseErrorCount() const { return m_parseErrorCount; }

private:
    QList<CameraEvent> parseDocument(const QByteArray& xml);

    // 닫는 태그가 영영 오지 않는 스트림에서 메모리가 끝없이 늘지 않게 하는 상한
    static constexpr int MAX_BUFFER_BYTES = 1024 * 1024;

    QByteArray m_buffer;
    qint64 m_documentCount = 0;
    qint64 m_parseErrorCount = 0;
};

#endif // ONVIF_METADATA_PARSER_H
