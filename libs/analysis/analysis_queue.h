#ifndef ANALYSIS_QUEUE_H
#define ANALYSIS_QUEUE_H

#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QString>
#include <QTimer>
#include "camera_event.h"
#include "capture_info.h"

class CaptureStore;
class DeviceRegistry;
class QNetworkReply;

// 분석을 기다리는 캡처(captures.status = queued)를 Analyzer 서비스에 한 장씩 보내고 결과를 저장한다
// (doc/intelligent-vms-concept.md 5.3절, 계약은 7절). 대기열은 DB 그 자체라서 엔진을 다시 시작해도 이어진다.
//
//   - 주소: 설정 analysis/analyzerUrl. 비어 있으면 아무것도 하지 않는다(캡처만 쌓인다). 10초마다 다시 읽는다.
//   - 요청: POST <url>/v1/analyze  { channel_id, ts, image_b64, schema_version, prompt_version, hints: { channel_name } }
//   - 성공: 응답을 검사(AnalysisResult::parse)해 captures / objects 에 적고 status = done, 분석용 이미지를 지운다.
//   - 접속 실패, 시간 초과, 429, 5xx: Analyzer 가 바쁘거나 죽은 것이다. 캡처는 queued 로 두고 2초 → 60초로 늘려 가며
//     다시 시도한다. 라이브와 녹화에는 영향이 없다.
//   - 그 밖의 4xx, 검사에 실패한 답: 그 캡처의 문제다. MAX_ATTEMPTS 번 해 보고 status = failed 로 넘어간다.
//   - 오래 밀리면: 분석용 이미지는 24시간 뒤 지워지고(CaptureScheduler::purge) 그 캡처는 skipped 가 된다.
//
// TODO(analyzer): 실제 Analyzer(Python FastAPI + Ollama + Gemma)가 준비되면 확인하고 정할 것.
//   1. 동시 요청 수. 지금은 한 번에 한 장이다(MAX_IN_FLIGHT). GPU 한 장에서 Ollama 의 병렬 처리(OLLAMA_NUM_PARALLEL)가
//      이득인지 재 보고 올린다. 16채널 x 30초 간격이면 0.53장/초를 넘겨야 밀리지 않는다(research 4절).
//   2. 시간 제한. REQUEST_TIMEOUT_MS(30초)는 계약의 기본값이다. 모델을 처음 올릴 때(cold start)는 더 걸릴 수 있다.
//   3. prompt_version. 지금은 상수 PROMPT_VERSION 을 보낸다. 프롬프트를 바꿔 가며 비교하게 되면 설정으로 뺀다.
//   4. 밀렸을 때 무엇을 먼저 할지. 지금은 오래된 것부터다. 실시간 알람(2차)이 생기면 최근 것부터로 바꾸거나
//      채널마다 최신 한 장을 우선하는 편이 낫다.
//   5. /v1/embed. summary + tags 의 임베딩을 받아 저장하는 일은 검색 단계에서 여기에 덧붙인다.
//
// 상태 점검: 주소가 있으면 HEALTH_INTERVAL_MS 마다 GET <url>/v1/health 를 읽어 health() 로 내어 준다
// (보낼 캡처가 없어도 Analyzer 가 살아 있는지, 모델이 준비됐는지 알 수 있게). 분석의 재시도와는 따로 돈다.
//
// 메인 스레드에서만 쓴다. registry, store 는 이 객체보다 오래 살아야 한다.
class AnalysisQueue : public QObject {
    Q_OBJECT

public:
    static constexpr int MAX_IN_FLIGHT = 1;
    static constexpr int REQUEST_TIMEOUT_MS = 30 * 1000;
    static constexpr int MAX_ATTEMPTS = 3;
    static constexpr int MAX_BACKOFF_MS = 60 * 1000;
    static constexpr int HEALTH_INTERVAL_MS = 30 * 1000;
    static constexpr int HEALTH_TIMEOUT_MS = 5 * 1000;
    static constexpr const char* PROMPT_VERSION = "v1.0";

