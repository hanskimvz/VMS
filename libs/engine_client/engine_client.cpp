#include "engine_client.h"

#include <QDebug>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>

#include "api_json.h"
#include "onvif_json.h"

namespace {

const char kApiPrefix[] = "/api/v1";
const int kRetryDelaysMs[] = {1000, 2000, 5000, 10000};

ApiResult clientError(const QString& code, const QString& message) {
    ApiResult result;
    result.errorCode = code;
    result.errorMessage = message;
    return result;
}

QUrlQuery rangeQuery(const QString& cameraId, const QDateTime& from, const QDateTime& to) {
    QUrlQuery query;
    query.addQueryItem("cameraId", cameraId);
    // 항상 "...Z" 형식으로 보낸다. '+' 가 들어가면 URL 에서 공백으로 읽힐 수 있다.
    query.addQueryItem("from", from.toUTC().toString(Qt::ISODateWithMs));
    query.addQueryItem("to", to.toUTC().toString(Qt::ISODateWithMs));
    return query;
}

} // namespace

EngineClient::EngineClient(QObject* parent)
    : QObject(parent)
    , m_serverUrl(defaultServerUrl())
{
    m_retryTimer.setSingleShot(true);
    connect(&m_retryTimer, &QTimer::timeout, this, &EngineClient::beginConnect);
    connect(&m_pingTimer, &QTimer::timeout, this, &EngineClient::onPingTimer);
}

EngineClient::~EngineClient() {
    closeSocket();
}

QUrl EngineClient::defaultServerUrl() {
    return QUrl("http://127.0.0.1:8600");
}

void EngineClient::setServerUrl(const QUrl& url) {
    QUrl clean = url;
    clean.setPath(QString());
    clean.setQuery(QString());
    clean.setFragment(QString());
    m_serverUrl = clean;
}

// ---------------------------------------------------------------------------------------------
// 접속
// ---------------------------------------------------------------------------------------------

void EngineClient::connectToEngine(const QString& username, const QString& password) {
    m_retryTimer.stop();
    closeSocket();
    m_username = username.trimmed();
    m_password = password;
    m_token.clear();
    m_everConnected = false;
    m_retryIndex = 0;
    setState(State::Connecting);
    beginConnect();
}

void EngineClient::disconnectFromEngine() {
    m_retryTimer.stop();
    ++m_attempt;   // 진행 중이던 접속 절차의 응답을 버린다
    if (!m_token.isEmpty()) {
        // 응답을 기다리지 않는다. 엔진에 닿지 않아도 토큰은 시간이 지나면 만료된다.
        post("/auth/logout", QJsonObject(), this, [](const ApiResult&) {});
        m_token.clear();
    }
    closeSocket();
    m_password.clear();
    setState(State::Disconnected);
}

void EngineClient::beginConnect() {
    ++m_attempt;
    closeSocket();
    requestInfo();
}

void EngineClient::requestInfo() {
    const int attempt = m_attempt;
    get("/system/info", QUrlQuery(), this, [this, attempt](const ApiResult& result) {
        if (attempt != m_attempt) {
            return;
        }
        if (!result.ok) {
            handleFailure(result, true);
            return;
        }
        m_info.name = result.body.value("name").toString();
        m_info.version = result.body.value("version").toString();
        m_info.apiVersion = result.body.value("apiVersion").toInt();
        m_info.requireLogin = result.body.value("requireLogin").toBool();
        if (m_info.apiVersion != API_VERSION) {
            handleFailure(clientError("version_mismatch",
                QString("Engine API version %1, this client needs %2").arg(m_info.apiVersion).arg(API_VERSION)), false);
            return;
        }
        requestLogin();
    });
}

void EngineClient::requestLogin() {
    const int attempt = m_attempt;
    m_token.clear();
    // 본문이 비어 있으면 엔진은 "계정 없는 로그인"으로 본다.
    QJsonObject body;
    if (!m_username.isEmpty()) {
        body["username"] = m_username;
        body["password"] = m_password;
    }
    post("/auth/login", body, this, [this, attempt](const ApiResult& result) {
        if (attempt != m_attempt) {
            return;
        }
        if (!result.ok) {
            // 엔진이 대답했는데 거절한 것(계정 오류 등)은 다시 해도 같다. 닿지 못한 것만 다시 시도한다.
            handleFailure(result, result.httpStatus == 0);
            return;
        }
        m_token = result.body.value("token").toString();
        m_user = ApiJson::userFromJson(result.body.value("user").toObject());
        if (m_token.isEmpty()) {
            handleFailure(clientError("invalid_response", "Login response has no token"), false);
            return;
        }
        openSocket();
    });
}

