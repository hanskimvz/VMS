#include "webhook_notifier.h"

#include <QCryptographicHash>
#include <QDebug>
#include <QJsonDocument>
#include <QMessageAuthenticationCode>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

#include "api_json.h"
#include "app_settings.h"

namespace {

// 다시 보내기까지 기다리는 시간 (n번째 실패 뒤).
const int kRetryDelayMs[] = {5000, 30000, 120000};

QNetworkRequest makeRequest(const QString& url, const QByteArray& body, const QString& secret, int timeoutMs) {
    QNetworkRequest request{QUrl(url)};
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setHeader(QNetworkRequest::UserAgentHeader, "VMS-Engine");
    request.setTransferTimeout(timeoutMs);
    if (!secret.isEmpty()) {
        const QByteArray mac = QMessageAuthenticationCode::hash(body, secret.toUtf8(), QCryptographicHash::Sha256);
        request.setRawHeader("X-VMS-Signature", "sha256=" + mac.toHex());
    }
    return request;
}

// 받는 쪽이 잠깐 안 되는 것으로 볼 수 있는 실패인가 (다시 보낼 만한가).
bool isTemporary(int httpStatus) {
    return httpStatus == 0 || httpStatus == 408 || httpStatus == 429 || httpStatus >= 500;
}

} // namespace

WebhookNotifier::WebhookNotifier(std::function<QString(const QString&)> cameraName, QObject* parent)
    : QObject(parent)
    , m_cameraName(std::move(cameraName))
{
    m_retryTimer.setSingleShot(true);
    connect(&m_retryTimer, &QTimer::timeout, this, &WebhookNotifier::pump);
}

