#ifndef CAMERA_EVENT_H
#define CAMERA_EVENT_H

#include <QString>
#include <QDateTime>

// 카메라가 보낸 이벤트 하나(모션, 탬퍼링, 디지털 입력 등). ONVIF NotificationMessage 한 건에 해당한다.
// 시스템 이벤트(끊김, 디스크 부족)나 AI 검색의 결과 묶음과는 다른 것이다. DB 테이블은 camera_events.
struct CameraEvent {
    QString id;
    QString cameraId;
    QDateTime time;        // PC 가 받은 시각(UTC). 녹화 세그먼트와 같은 시계이므로 타임라인 대조에 쓴다.
    QDateTime deviceTime;  // 카메라가 적어 보낸 UtcTime. 카메라 시계가 틀리면 어긋난다. 없으면 invalid.
    QString topic;         // 예: tns1:RuleEngine/CellMotionDetector/Motion
    QString operation;     // PropertyOperation: Initialized / Changed / Deleted. 없으면 빈 문자열.
    QString source;        // Source 의 SimpleItem 들. "Name=Value;Name=Value"
    QString data;          // Data 의 SimpleItem 들. 예: "IsMotion=true"
};

#endif // CAMERA_EVENT_H