QUrl EngineClient::webSocketUrl(const QString& path, const QUrlQuery& query) const {
    if (m_token.isEmpty()) {
        return QUrl();
    }
    QUrl url = m_serverUrl;
    url.setScheme(m_serverUrl.scheme() == "https" ? "wss" : "ws");
    url.setPath(QString(kApiPrefix) + path);
    QUrlQuery full = query;
    full.addQueryItem("token", m_token);
    url.setQuery(full);
    return url;
}

void EngineClient::openSocket() {
    QUrl url = m_serverUrl;
    url.setScheme(m_serverUrl.scheme() == "https" ? "wss" : "ws");
    url.setPath(QString(kApiPrefix) + "/ws/events");
    QUrlQuery query;
    query.addQueryItem("token", m_token);
    url.setQuery(query);

    m_socket = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    connect(m_socket, &QWebSocket::connected, this, &EngineClient::onSocketConnected);
    connect(m_socket, &QWebSocket::disconnected, this, &EngineClient::onSocketDisconnected);
    connect(m_socket, &QWebSocket::errorOccurred, this, &EngineClient::onSocketError);
    connect(m_socket, &QWebSocket::textMessageReceived, this, &EngineClient::onSocketTextMessage);
    connect(m_socket, &QWebSocket::pong, this, [this]() { m_lastPong.restart(); });
    m_socket->open(url);
}

void EngineClient::closeSocket() {
    m_pingTimer.stop();
    if (!m_socket) {
        return;
    }
    QWebSocket* socket = m_socket;
    m_socket = nullptr;
    socket->disconnect(this);
    socket->abort();
    socket->deleteLater();
}

void EngineClient::onSocketConnected() {
    m_everConnected = true;
    m_retryIndex = 0;
    m_lastPong.start();
    m_pingTimer.start(PING_INTERVAL_MS);
    sendSubscription();
    qInfo().noquote() << QString("Engine: connected to %1 as %2 (%3)")
        .arg(m_serverUrl.toString(), m_user.username, ApiJson::roleName(m_user.role));
    setState(State::Connected);
    emit connected();
}

void EngineClient::onSocketDisconnected() {
    const QString reason = m_socket && !m_socket->closeReason().isEmpty()
        ? m_socket->closeReason() : QString("event channel closed");
    handleFailure(clientError("network_error", reason), true);
}

void EngineClient::onSocketError() {
    const QString reason = m_socket ? m_socket->errorString() : QString("event channel error");
    handleFailure(clientError("network_error", reason), true);
}

void EngineClient::onSocketTextMessage(const QString& message) {
    const QJsonObject json = QJsonDocument::fromJson(message.toUtf8()).object();
    const QString type = json.value("type").toString();
    if (type.isEmpty()) {
        return;
    }
    emit eventReceived(type, json.value("data").toObject(), ApiJson::parseTime(json.value("time").toString()));
}

void EngineClient::onPingTimer() {
    if (!m_socket) {
        return;
    }
    // 엔진 PC 가 꺼지거나 케이블이 빠지면 소켓은 한참 동안 끊긴 줄 모른다. 응답이 없으면 직접 끊는다.
    if (m_lastPong.elapsed() > PONG_TIMEOUT_MS) {
        handleFailure(clientError("network_error", "engine does not answer"), true);
        return;
    }
    m_socket->ping();
}

void EngineClient::handleFailure(const ApiResult& error, bool retryable) {
    if (m_state == State::Disconnected || m_retryTimer.isActive()) {
        return;   // 이미 처리했다 (소켓은 오류와 끊김을 연달아 알린다)
    }
    ++m_attempt;
    closeSocket();

    if (retryable && (m_everConnected || m_retryFirstConnect)) {
        if (m_state == State::Connected) {
            qWarning().noquote() << "Engine: connection lost:" << error.errorMessage;
            setState(State::Reconnecting);
            emit connectionLost(error.errorMessage);
        }
        scheduleRetry();
        return;
    }

    qWarning().noquote() << QString("Engine: cannot connect to %1: %2 (%3)")
        .arg(m_serverUrl.toString(), error.errorCode, error.errorMessage);
    m_token.clear();
    setState(State::Disconnected);
    emit connectFailed(error);
}

