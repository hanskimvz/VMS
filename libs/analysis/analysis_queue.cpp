#include "analysis_queue.h"
#include <QDebug>
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include "analysis_result.h"
#include "app_settings.h"
#include "capture_store.h"
#include "database.h"
#include "device_registry.h"
#include "event_store.h"

namespace {
constexpr int kSettingsRereadMs = 10 * 1000;
}

AnalysisQueue::AnalysisQueue(DeviceRegistry* registry, CaptureStore* store, QObject* parent)
    : QObject(parent), m_registry(registry), m_store(store) {
    m_tick.setInterval(1000);
    connect(&m_tick, &QTimer::timeout, this, &AnalysisQueue::onTick);
}

AnalysisQueue::~AnalysisQueue() {
    stop();
}

void AnalysisQueue::start() {
    m_clock.start();
    readSettings();
    m_tick.start();
}

void AnalysisQueue::stop() {
    m_tick.stop();
    if (m_reply) {
        QNetworkReply* reply = m_reply;
        m_reply = nullptr;
        m_inFlight = 0;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    if (m_healthReply) {
        QNetworkReply* reply = m_healthReply;
        m_healthReply = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

// Analyzer 의 GET /v1/health 를 읽는다. 답이 없으면 status 는 "unreachable" 이다.
void AnalysisQueue::checkHealth() {
    if (m_healthReply || m_url.isEmpty()) {
        return;
    }
    m_healthCheckedMs = m_clock.elapsed();
    QNetworkRequest request(QUrl(m_url + "/v1/health"));
    request.setTransferTimeout(HEALTH_TIMEOUT_MS);
    QNetworkReply* reply = m_network.get(request);
    m_healthReply = reply;
    const QString url = m_url;
    connect(reply, &QNetworkReply::finished, this, [this, reply, url]() {
        reply->deleteLater();
        if (m_healthReply == reply) {
            m_healthReply = nullptr;
        }
        if (url != m_url) {
            return;   // 그 사이 주소가 바뀌었다
        }
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonObject answer = QJsonDocument::fromJson(reply->readAll()).object();
        QJsonObject health;
        if (status == 200 && !answer.isEmpty()) {
            const QJsonObject models = answer.value("models").toObject();
            health.insert("status", answer.value("status").toString("ok"));
            health.insert("vlm", models.value("vlm").toString());
            health.insert("llm", models.value("llm").toString());
            health.insert("missing", answer.value("missing").toArray());
            health.insert("queueDepth", answer.value("queue_depth").toInt());
            health.insert("error", answer.value("error").toString());
        } else {
            health.insert("status", "unreachable");
            health.insert("error", status == 0 ? reply->errorString() : QString("HTTP %1").arg(status));
        }
        health.insert("checkedAt", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
        if (health.value("status") != m_health.value("status")) {
            // 상태가 바뀔 때만 적는다.
            const QString text = health.value("status").toString();
            if (text == "ok") {
                qInfo().noquote() << QString("Analysis: Analyzer health ok (model %1)").arg(health.value("vlm").toString());
            } else {
                qWarning().noquote() << QString("Analysis: Analyzer health: %1 %2 %3").arg(text, health.value("error").toString(),
                    QString::fromUtf8(QJsonDocument(health.value("missing").toArray()).toJson(QJsonDocument::Compact)));
            }
        }
        m_health = health;
    });
}

void AnalysisQueue::readSettings() {
    const AppSettings settings;
    const QString url = settings.analyzerUrl();
    const int repeat = settings.eventRepeatSeconds();
    if (repeat != m_eventRepeatSeconds || m_settingsReadMs < 0) {
        m_eventRepeatSeconds = repeat;
        qInfo().noquote() << (repeat > 0
            ? QString("Analysis: an AI event that repeats within %1 s is stored once").arg(repeat)
            : QString("Analysis: every AI event is stored (analysis/eventRepeatSeconds is 0)"));
    }
    if (url != m_url || m_settingsReadMs < 0) {
        m_url = url;
        m_consecutiveErrors = 0;
        m_retryAtMs = 0;
        m_lastError.clear();
        m_health = QJsonObject();
        m_healthCheckedMs = -1;   // 새 주소는 바로 점검한다
        if (url.isEmpty()) {
            setState("off");
            qInfo() << "Analysis: off (analysis/analyzerUrl is empty). Captures stay queued.";
        } else {
            setState("idle");
            qInfo().noquote() << QString("Analysis: Analyzer at %1, %2 capture(s) waiting").arg(url).arg(m_store->queuedCount());
        }
    }
    m_settingsReadMs = m_clock.elapsed();
}

void AnalysisQueue::setState(const QString& state) {
    if (state == m_state) {
        return;
    }
    // 같은 경고를 요청마다 되풀이하지 않도록 상태가 바뀔 때만 적는다.
    if (state == "unreachable") {
        qWarning().noquote() << QString("Analysis: the Analyzer at %1 does not answer (%2). Retrying; captures stay queued.")
                                    .arg(m_url, m_lastError);
    } else if (state == "ok" && m_state == "unreachable") {
        qInfo().noquote() << "Analysis: the Analyzer answers again";
    }
    m_state = state;
}

void AnalysisQueue::onTick() {
    const qint64 now = m_clock.elapsed();
    if (now - m_settingsReadMs >= kSettingsRereadMs) {
        readSettings();
    }
    if (!m_url.isEmpty() && (m_healthCheckedMs < 0 || now - m_healthCheckedMs >= HEALTH_INTERVAL_MS)) {
        checkHealth();
    }
    if (m_url.isEmpty() || m_inFlight >= MAX_IN_FLIGHT || now < m_retryAtMs) {
        return;
    }
    sendNext();
}

void AnalysisQueue::sendNext() {
    const QList<CaptureInfo> waiting = m_store->queuedCaptures(1);
    if (waiting.isEmpty()) {
        return;
    }
    const CaptureInfo capture = waiting.first();
    QFile file(capture.imagePath);
    if (!file.open(QIODevice::ReadOnly)) {
        // 파일이 없어졌다. 다시 만들 수 없으므로 건너뛴다.
        m_store->clearImagePath(capture.id);
        qWarning().noquote() << QString("Analysis: capture %1 has no image file any more (%2), skipped").arg(capture.id).arg(capture.imagePath);
        return;
    }
    const QByteArray image = file.readAll();
    file.close();

    const QString cameraName = m_registry->contains(capture.cameraId) ? m_registry->getCamera(capture.cameraId).name : QString();
    // TODO(analyzer): hints.location_type(주차장, 출입구 등)은 채널 설정에 그 항목이 생기면 넣는다.
    const QJsonObject body{
        {"channel_id", capture.cameraId},
        {"ts", capture.time.toUTC().toString(Qt::ISODateWithMs)},
        {"image_b64", QString::fromLatin1(image.toBase64())},
        {"schema_version", AnalysisResult::SCHEMA_VERSION},
        {"prompt_version", QString::fromLatin1(PROMPT_VERSION)},
        {"hints", QJsonObject{{"channel_name", cameraName}}},
    };
    QNetworkRequest request(QUrl(m_url + "/v1/analyze"));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setTransferTimeout(REQUEST_TIMEOUT_MS);
    // TODO(analyzer): 원격 Analyzer 를 사설망 밖에 둘 때는 TLS 와 인증(토큰 헤더)이 필요하다. 지금은 둘 다 없다.
    const qint64 started = m_clock.elapsed();
    QNetworkReply* reply = m_network.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    m_reply = reply;
    ++m_inFlight;
    connect(reply, &QNetworkReply::finished, this, [this, reply, capture, started]() {
        onReply(reply, capture, started);
    });
}

void AnalysisQueue::onReply(QNetworkReply* reply, const CaptureInfo& capture, qint64 startedMs) {
    reply->deleteLater();
    if (reply == m_reply) {
        m_reply = nullptr;
    }
    m_inFlight = qMax(0, m_inFlight - 1);

    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray body = reply->readAll();
    if (status == 0 || status == 429 || status >= 500) {
        // Analyzer 쪽 사정이다. 캡처는 그대로 두고 나중에 다시 보낸다.
        retryLater(status == 0 ? reply->errorString() : QString("HTTP %1").arg(status));
        return;
    }
    m_consecutiveErrors = 0;
    m_retryAtMs = 0;
    if (status != 200) {
        setState("ok");   // 답은 한다
        rejectCapture(capture, QString("HTTP %1: %2").arg(status).arg(QString::fromUtf8(body.left(200))));
        return;
    }
    CaptureAnalysis analysis;
    QString error;
    if (!AnalysisResult::parse(body, capture.width, capture.height, &analysis, &error)) {
        setState("ok");
        rejectCapture(capture, error);
        return;
    }
    if (!m_store->saveAnalysis(capture.id, analysis)) {
        rejectCapture(capture, "cannot write to analysis.db");
        return;
    }
    QFile::remove(capture.imagePath);   // 분석이 끝났다. 썸네일만 남긴다
    m_attempts.remove(capture.id);
    ++m_analyzed;
    m_lastLatencyMs = int(m_clock.elapsed() - startedMs);
    setState("ok");

    storeEvents(capture, analysis);

    CaptureInfo done = capture;
    done.status = "done";
    done.summary = analysis.summary;
    done.imagePath.clear();
    emit analyzed(done);
    // 밀린 것이 있으면 다음 틱을 기다리지 않고 이어서 보낸다.
    if (m_tick.isActive()) {
        sendNext();
    }
}

// 분석 문서의 events[] 와 anomaly 를 카메라 이벤트로 남긴다: 카메라가 보낸 이벤트(ONVIF)와 같은 표에 들어가므로
// GET /events, event.camera 푸시, 재생 탭의 타임라인 표시·이벤트 이동·종류 필터가 그대로 쓰인다.
//   topic  ai:Analysis/Anomaly, ai:Analysis/Event/<이벤트 이름>   (GET /events?topic=ai: 로 AI 것만 고를 수 있다)
//   time   캡처 시각,  source "capture=<id>",  data 이상 상황의 이유 또는 장면 요약
//
// 되풀이 억제: 같은 카메라의 같은 topic 이 analysis/eventRepeatSeconds(기본 120, 0 = 끔) 안에 다시 나오면 이어지는
// 한 상황으로 보고 넣지 않는다. 기준은 "마지막으로 나온" 캡처의 시각이라(남긴 시각이 아니다) 상황이 이어지는 동안은
// 시작할 때의 한 건만 남고, 그 시간만큼 끊겼다가 다시 나오면 새 건이 된다. 밀린 캡처를 한꺼번에 분석해도 같도록
// 벽시계가 아니라 캡처 시각으로 잰다. 기억은 메모리에만 있어서 엔진을 다시 시작한 뒤의 첫 건은 다시 남는다.
// 캡처 간격이 이 값보다 길면(변화 없는 장면은 unchangedKeepSeconds 마다 한 장) 억제되지 않는다.
// TODO(analyzer): 실제 모델의 이벤트 이름이 장면마다 흔들리면(person_passing / person_walking) 같은 상황이 다른
//   topic 으로 갈라진다. 그때는 이름을 어휘로 묶거나, 남길 이벤트 이름을 설정으로 고른다. 기본값 120초도 그때 다시 본다.
void AnalysisQueue::storeEvents(const CaptureInfo& capture, const CaptureAnalysis& analysis) {
    const QJsonObject document = QJsonDocument::fromJson(analysis.json.toUtf8()).object();
    QList<CameraEvent> events;
    const auto add = [&](const QString& topic, const QString& data) {
        CameraEvent event;
        event.cameraId = capture.cameraId;
        event.time = capture.time;
        event.topic = topic;
        event.source = QString("capture=%1").arg(capture.id);
        event.data = data.left(500);
        events.append(event);
    };
    const QJsonObject anomaly = document.value("anomaly").toObject();
    if (anomaly.value("flag").toBool()) {
        const QString reason = anomaly.value("reason").toString().trimmed();
        add("ai:Analysis/Anomaly", reason.isEmpty() ? analysis.summary : reason);
    }
    const QJsonArray names = document.value("events").toArray();
    for (const QJsonValue& value : names) {
        // 이름은 topic 의 한 마디가 된다: 글자·숫자·밑줄만 남긴다 (모델이 낸 글자를 그대로 믿지 않는다).
        QString name;
        for (const QChar ch : value.toString().trimmed().left(64)) {
            name += (ch.isLetterOrNumber() || ch == '_' || ch == '-') ? ch : QChar('_');
        }
        if (!name.isEmpty()) {
            add("ai:Analysis/Event/" + name, analysis.summary);
        }
    }
    const qint64 timeMs = capture.time.toMSecsSinceEpoch();
    for (CameraEvent& event : events) {
        const QString key = event.cameraId + '|' + event.topic;
        const auto seen = m_eventLastSeenMs.constFind(key);
        const bool repeated = m_eventRepeatSeconds > 0 && seen != m_eventLastSeenMs.constEnd()
                              && timeMs >= *seen && timeMs - *seen <= qint64(m_eventRepeatSeconds) * 1000;
        m_eventLastSeenMs.insert(key, timeMs);
        if (repeated) {
            ++m_eventsRepeated;
            continue;
        }
        if (m_registry->database()->events()->saveCameraEvent(&event)) {
            ++m_eventsStored;
            emit cameraEventStored(event);
        } else {
            qWarning() << "Analysis: cannot store the event" << event.topic << "of capture" << capture.id;
        }
    }
}

void AnalysisQueue::retryLater(const QString& reason) {
    ++m_consecutiveErrors;
    const int backoff = qMin<qint64>(MAX_BACKOFF_MS, 2000LL << qMin(m_consecutiveErrors - 1, 5));
    m_retryAtMs = m_clock.elapsed() + backoff;
    m_lastError = reason;
    setState("unreachable");
}

// 이 캡처의 답을 쓸 수 없다. 몇 번 더 해 보고 실패로 적는다(모델의 출력은 매번 조금씩 다르다).
void AnalysisQueue::rejectCapture(const CaptureInfo& capture, const QString& reason) {
    m_lastError = reason;
    const int attempts = ++m_attempts[capture.id];
    if (attempts < MAX_ATTEMPTS) {
        qWarning().noquote() << QString("Analysis: capture %1: %2 (attempt %3 of %4)").arg(capture.id).arg(reason).arg(attempts).arg(MAX_ATTEMPTS);
        m_retryAtMs = m_clock.elapsed() + 1000;
        return;
    }
    m_attempts.remove(capture.id);
    m_store->setStatus(capture.id, "failed");
    ++m_failed;
    qWarning().noquote() << QString("Analysis: capture %1 failed: %2").arg(capture.id).arg(reason);
}