    AnalysisQueue(DeviceRegistry* registry, CaptureStore* store, QObject* parent = nullptr);
    ~AnalysisQueue() override;

    void start();
    // 보내 둔 요청을 버린다. 그 캡처는 queued 로 남아 다음 실행 때 다시 보낸다.
    void stop();

    // "off"(주소 없음) | "idle"(아직 보낸 적 없음) | "ok" | "unreachable"(접속 실패·시간 초과·5xx 가 이어지는 중)
    QString state() const { return m_state; }
    QString url() const { return m_url; }
    quint64 analyzedCount() const { return m_analyzed; }
    quint64 failedCount() const { return m_failed; }
    QString lastError() const { return m_lastError; }
    // 마지막 상태 점검의 결과. 주소가 없거나 아직 점검 전이면 빈 값.
    //   { status: "ok" | "model_missing" | "ollama_unreachable" | "unreachable"(Analyzer 가 답하지 않는다) | 그 밖에 Analyzer 가 준 값,
    //     vlm, llm (모델 이름), missing: [없는 모델], queueDepth, error, checkedAt }
    QJsonObject health() const { return m_health; }
    int lastLatencyMs() const { return m_lastLatencyMs; }   // 요청을 보내고 답을 받기까지 (엔진에서 잰 값)
    quint64 eventsStoredCount() const { return m_eventsStored; }       // camera_events 에 넣은 AI 이벤트
    quint64 eventsRepeatedCount() const { return m_eventsRepeated; }   // 이어지는 상황이라 넣지 않은 것
    int eventRepeatSeconds() const { return m_eventRepeatSeconds; }

signals:
    // 분석 결과가 저장되었다 (status = done, summary 가 채워진 값).
    void analyzed(const CaptureInfo& capture);
    // 분석 결과의 이벤트·이상 상황을 camera_events 에 넣었다 (재생 탭의 타임라인 표시가 된다).
    void cameraEventStored(const CameraEvent& event);

private:
    void readSettings();
    void onTick();
    void sendNext();
    void onReply(QNetworkReply* reply, const CaptureInfo& capture, qint64 startedMs);
    void retryLater(const QString& reason);
    void rejectCapture(const CaptureInfo& capture, const QString& reason);
    void setState(const QString& state);
    void checkHealth();
    void storeEvents(const CaptureInfo& capture, const CaptureAnalysis& analysis);

    DeviceRegistry* m_registry;
    CaptureStore* m_store;
    QNetworkAccessManager m_network;
    QTimer m_tick;
    QElapsedTimer m_clock;
    qint64 m_settingsReadMs = -1;
    qint64 m_retryAtMs = 0;            // 이 시각 전에는 보내지 않는다
    int m_consecutiveErrors = 0;
    int m_inFlight = 0;
    QNetworkReply* m_reply = nullptr;
    QHash<qint64, int> m_attempts;     // 캡처별로 답이 틀렸던 횟수
    QString m_url;
    QString m_state = "off";
    QString m_lastError;
    QJsonObject m_health;
    qint64 m_healthCheckedMs = -1;     // 마지막으로 점검을 보낸 시각. -1: 다음 tick 에 바로 보낸다
    QNetworkReply* m_healthReply = nullptr;
    int m_lastLatencyMs = 0;
    // 이벤트 되풀이 억제: "<cameraId>|<topic>" → 그 이벤트가 마지막으로 나온 캡처의 시각(ms). 남겼든 안 남겼든 갱신한다.
    QHash<QString, qint64> m_eventLastSeenMs;
    int m_eventRepeatSeconds = 120;
    quint64 m_eventsStored = 0;
    quint64 m_eventsRepeated = 0;
    quint64 m_analyzed = 0;
    quint64 m_failed = 0;
};

#endif // ANALYSIS_QUEUE_H