void EngineClient::scheduleRetry() {
    const int count = static_cast<int>(sizeof(kRetryDelaysMs) / sizeof(kRetryDelaysMs[0]));
    m_retryTimer.start(kRetryDelaysMs[qMin(m_retryIndex, count - 1)]);
    ++m_retryIndex;
}

void EngineClient::setState(State state) {
    if (m_state == state) {
        return;
    }
    m_state = state;
    emit stateChanged(state);
}

void EngineClient::setEventTopics(const QStringList& topics) {
    m_topics = topics;
    sendSubscription();
}

void EngineClient::sendSubscription() {
    // 필터가 없으면 보내지 않는다. 엔진의 기본값이 "전부"다.
    if (!m_socket || m_socket->state() != QAbstractSocket::ConnectedState || m_topics.isEmpty()) {
        return;
    }
    const QJsonObject message{
        {"type", "subscribe"},
        {"topics", QJsonArray::fromStringList(m_topics)},
    };
    m_socket->sendTextMessage(QString::fromUtf8(QJsonDocument(message).toJson(QJsonDocument::Compact)));
}

// ---------------------------------------------------------------------------------------------
// REST
// ---------------------------------------------------------------------------------------------

void EngineClient::get(const QString& path, const QUrlQuery& query, const QObject* context, Callback callback) {
    send(Verb::Get, path, query, nullptr, context, std::move(callback));
}

void EngineClient::post(const QString& path, const QJsonObject& body, const QObject* context, Callback callback,
                        int timeoutMs) {
    send(Verb::Post, path, QUrlQuery(), &body, context, std::move(callback), timeoutMs);
}

void EngineClient::put(const QString& path, const QJsonObject& body, const QObject* context, Callback callback) {
    send(Verb::Put, path, QUrlQuery(), &body, context, std::move(callback));
}

void EngineClient::del(const QString& path, const QObject* context, Callback callback) {
    send(Verb::Delete, path, QUrlQuery(), nullptr, context, std::move(callback));
}

void EngineClient::send(Verb verb, const QString& path, const QUrlQuery& query, const QJsonObject* body,
                        const QObject* context, Callback callback, int timeoutMs) {
    QUrl url = m_serverUrl;
    url.setPath(QString(kApiPrefix) + path);
    url.setQuery(query);

    QNetworkRequest request(url);
    request.setTransferTimeout(timeoutMs);
    if (!m_token.isEmpty()) {
        request.setRawHeader("Authorization", "Bearer " + m_token.toLatin1());
    }

    QNetworkReply* reply = nullptr;
    if (verb == Verb::Get) {
        reply = m_network.get(request);
    } else if (verb == Verb::Delete) {
        reply = m_network.deleteResource(request);
    } else {
        // 빈 객체는 본문 없이 보낸다 (엔진의 계정 없는 로그인이 빈 본문을 본다).
        QByteArray data;
        if (body && !body->isEmpty()) {
            data = QJsonDocument(*body).toJson(QJsonDocument::Compact);
            request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        }
        reply = (verb == Verb::Put) ? m_network.put(request, data) : m_network.post(request, data);
    }

    // 요청을 보낼 때의 토큰. 응답이 왔을 때 그사이 다시 로그인했으면 401 을 "세션 만료"로 보지 않는다.
    const QString tokenUsed = m_token;
    const QPointer<const QObject> guard(context ? context : this);
    connect(reply, &QNetworkReply::finished, this, [this, reply, guard, tokenUsed, callback = std::move(callback)]() {
        reply->deleteLater();
        const ApiResult result = readReply(reply);
        if (guard && callback) {
            callback(result);
        }
        // 붙어 있는 중에 토큰이 거절되면 엔진이 재시작했거나 세션이 만료된 것이다. 다시 로그인한다.
        if (result.httpStatus == 401 && m_state == State::Connected && !tokenUsed.isEmpty() && tokenUsed == m_token) {
            handleFailure(clientError("unauthorized", "session expired"), true);
        }
    });
}

