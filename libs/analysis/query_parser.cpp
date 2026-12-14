#include "query_parser.h"

#include <QDebug>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimeZone>

#include "app_settings.h"
#include "capture_store.h"
#include "device_registry.h"

namespace {

QueryParseResult failure(int httpStatus, const QString& code, const QString& message) {
    QueryParseResult result;
    result.httpStatus = httpStatus;
    result.errorCode = code;
    result.errorMessage = message;
    return result;
}

// 시간대 표시가 없는 시각은 이 PC 의 시간으로 본다 ("어제"는 이 PC 의 어제다).
QDateTime readTime(const QJsonValue& value) {
    const QString text = value.toString();
    QDateTime time = QDateTime::fromString(text, Qt::ISODateWithMs);
    if (!time.isValid()) {
        time = QDateTime::fromString(text, Qt::ISODate);
    }
    return time;
}

QString word(const QJsonValue& value) {
    const QString text = value.toString().trimmed().toLower();
    return (text == "unknown" || text == "any") ? QString() : text;
}

} // namespace

QueryParser::QueryParser(DeviceRegistry* registry, QObject* parent)
    : QObject(parent)
    , m_registry(registry) {
}

void QueryParser::parse(const QString& query, QueryParseCallback callback) {
    QString url = AppSettings().analyzerUrl().trimmed();
    while (url.endsWith('/')) {
        url.chop(1);
    }
    if (url.isEmpty()) {
        callback(failure(503, "analyzer_off", "No Analyzer is configured (analysis.analyzerUrl is empty)"));
        return;
    }
    if (m_inFlight >= MAX_IN_FLIGHT) {
        callback(failure(503, "query_busy", "Too many questions are being interpreted. Try again in a moment"));
        return;
    }

    const QDateTime now = QDateTime::currentDateTime();
    QJsonArray channels;
    QStringList cameraIds;
    const QList<CameraInfo> cameras = m_registry->getAllCameras();
    for (const CameraInfo& camera : cameras) {
        channels.append(QJsonObject{{"id", camera.id}, {"name", camera.name}});
        cameraIds.append(camera.id);
    }
    const QJsonObject body{
        {"query", query},
        {"now", now.toOffsetFromUtc(now.offsetFromUtc()).toString(Qt::ISODate)},
        {"tz", QString::fromLatin1(QTimeZone::systemTimeZoneId())},
        {"channels", channels},
    };
    QNetworkRequest request(QUrl(url + "/v1/parse_query"));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setTransferTimeout(REQUEST_TIMEOUT_MS);
    // TODO(analyzer): Analyzer 가 다른 PC 에 있으면 인증(API 키 헤더)과 TLS 가 필요하다 (AnalysisQueue 와 같이 정한다).
    QNetworkReply* reply = m_network.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    ++m_inFlight;
    QElapsedTimer clock;
    clock.start();
    connect(reply, &QNetworkReply::finished, this, [this, reply, query, cameraIds, now, clock, callback = std::move(callback)]() {
        reply->deleteLater();
        --m_inFlight;
        const int latencyMs = int(clock.elapsed());
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        QueryParseResult result;
        if (status == 0 || status == 429 || status >= 500) {
            result = failure(502, "analyzer_unreachable",
                             status == 0 ? reply->errorString() : QString("The Analyzer answered HTTP %1").arg(status));
        } else if (status != 200) {
            result = failure(502, "analyzer_bad_answer",
                             QString("The Analyzer answered HTTP %1: %2").arg(status).arg(QString::fromUtf8(reply->readAll().left(200))));
        } else {
            QJsonParseError parseError;
            const QJsonDocument document = QJsonDocument::fromJson(reply->readAll(), &parseError);
            if (!document.isObject()) {
                result = failure(502, "analyzer_bad_answer", "The Analyzer's answer is not a JSON object: " + parseError.errorString());
            } else {
                result = readAnswer(document.object(), cameraIds, now);
            }
        }
        result.latencyMs = latencyMs;
        if (result.ok) {
            qInfo().noquote() << "Query:" << query << "->" << QJsonDocument(result.conditions).toJson(QJsonDocument::Compact)
                              << QString("(%1 ms)").arg(latencyMs);
        } else {
            qWarning().noquote() << "Query: cannot interpret" << query << ":" << result.errorCode << result.errorMessage;
        }
        callback(result);
    });
}

QueryParseResult QueryParser::readAnswer(const QJsonObject& answer, const QStringList& knownCameraIds, const QDateTime& now) {
    QueryParseResult result;
    result.ok = true;
    result.httpStatus = 200;

    // 기간
    const QJsonObject time = answer.value("time").toObject();
    QDateTime from = readTime(time.value("from"));
    QDateTime to = readTime(time.value("to"));
    if (from.isValid() && !to.isValid()) {
        to = now;                                   // "어제부터"
    }
    if (!from.isValid() || !to.isValid() || to <= from) {
        to = now;
        from = now.addDays(-DEFAULT_RANGE_DAYS);    // 때를 말하지 않은 질의
    }
    if (from.daysTo(to) > MAX_RANGE_DAYS) {
        from = to.addDays(-MAX_RANGE_DAYS);
    }
    result.conditions.insert("from", from.toUTC().toString(Qt::ISODateWithMs));
    result.conditions.insert("to", to.toUTC().toString(Qt::ISODateWithMs));

    // 카메라
    QJsonArray cameraIds;
    const QJsonArray channelIds = answer.value("channel_ids").toArray();
    for (const QJsonValue& id : channelIds) {
        if (knownCameraIds.contains(id.toString())) {
            cameraIds.append(id.toString());
        }
    }
    if (!cameraIds.isEmpty()) {
        result.conditions.insert("cameraIds", cameraIds);
    }

    // 객체 조건 (한도는 /search 와 같이 8개)
    QJsonArray objects;
    const QJsonArray answerObjects = answer.value("objects").toArray();
    for (const QJsonValue& value : answerObjects) {
        const QJsonObject source = value.toObject();
        QJsonObject object;
        for (const char* key : {"type", "action", "direction", "region"}) {
            const QString text = word(source.value(QLatin1String(key)));
            if (!text.isEmpty() && text != "none") {
                object.insert(QLatin1String(key), text);
            }
        }
        QJsonObject attributes;
        const QJsonObject sourceAttributes = source.value("attributes").toObject();
        for (auto it = sourceAttributes.constBegin(); it != sourceAttributes.constEnd(); ++it) {
            const QString text = word(it.value());
            if (!text.isEmpty() && CaptureStore::isSearchableAttribute(it.key())) {
                attributes.insert(it.key(), text);
            }
        }
        if (!attributes.isEmpty()) {
            object.insert("attributes", attributes);
        }
        if (!object.isEmpty() && objects.size() < 8) {
            objects.append(object);
        }
    }
    if (!objects.isEmpty()) {
        result.conditions.insert("objects", objects);
    }

    // 키워드 (한도 16개)
    QJsonArray keywords;
    const QJsonArray answerKeywords = answer.value("keywords").toArray();
    for (const QJsonValue& value : answerKeywords) {
        const QString text = value.toString().trimmed();
        if (!text.isEmpty() && keywords.size() < 16) {
            keywords.append(text);
        }
    }
    if (!keywords.isEmpty()) {
        result.conditions.insert("keywords", keywords);
    }

    result.freeText = answer.value("free_text").toString();
    if (answer.value("confidence").isDouble()) {
        result.confidence = qBound(0.0, answer.value("confidence").toDouble(), 1.0);
    }
    return result;
}
