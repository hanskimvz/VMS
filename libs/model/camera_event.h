#ifndef CAMERA_EVENT_H
#define CAMERA_EVENT_H

#include <QString>
#include <QDateTime>

// 카메라가 보낸 이벤트 하나(모션, 탬퍼링, 디지털 입력 등). ONVIF NotificationMessage 한 건에 해당한다.
// 시스템 이벤트(끊김, 디스크 부족)나 AI 검색의 결과 묶음과는 다른 것이다. DB 테이블은 camera_events.
// AI 분석이 낸 이벤트·이상 상황도 여기에 들어간다 (AnalysisQueue::storeEvents): topic 이 "ai:Analysis/..." 이고
// source 가 "capture=<캡처 id>", data 가 이유 또는 장면 요약이다.
// 엔진이 만든 것도 있다: 메인 스트림이 끊기면 "sys:Camera/Disconnected"(data = 사유), 다시 붙으면
// "sys:Camera/Connected"(data = "Reconnected after N s") (LinkEventLogger), 저장 한도는 "sys:Storage/..." (StorageCleaner, cameraId 없음). 사용자의 북마크는 "user:Bookmark".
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