ApiResult EngineClient::readReply(QNetworkReply* reply) {
    ApiResult result;
    result.httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray data = reply->readAll();

    if (result.httpStatus == 0) {
        result.errorCode = "network_error";
        result.errorMessage = reply->errorString();
        return result;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error == QJsonParseError::NoError && document.isObject()) {
        result.body = document.object();
    }

    if (result.httpStatus >= 200 && result.httpStatus < 300) {
        if (parseError.error != QJsonParseError::NoError && !data.trimmed().isEmpty()) {
            result.errorCode = "invalid_response";
            result.errorMessage = "Response is not JSON: " + parseError.errorString();
            return result;
        }
        result.ok = true;
        return result;
    }

    const QJsonObject error = result.body.value("error").toObject();
    result.errorCode = error.value("code").toString("http_error");
    result.errorMessage = error.value("message").toString(QString("HTTP %1").arg(result.httpStatus));
    result.body = QJsonObject();
    return result;
}

QList<QJsonObject> EngineClient::items(const ApiResult& result) {
    QList<QJsonObject> list;
    if (result.ok) {
        const QJsonArray array = result.body.value("items").toArray();
        for (const QJsonValue& value : array) {
            list.append(value.toObject());
        }
    }
    return list;
}

void EngineClient::fetchCameras(const QObject* context,
                                std::function<void(const ApiResult&, const QList<CameraInfo>&)> callback) {
    get("/cameras", QUrlQuery(), context, [callback = std::move(callback)](const ApiResult& result) {
        QList<CameraInfo> cameras;
        for (const QJsonObject& json : items(result)) {
            cameras.append(ApiJson::cameraFromJson(json));
        }
        callback(result, cameras);
    });
}

void EngineClient::addCamera(const CameraInfo& info, const QObject* context,
                             std::function<void(const ApiResult&, const CameraInfo&)> callback) {
    post("/cameras", ApiJson::cameraWrite(info, true), context, [callback = std::move(callback)](const ApiResult& result) {
        callback(result, result.ok ? ApiJson::cameraFromJson(result.body) : CameraInfo());
    });
}

void EngineClient::updateCamera(const CameraInfo& info, const QObject* context,
                                std::function<void(const ApiResult&, const CameraInfo&)> callback) {
    put("/cameras/" + info.id, ApiJson::cameraWrite(info, true), context,
        [callback = std::move(callback)](const ApiResult& result) {
            callback(result, result.ok ? ApiJson::cameraFromJson(result.body) : CameraInfo());
        });
}

void EngineClient::removeCamera(const QString& id, const QObject* context, Callback callback) {
    del("/cameras/" + id, context, std::move(callback));
}

void EngineClient::fetchRecordings(const QString& cameraId, const QDateTime& from, const QDateTime& to,
                                   const QObject* context,
                                   std::function<void(const ApiResult&, const QList<RecordingInfo>&)> callback) {
    get("/recordings", rangeQuery(cameraId, from, to), context, [callback = std::move(callback)](const ApiResult& result) {
        QList<RecordingInfo> recordings;
        for (const QJsonObject& json : items(result)) {
            recordings.append(ApiJson::recordingFromJson(json));
        }
        callback(result, recordings);
    });
}

void EngineClient::fetchEvents(const QString& cameraId, const QDateTime& from, const QDateTime& to,
                               const QObject* context,
                               std::function<void(const ApiResult&, const QList<CameraEvent>&)> callback) {
    get("/events", rangeQuery(cameraId, from, to), context, [callback = std::move(callback)](const ApiResult& result) {
        QList<CameraEvent> events;
        for (const QJsonObject& json : items(result)) {
            events.append(ApiJson::cameraEventFromJson(json));
        }
        callback(result, events);
    });
}

void EngineClient::fetchRecentEvents(const QString& topicPrefix, const QDateTime& from, const QDateTime& to, int limit,
                                     const QObject* context,
                                     std::function<void(const ApiResult&, const QList<CameraEvent>&)> callback) {
    QUrlQuery query;
    query.addQueryItem("from", from.toUTC().toString(Qt::ISODateWithMs));
    query.addQueryItem("to", to.toUTC().toString(Qt::ISODateWithMs));
    query.addQueryItem("topic", QString::fromLatin1(QUrl::toPercentEncoding(topicPrefix)));
    query.addQueryItem("limit", QString::number(limit));
    get("/events", query, context, [callback = std::move(callback)](const ApiResult& result) {
        QList<CameraEvent> events;
        for (const QJsonObject& json : items(result)) {
            events.append(ApiJson::cameraEventFromJson(json));
        }
        callback(result, events);
    });
}

