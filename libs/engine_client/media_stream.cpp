#include "media_stream.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QUrlQuery>

#include "engine_client.h"

MediaStream::MediaStream(EngineClient* client, QObject* parent)
    : QObject(parent)
    , m_client(client)
{
}

MediaStream::~MediaStream() {
    close();
}

void MediaStream::openLive(const QString& cameraId, bool subStream) {
    QUrlQuery query;
    query.addQueryItem("stream", subStream ? "sub" : "main");
    open(m_client->webSocketUrl("/ws/live/" + cameraId, query));
}

void MediaStream::openPlayback(const QString& cameraId, const QDateTime& start, double speed) {
    QUrlQuery query;
    query.addQueryItem("start", start.toUTC().toString(Qt::ISODateWithMs));
    query.addQueryItem("speed", QString::number(speed));
    open(m_client->webSocketUrl("/ws/playback/" + cameraId, query));
}

void MediaStream::sendControl(const QJsonObject& message) {
    if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState) {
        m_socket->sendTextMessage(QString::fromUtf8(QJsonDocument(message).toJson(QJsonDocument::Compact)));
    }
}

void MediaStream::seek(const QDateTime& time) {
    sendControl(QJsonObject{{"type", "seek"}, {"time", time.toUTC().toString(Qt::ISODateWithMs)}});
}

void MediaStream::setSpeed(double speed) {
    sendControl(QJsonObject{{"type", "speed"}, {"value", speed}});
}

void MediaStream::pause() {
    sendControl(QJsonObject{{"type", "pause"}});
}

void MediaStream::resume() {
    sendControl(QJsonObject{{"type", "resume"}});
}

void MediaStream::step() {
    sendControl(QJsonObject{{"type", "step"}});
}

void MediaStream::open(const QUrl& url) {
    close();

    m_socket = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    QWebSocket* socket = m_socket;
    connect(socket, &QWebSocket::connected, this, &MediaStream::opened);
    connect(socket, &QWebSocket::connected, socket, [socket]() { socket->setProperty("wasOpen", true); });
    connect(socket, &QWebSocket::textMessageReceived, this, &MediaStream::onTextMessage);
    connect(socket, &QWebSocket::binaryMessageReceived, this, &MediaStream::onBinaryMessage);
    connect(socket, &QWebSocket::errorOccurred, this, [this, socket](QAbstractSocket::SocketError) {
        if (socket == m_socket) {
            emit failed("network_error", socket->errorString());
            finish();
        }
    });
    connect(socket, &QWebSocket::disconnected, this, [this, socket]() {
        if (socket == m_socket) {
            // 접속하지 못했을 때(엔진이 꺼져 있음) Qt 는 errorOccurred 보다 disconnected 를 먼저 내기도 한다.
            // 그러면 아래 finish() 가 연결을 끊어 오류가 전달되지 않으므로 여기서 알린다.
            if (!socket->property("wasOpen").toBool()) {
                emit failed("network_error", socket->errorString());
            }
            finish();
        }
    });

    if (!url.isValid()) {
        // 시그널은 호출이 돌아간 뒤에 낸다. 부른 쪽이 연결을 마칠 시간을 준다.
        QMetaObject::invokeMethod(this, [this, socket]() {
            if (socket == m_socket) {
                emit failed("not_connected", "Not connected to the engine");
                finish();
            }
        }, Qt::QueuedConnection);
        return;
    }
    socket->open(url);
}

void MediaStream::close() {
    if (!m_socket) {
        return;
    }
    QWebSocket* socket = m_socket;
    m_socket = nullptr;
    socket->disconnect(this);
    socket->abort();
    socket->deleteLater();
}

void MediaStream::finish() {
    if (!m_socket) {
        return;
    }
    close();
    emit closed();
}

void MediaStream::onTextMessage(const QString& message) {
    const QJsonObject json = QJsonDocument::fromJson(message.toUtf8()).object();
    const QString type = json.value("type").toString();
    if (type == "info") {
        emit infoReceived(MediaFrame::tracksFromInfo(json));
    } else if (type == "stream.state") {
        emit stateChanged(json.value("state").toString(), json.value("error").toString());
    } else if (type == "gap") {
        emit gapReceived(QDateTime::fromString(json.value("from").toString(), Qt::ISODateWithMs),
                         QDateTime::fromString(json.value("to").toString(), Qt::ISODateWithMs));
    } else if (type == "end") {
        emit endReceived();
    } else if (type == "error") {
        emit failed(json.value("code").toString(), json.value("message").toString());
        // 엔진이 곧 닫는다. closed() 는 그때 난다.
    }
    // 모르는 메시지는 무시한다 (엔진이 종류를 늘려도 옛 클라이언트가 깨지지 않도록).
}

void MediaStream::onBinaryMessage(const QByteArray& message) {
    MediaFrameHeader header;
    QByteArray payload;
    if (MediaFrame::decode(message, &header, &payload)) {
        emit frameReceived(header, payload);
    }
}
