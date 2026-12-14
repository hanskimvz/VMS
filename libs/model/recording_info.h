#ifndef RECORDING_INFO_H
#define RECORDING_INFO_H

#include <QString>
#include <QDateTime>

// 녹화 파일 하나의 인덱스 정보. Database 가 저장하고 Recorder 가 만들어 낸다.
// device 라이브러리가 FFmpeg 헤더에 의존하지 않도록 recorder.h 에서 분리했다.
struct RecordingInfo {
    QString id;
    QString cameraId;
    QString filePath;
    QDateTime startTime;
    QDateTime endTime;
    int64_t fileSize = 0;
    bool hasAudio = false;
};

// 녹화가 이어져 있는 구간 하나 (GET /recordings/timeline). 시각은 UTC.
struct RecordedRange {
    QDateTime start;
    QDateTime end;
};

#endif // RECORDING_INFO_H
