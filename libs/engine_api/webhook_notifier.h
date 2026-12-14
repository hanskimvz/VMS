#ifndef WEBHOOK_NOTIFIER_H
#define WEBHOOK_NOTIFIER_H

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QString>
#include <QTimer>
#include <functional>
#include "camera_event.h"

// 엔진이 저장한 이벤트를 밖으로 알린다 (웹훅): 설정한 주소에 이벤트 하나당 HTTP POST 한 번.
// VMS 화면을 아무도 보고 있지 않아도 이상 상황이나 카메라 끊김을 다른 시스템(메신저 봇, 관제 서버 등)이 받게 한다.
//
// 설정 (settings.ini, GET/PUT /settings 의 notify 묶음. 이벤트마다 다시 읽으므로 바꾸면 바로 반영된다):
//   notify/webhookUrl    비어 있으면 끔 (기본)
//   notify/webhookLevel  "alerts" (기본): AI 이상 상황(ai:Analysis/Anomaly)과 시스템 이벤트(sys:...)만
//                        "all": 엔진이 저장하는 모든 이벤트 (AI 이벤트, 카메라가 보낸 이벤트 포함. 사용자의 북마크는 빼고)
//
// 보내는 본문 (application/json):
//   { "type": "vms.event", "system": "<시스템 이름>", "sentAt": "<UTC ISO>",
//     "event": { id, cameraId, cameraName, time, topic, data, ... (GET /events 의 한 항목과 같다) } }
//   notify/webhookSecret 서명 키. 비어 있지 않으면 헤더 X-VMS-Signature: sha256=<본문의 HMAC-SHA256, 16진수> 를 붙인다
//
// 받는 쪽은 2xx 로 답하면 된다. 헤더: X-VMS-Event-Id (이벤트 id), X-VMS-Attempt (1 부터).
// **다시 보내기:** 닿지 않았거나(연결 오류, 10초 안에 답 없음) 408 / 429 / 5xx 로 답하면 5초, 30초, 120초 뒤에
// 다시 보낸다(모두 4번). 그래도 안 되면 실패로 센다. 그 밖의 4xx 는 받는 쪽이 거절한 것이므로 다시 보내지 않는다.
// 다시 보낼 때는 그때의 설정(주소, 서명 키)을 쓰므로 주소를 고치면 기다리던 것이 새 주소로 간다;
// 주소를 비우면 기다리던 것은 버린다. 답이 늦어 시간 초과된 것은 받는 쪽에 이미 닿았을 수 있으니
// 받는 쪽은 X-VMS-Event-Id 로 중복을 걸러야 한다. 기다리는 것은 메모리에만 있다(엔진을 다시 시작하면 사라진다).
// 동시에 4건까지 보내고, 밀린 것(다시 보내려고 기다리는 것 포함)이 100건을 넘으면 오래된 것부터 버린다.
class WebhookNotifier : public QObject {
    Q_OBJECT

public:
    // cameraName: 카메라 id → 이름 (등록부를 모르는 채로 이름을 넣기 위한 것).
    explicit WebhookNotifier(std::function<QString(const QString&)> cameraName, QObject* parent = nullptr);

    // GET /system/status 의 webhook 항목.
    QJsonObject status() const;

    // 시험 전송 (POST /notify/test): url 로 { "type": "vms.test", system, sentAt } 를 한 번 보내고 결과를 알린다.
    // url 이 비어 있으면 설정된 주소로 보낸다(그것도 없으면 바로 실패). 통계(sent / failed)에는 넣지 않는다.
    // httpStatus 는 받는 쪽이 답했을 때만 0 이 아니다.
    using TestCallback = std::function<void(bool ok, int httpStatus, const QString& error)>;
    // secret 이 null 이면 저장된 서명 키를, 아니면 그 값을 쓴다(빈 문자열 = 서명 없음).
    void sendTest(const QString& url, const QString& secret, TestCallback callback);

public slots:
    void onEvent(const CameraEvent& event);

private:
    void pump();
    void scheduleRetry();
    void makeRoom();

    static constexpr int MAX_RETRIES = 3;
    static constexpr int MAX_IN_FLIGHT = 4;
    static constexpr int MAX_QUEUED = 100;
    static constexpr int TIMEOUT_MS = 10000;

    struct Job {
        QString eventId;
        QByteArray body;
        int attempt = 0;      // 이미 보내 본 횟수
        qint64 dueMs = 0;     // 다시 보낼 시각 (m_waiting 에 있을 때)
    };

    std::function<QString(const QString&)> m_cameraName;
    QNetworkAccessManager m_network;
    QList<Job> m_queue;       // 지금 보낼 수 있는 것
    QList<Job> m_waiting;     // 다시 보낼 시각을 기다리는 것 (dueMs 순)
    QTimer m_retryTimer;
    quint64 m_retried = 0;
    int m_inFlight = 0;
    quint64 m_sent = 0;
    quint64 m_failed = 0;
    quint64 m_dropped = 0;
    QString m_lastError;
    QDateTime m_lastSentAt;
    bool m_failing = false;   // 같은 실패를 이벤트마다 로그에 적지 않는다
};

#endif // WEBHOOK_NOTIFIER_H
