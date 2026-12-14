#ifndef CLIP_EXPORT_H
#define CLIP_EXPORT_H

#include <QString>
#include <QtGlobal>
#include <functional>

// 녹화의 한 구간을 파일 하나로 만든 결과. API 쪽(vms_engine_api)은 FFmpeg 와 vms_playback 을 모르므로
// 이 값과 아래 함수 타입으로만 클립 만들기를 부탁한다(만드는 쪽은 vms_playback 의 ClipExporter).
struct ClipResult {
    bool ok = false;
    int httpStatus = 500;     // 실패했을 때 API 가 답할 상태 코드
    QString errorCode;        // invalid_time_range / range_too_long / no_recording / export_busy / export_failed
    QString errorMessage;
    QString filePath;         // 만든 임시 파일. 받은 쪽이 다 쓴 뒤 지운다
    qint64 startMs = 0;       // 실제로 담긴 구간(UTC ms). 시작은 요청보다 앞선 키프레임일 수 있다
    qint64 endMs = 0;
    int segments = 0;         // 이어 붙인 세그먼트 수
};

using ClipCallback = std::function<void(const ClipResult&)>;
// cameraId 의 [fromMs, toMs) 구간을 만들고, 끝나면 부른 스레드(메인)에서 callback 을 한 번 부른다.
using ClipExportFunction = std::function<void(const QString& cameraId, qint64 fromMs, qint64 toMs, ClipCallback callback)>;

#endif // CLIP_EXPORT_H