void WebhookNotifier::onEvent(const CameraEvent& event) {
    const AppSettings settings;
    if (settings.webhookUrl().isEmpty()) {
        return;
    }
    const bool alert = event.topic.startsWith("ai:Analysis/Anomaly") || event.topic.startsWith("sys:");
    if (!alert && (settings.webhookLevel() != "all" || event.topic.startsWith("user:"))) {
        return;
    }

    QJsonObject item = ApiJson::cameraEvent(event);
    item.insert("cameraName", event.cameraId.isEmpty() ? QString() : m_cameraName(event.cameraId));
    const QJsonObject body{
        {"type", "vms.event"},
        {"system", settings.systemName()},
        {"sentAt", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
        {"event", item},
    };
    makeRoom();
    Job job;
    job.eventId = event.id;
    job.body = QJsonDocument(body).toJson(QJsonDocument::Compact);
    m_queue.append(job);
    pump();
}

// 밀린 것이 한도에 닿았으면 가장 오래된 것을 버린다 (다시 보내려고 기다리는 것이 더 오래됐다).
void WebhookNotifier::makeRoom() {
    while (m_queue.size() + m_waiting.size() >= MAX_QUEUED) {
        if (!m_waiting.isEmpty()) {
            m_waiting.removeFirst();
        } else {
            m_queue.removeFirst();
        }
        ++m_dropped;
    }
}

void WebhookNotifier::sendTest(const QString& url, const QString& secret, TestCallback callback) {
    const AppSettings settings;
    const QString target = url.trimmed().isEmpty() ? settings.webhookUrl() : url.trimmed();
    if (target.isEmpty()) {
        callback(false, 0, "No address");
        return;
    }
    const QJsonObject body{
        {"type", "vms.test"},
        {"system", settings.systemName()},
        {"sentAt", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
    };
    const QByteArray bytes = QJsonDocument(body).toJson(QJsonDocument::Compact);
    const QString key = secret.isNull() ? settings.webhookSecret() : secret.trimmed();
    QNetworkReply* reply = m_network.post(makeRequest(target, bytes, key, TIMEOUT_MS), bytes);
    connect(reply, &QNetworkReply::finished, this, [reply, callback = std::move(callback)]() {
        reply->deleteLater();
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool ok = reply->error() == QNetworkReply::NoError && httpStatus >= 200 && httpStatus < 300;
        const QString error = ok ? QString() : httpStatus > 0 ? QString("HTTP %1").arg(httpStatus) : reply->errorString();
        qInfo().noquote() << QString("Webhook: test to %1: %2").arg(reply->url().host(), ok ? QString("HTTP %1").arg(httpStatus) : error);
        callback(ok, httpStatus, error);
    });
}

void WebhookNotifier::pump() {
    const AppSettings settings;
    const QString url = settings.webhookUrl();
    if (url.isEmpty()) {
        // 알림을 껐다: 기다리던 것은 보내지 않는다.
        const int waiting = m_queue.size() + m_waiting.size();
        if (waiting > 0) {
            qInfo() << "Webhook: turned off," << waiting << "waiting notification(s) discarded";
            m_dropped += quint64(waiting);
        }
        m_queue.clear();
        m_waiting.clear();
        m_retryTimer.stop();
        return;
    }
    const QString secret = settings.webhookSecret();

    // 다시 보낼 시각이 된 것을 보낼 줄로 옮긴다.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    while (!m_waiting.isEmpty() && m_waiting.first().dueMs <= now) {
        m_queue.append(m_waiting.takeFirst());
    }

    while (m_inFlight < MAX_IN_FLIGHT && !m_queue.isEmpty()) {
        Job job = m_queue.takeFirst();
        ++job.attempt;
        QNetworkRequest request = makeRequest(url, job.body, secret, TIMEOUT_MS);
        request.setRawHeader("X-VMS-Event-Id", job.eventId.toUtf8());
        request.setRawHeader("X-VMS-Attempt", QByteArray::number(job.attempt));
        QNetworkReply* reply = m_network.post(request, job.body);
        ++m_inFlight;
        connect(reply, &QNetworkReply::finished, this, [this, reply, job]() mutable {
            reply->deleteLater();
            --m_inFlight;
            const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (reply->error() == QNetworkReply::NoError && httpStatus >= 200 && httpStatus < 300) {
                ++m_sent;
                m_lastSentAt = QDateTime::currentDateTimeUtc();
                if (m_failing) {
                    qInfo() << "Webhook: delivery works again";
                }
                m_failing = false;
                m_lastError.clear();
            } else {
                m_lastError = httpStatus > 0 ? QString("HTTP %1").arg(httpStatus) : reply->errorString();
                if (!m_failing) {
                    // 주소에 토큰이 들어 있을 수 있으므로 로그에는 호스트까지만 적는다.
                    qWarning().noquote() << QString("Webhook: cannot deliver to %1: %2 (further failures are only counted)")
                                                .arg(reply->url().host(), m_lastError);
                }
                m_failing = true;
                if (isTemporary(httpStatus) && job.attempt <= MAX_RETRIES) {
                    ++m_retried;
                    job.dueMs = QDateTime::currentMSecsSinceEpoch() + kRetryDelayMs[job.attempt - 1];
                    // dueMs 순서를 지킨다 (늦게 실패한 앞 순번이 뒤에 들어올 수 있다).
                    int at = m_waiting.size();
                    while (at > 0 && m_waiting.at(at - 1).dueMs > job.dueMs) {
                        --at;
                    }
                    m_waiting.insert(at, job);
                } else {
                    ++m_failed;
                }
            }
            pump();
        });
    }
    scheduleRetry();
}

void WebhookNotifier::scheduleRetry() {
    if (m_waiting.isEmpty()) {
        m_retryTimer.stop();
        return;
    }
    const qint64 wait = m_waiting.first().dueMs - QDateTime::currentMSecsSinceEpoch();
    m_retryTimer.start(int(qBound(qint64(50), wait, qint64(600000))));
}

QJsonObject WebhookNotifier::status() const {
    const AppSettings settings;
    const QString url = settings.webhookUrl();
    return QJsonObject{
        {"enabled", !url.isEmpty()},
        {"host", QUrl(url).host()},   // 주소 전체는 GET /settings (관리자) 에만 있다
        {"level", settings.webhookLevel()},
        {"signed", !settings.webhookSecret().isEmpty()},
        {"sent", qint64(m_sent)},
        {"failed", qint64(m_failed)},       // 다시 보내기까지 끝내 실패한 것
        {"retried", qint64(m_retried)},     // 다시 보내기로 한 횟수
        {"dropped", qint64(m_dropped)},
        {"queued", m_queue.size() + m_inFlight},
        {"waiting", m_waiting.size()},      // 다시 보낼 시각을 기다리는 것
        {"lastError", m_lastError},
        {"lastSentAt", ApiJson::time(m_lastSentAt)},
    };
}