void EngineClient::searchCaptures(const QJsonObject& conditions, const QObject* context, Callback callback) {
    post("/search", conditions, context, std::move(callback));
}

void EngineClient::searchByQuery(const QString& query, const QString& sort, const QObject* context, Callback callback) {
    QJsonObject body{{"query", query}};
    if (!sort.isEmpty()) {
        body.insert("sort", sort);
    }
    post("/search/query", body, context, std::move(callback), QUERY_TIMEOUT_MS);
}

void EngineClient::fetchCapture(qint64 captureId, const QObject* context, Callback callback) {
    get(QString("/captures/%1").arg(captureId), QUrlQuery(), context, std::move(callback));
}

void EngineClient::fetchPtzStatus(const QString& cameraId, const QObject* context, Callback callback) {
    send(Verb::Get, QString("/cameras/%1/ptz").arg(cameraId), QUrlQuery(), nullptr, context, std::move(callback), 25 * 1000);
}

void EngineClient::sendPtz(const QString& cameraId, PtzAction action, float speed, const QObject* context,
                           Callback callback) {
    const QJsonObject body{
        {"action", OnvifJson::ptzActionName(action)},
        {"speed", speed},
    };
    post(QString("/cameras/%1/ptz").arg(cameraId), body, context, std::move(callback), 25 * 1000);
}

void EngineClient::addBookmark(const QString& cameraId, const QDateTime& time, const QString& text, const QObject* context,
                               Callback callback) {
    const QJsonObject body{
        {"cameraId", cameraId},
        {"time", time.toUTC().toString(Qt::ISODateWithMs)},
        {"text", text},
    };
    post("/events", body, context, std::move(callback));
}

void EngineClient::removeBookmark(const QString& eventId, const QObject* context, Callback callback) {
    del("/events/" + eventId, context, std::move(callback));
}

void EngineClient::fetchCaptureThumbnail(qint64 captureId, const QObject* context,
                                         std::function<void(const ApiResult&, const QByteArray&)> callback) {
    QUrl url = m_serverUrl;
    url.setPath(QString(kApiPrefix) + QString("/captures/%1/thumbnail").arg(captureId));
    QNetworkRequest request(url);
    request.setTransferTimeout(REQUEST_TIMEOUT_MS);
    if (!m_token.isEmpty()) {
        request.setRawHeader("Authorization", "Bearer " + m_token.toLatin1());
    }
    QNetworkReply* reply = m_network.get(request);
    const QPointer<const QObject> guard(context ? context : this);
    connect(reply, &QNetworkReply::finished, this, [reply, guard, callback = std::move(callback)]() {
        reply->deleteLater();
        if (!guard) {
            return;
        }
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 200 && reply->error() == QNetworkReply::NoError) {
            ApiResult result;
            result.ok = true;
            result.httpStatus = status;
            callback(result, reply->readAll());
        } else {
            callback(readReply(reply), QByteArray());
        }
    });
}

QNetworkReply* EngineClient::downloadRecording(const QString& recordingId, const QString& filePath, const QObject* context,
                                               std::function<void(qint64, qint64)> progress, Callback callback) {
    QUrl url = m_serverUrl;
    url.setPath(QString(kApiPrefix) + "/recordings/" + recordingId + "/file");
    return downloadTo(url, REQUEST_TIMEOUT_MS, filePath, context, std::move(progress), std::move(callback));
}

QNetworkReply* EngineClient::downloadClip(const QString& cameraId, const QDateTime& from, const QDateTime& to,
                                          const QString& filePath, const QObject* context,
                                          std::function<void(qint64, qint64)> progress, Callback callback) {
    QUrlQuery query;
    query.addQueryItem("cameraId", cameraId);
    query.addQueryItem("from", from.toUTC().toString(Qt::ISODateWithMs));
    query.addQueryItem("to", to.toUTC().toString(Qt::ISODateWithMs));
    QUrl url = m_serverUrl;
    url.setPath(QString(kApiPrefix) + "/recordings/export");
    url.setQuery(query);
    return downloadTo(url, CLIP_TIMEOUT_MS, filePath, context, std::move(progress), std::move(callback));
}

