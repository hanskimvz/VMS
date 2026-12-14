#ifndef EVENT_STORE_H
#define EVENT_STORE_H

#include <QDateTime>
#include <QList>
#include <QSqlDatabase>
#include <QString>
#include "camera_event.h"

// camera_events 테이블: 카메라가 보낸 이벤트(ONVIF 메타데이터). time 은 PC 수신 시각(UTC).
// 키는 정수(넣을 때 DB 가 정한다)이고 시각은 UTC 밀리초 정수로 저장한다(time_ms, device_time_ms).
// CameraEvent::id 는 그 정수를 글자로 적은 것이다.
// SQL 은 이 클래스 안에만 둔다. Database 가 연결을 열고 이 객체를 만들어 준다(Database::events()).
// 연결을 만든 스레드(엔진의 메인 스레드)에서만 쓴다.
class EventStore {
public:
    // Database 가 열려 있는 동안 true.
    bool isOpen() const { return m_db.isOpen(); }

    // 새 행을 넣고 DB 가 정한 키를 event->id 에 적는다.
    bool saveCameraEvent(CameraEvent* event);
    // 사용자가 남긴 이벤트(topic 이 "user:" 로 시작: 북마크) 하나를 지운다. 지운 행의 수 (없거나 사용자 것이 아니면 0, 오류면 -1).
    int removeUserEvent(qint64 id);
    // 구간 안의 이벤트, 시각 순.
    QList<CameraEvent> searchCameraEvents(const QString& cameraId,
                                           const QDateTime& startTime,
                                           const QDateTime& endTime);
    // 모든 카메라에서 topic 이 topicPrefix 로 시작하는(비어 있으면 전부) 구간 안의 이벤트를 최근 것부터 많아야 limit 개.
    // 시각만으로 고르는 색인은 없어서 표를 훑는다: 알림 목록처럼 가끔 부르는 용도다 (표는 StorageCleaner 가 줄인다).
    QList<CameraEvent> recentEvents(const QString& topicPrefix, const QDateTime& startTime,
                                    const QDateTime& endTime, int limit);
    // before 보다 오래된 이벤트를 많아야 limit 개 지우고 지운 수를 돌려준다 (실패하면 -1).
    // aiEvents: true 면 AI 분석이 만든 것(topic 이 "ai:" 로 시작)만, false 면 그 밖의 것(카메라가 보낸 것)만.
    int removeEventsBefore(const QDateTime& before, bool aiEvents, int limit);
    int eventCount();

private:
    friend class Database;
    EventStore() = default;
    void attach(const QSqlDatabase& db) { m_db = db; }
    void detach() { m_db = QSqlDatabase(); }

    QSqlDatabase m_db;
};

#endif // EVENT_STORE_H
