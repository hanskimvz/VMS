#ifndef CAPTURE_INFO_H
#define CAPTURE_INFO_H

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

// 캡처 한 장: 어느 채널의 어느 시각 프레임 한 장과(나중에) 그 분석 결과. DB 테이블은 analysis.db 의 captures.
// doc/intelligent-vms-concept.md 6절. 분석 결과 열(summary 등)은 Analyzer 연동 때 채운다.
struct CaptureInfo {
    qint64 id = 0;           // DB 가 정한다. 0 이면 없는 것
    QString cameraId;
    QDateTime time;          // 프레임을 엔진이 받은 시각(UTC). 녹화 세그먼트와 같은 시계다
    int width = 0;           // 분석용 이미지의 크기 (bbox 좌표의 기준)
    int height = 0;
    QString source;          // "main" | "sub": 어느 스트림에서 얻었나
    QString imagePath;       // 분석용 JPEG (엔진 PC 의 경로). 분석이 끝났거나 오래되면 지워져 빈 값
    QString thumbPath;       // 320px JPEG
    QString status;          // queued(분석 전) | done | failed(Analyzer 의 답을 쓸 수 없었다) | skipped(분석 전에 이미지가 지워졌다)
    QString summary;         // 분석 결과의 한 줄 설명. 분석 전에는 빈 값
    double score = 0;        // 키워드로 찾았을 때의 관련도(클수록 잘 맞는다). 키워드 없이 찾았으면 0. DB 에는 없다
};

// 분석 결과의 객체 하나 (concept 6.1 의 objects[]). DB 테이블은 analysis.db 의 objects: SQL 필터용으로 펼친 것이다.
// 값은 Analyzer 가 준 영어 enum 글자 그대로다(person, yellow, walking ...).
struct CaptureObject {
    QString type;
    int count = 1;
    QString action;
    QString direction;
    QString region;          // 3x3 격자. bbox 가 있으면 엔진이 그 중심으로 다시 계산한 값
    bool hasBox = false;     // bbox 가 null 이면 false
    int x = 0, y = 0, w = 0, h = 0;   // CaptureInfo::width x height 픽셀 기준
    QString gender, ageGroup;
    QString upperColor, upperType, lowerColor, lowerType;
    QString vehicleType, color;
    QString attributesJson;  // attributes 전체 (위에 펼치지 않은 것 포함)
};

// 캡처 한 장의 분석 결과 (Analyzer 의 POST /v1/analyze 응답을 검사해 풀어 놓은 것).
struct CaptureAnalysis {
    QString summary;
    QString locationType, lighting, crowdLevel;
    bool anomaly = false;
    QString json;            // 응답 전체(검사와 region 보정을 거친 것). captures.json 에 그대로 저장한다
    int schemaVersion = 0;
    QString model;
    QString promptVersion;
    int latencyMs = 0;
    QList<CaptureObject> objects;
};

// 검색 조건의 객체 하나: 이 조건을 모두 만족하는 객체가 캡처에 하나는 있어야 한다. 빈 값은 조건이 아니다.
struct CaptureObjectFilter {
    QString type;
    QString action;
    QString direction;
    QString region;
    QHash<QString, QString> attributes;   // gender, age_group, upper_color, upper_type, lower_color, lower_type, vehicle_type, color
};

// 분석된 캡처를 찾는 조건 (POST /search). Analyzer 의 /v1/parse_query 응답과 같은 모양이다.
struct CaptureQuery {
    QDateTime from;
    QDateTime to;
    QStringList cameraIds;                // 비면 모든 카메라
    QList<CaptureObjectFilter> objects;   // 모두 만족해야 한다
    QStringList keywords;                 // 모두 요약이나 태그에 있어야 한다
    QString lighting, locationType, crowdLevel;
    int anomaly = -1;                     // -1: 조건 아님, 0 / 1
};

#endif // CAPTURE_INFO_H