QNetworkReply* EngineClient::downloadTo(const QUrl& url, int idleTimeoutMs, const QString& filePath, const QObject* context,
                                        std::function<void(qint64, qint64)> progress, Callback callback) {
    auto* file = new QFile(filePath);
    if (!file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        const ApiResult error = clientError("file_error", file->errorString());
        delete file;
        callback(error);
        return nullptr;
    }

    QNetworkRequest request(url);
    request.setTransferTimeout(idleTimeoutMs);   // 이 시간 동안 아무것도 오지 않으면 끊는다 (전체 시간 제한이 아니다)
    if (!m_token.isEmpty()) {
        request.setRawHeader("Authorization", "Bearer " + m_token.toLatin1());
    }
    QNetworkReply* reply = m_network.get(request);
    file->setParent(reply);

    const QPointer<const QObject> guard(context ? context : this);
    // 200 일 때만 파일에 쓴다. 오류 응답(JSON)은 남겨 두었다가 끝났을 때 읽는다.
    connect(reply, &QNetworkReply::readyRead, this, [reply, file]() {
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200) {
            file->write(reply->readAll());
        }
    });
    if (progress) {
        connect(reply, &QNetworkReply::downloadProgress, this, [guard, progress](qint64 received, qint64 total) {
            if (guard) {
                progress(received, total);
            }
        });
    }
    connect(reply, &QNetworkReply::finished, this, [reply, file, guard, callback = std::move(callback)]() {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        ApiResult result;
        if (status == 200 && reply->error() == QNetworkReply::NoError) {
            file->write(reply->readAll());
            const bool written = file->flush() && file->error() == QFileDevice::NoError;
            file->close();
            result.httpStatus = status;
            result.ok = written;
            if (!written) {
                result.errorCode = "file_error";
                result.errorMessage = file->errorString();
            }
        } else if (status == 200 || reply->error() == QNetworkReply::OperationCanceledError) {
            // 받는 도중에 끊겼거나 취소했다.
            result.httpStatus = status;
            result.errorCode = reply->error() == QNetworkReply::OperationCanceledError ? "cancelled" : "network_error";
            result.errorMessage = reply->errorString();
        } else {
            result = readReply(reply);
        }
        if (!result.ok) {
            file->close();
            file->remove();
        }
        if (guard && callback) {
            callback(result);
        }
    });
    return reply;
}

void EngineClient::fetchTimeline(const QStringList& cameraIds, const QDateTime& from, const QDateTime& to,
                                 const QObject* context,
                                 std::function<void(const ApiResult&, const QHash<QString, QList<RecordedRange>>&)> callback) {
    QUrlQuery query;
    query.addQueryItem("cameraIds", cameraIds.join(','));
    query.addQueryItem("from", from.toUTC().toString(Qt::ISODateWithMs));
    query.addQueryItem("to", to.toUTC().toString(Qt::ISODateWithMs));
    get("/recordings/timeline", query, context, [callback = std::move(callback)](const ApiResult& result) {
        QHash<QString, QList<RecordedRange>> timeline;
        if (result.ok) {
            for (auto it = result.body.constBegin(); it != result.body.constEnd(); ++it) {
                QList<RecordedRange> ranges;
                const QJsonArray array = it.value().toArray();
                for (const QJsonValue& value : array) {
                    const QJsonObject json = value.toObject();
                    ranges.append(RecordedRange{ApiJson::parseTime(json.value("start").toString()),
                                                ApiJson::parseTime(json.value("end").toString())});
                }
                timeline.insert(it.key(), ranges);
            }
        }
        callback(result, timeline);
    });
}

void EngineClient::fetchCameraEvents(const QString& cameraId, const QDateTime& from, const QDateTime& to,
                                     const QObject* context,
                                     std::function<void(const ApiResult&, const QList<CameraEvent>&)> callback) {
    get("/events", rangeQuery(cameraId, from, to), context, [callback = std::move(callback)](const ApiResult& result) {
        QList<CameraEvent> events;
        for (const QJsonObject& json : items(result)) {
            events.append(ApiJson::cameraEventFromJson(json));
        }
        callback(result, events);
    });
}
