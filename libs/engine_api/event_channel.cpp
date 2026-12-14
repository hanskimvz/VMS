#include "event_channel.h"

#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include "api_json.h"

EventChannel::EventChannel(QObject* parent)
    : QObject(parent)
{
    connect(&m_pingTimer, &QTimer::timeout, this, &EventChannel::onPingTimer);
    m_pingTimer.start(PING_INTERVAL_MS);
}

EventChannel::~EventChannel() {
    closeAll();
}

void EventChannel::addClient(std::unique_ptr<QWebSocket> socket, const UserAccount& user, const QString& token) {
    Client client;
    client.socket = socket.release();
    client.socket->setParent(this);
    client.user = user;
    client.token = token;
    client.lastPong.start();

    connect(client.socket, &QWebSocket::textMessageReceived, this, &EventChannel::onTextMessage);
    connect(client.socket, &QWebSocket::disconnected, this, &EventChannel::onDisconnected);
    connect(client.socket, &QWebSocket::pong, this, &EventChannel::onPong);

    qInfo() << "Event channel: client connected" << client.socket->peerAddress().toString()
            << "user:" << user.username << "clients:" << m_clients.size() + 1;
    m_clients.append(client);
}

void EventChannel::publish(const QString& type, const QJsonObject& data, UserRole minimumRole) {
    QString message;   // 받을 클라이언트가 있을 때만 만든다
    for (const Client& client : std::as_const(m_clients)) {
        // UserRole 은 값이 작을수록 권한이 크다.
        if (client.user.role > minimumRole || !wants(client, type)) {
            continue;
        }
        if (message.isEmpty()) {
            message = encode(type, data);
        }
        client.socket->sendTextMessage(message);
    }
}

void EventChannel::publish(const QString& type, const QJsonObject& administratorData, const QJsonObject& otherData) {
    QString adminMessage;
    QString otherMessage;
    for (const Client& client : std::as_const(m_clients)) {
        if (!wants(client, type)) {
            continue;
        }
        const bool admin = client.user.isAdministrator();
        QString& message = admin ? adminMessage : otherMessage;
        if (message.isEmpty()) {
            message = encode(type, admin ? administratorData : otherData);
        }
        client.socket->sendTextMessage(message);
    }
}

void EventChannel::closeSession(const QString& token) {
    // release() 가 m_clients 를 바꾸므로 대상을 먼저 모은다.
    QList<QWebSocket*> targets;
    for (const Client& client : std::as_const(m_clients)) {
        if (client.token == token) {
            targets.append(client.socket);
        }
    }
    for (QWebSocket* socket : targets) {
        socket->sendTextMessage(encode("session.expired", QJsonObject()));
        release(socket);
        closeGracefully(socket, QWebSocketProtocol::CloseCodePolicyViolated, "session expired");
    }
}

void EventChannel::closeAll() {
    const QList<Client> clients = m_clients;
    m_clients.clear();
    for (const Client& client : clients) {
        client.socket->disconnect(this);
        closeGracefully(client.socket, QWebSocketProtocol::CloseCodeGoingAway, "engine stopping");
    }
}

void EventChannel::onTextMessage(const QString& message) {
    Client* client = find(sender());
    if (!client) {
        return;
    }
    const QJsonObject json = QJsonDocument::fromJson(message.toUtf8()).object();
    if (json.value("type").toString() == "subscribe") {
        QStringList topics;
        const QJsonArray array = json.value("topics").toArray();
        for (const QJsonValue& value : array) {
            const QString topic = value.toString().trimmed();
            if (!topic.isEmpty()) {
                topics.append(topic);
            }
        }
        client->topics = topics;
    }
    // 그 밖의 메시지는 무시한다 (나중에 종류가 늘어도 옛 엔진이 끊지 않도록).
}

void EventChannel::onDisconnected() {
    auto* socket = qobject_cast<QWebSocket*>(sender());
    if (release(socket)) {
        socket->deleteLater();
    }
}

void EventChannel::onPong() {
    if (Client* client = find(sender())) {
        client->lastPong.restart();
    }
}

void EventChannel::onPingTimer() {
    QList<QWebSocket*> dead;
    for (const Client& client : std::as_const(m_clients)) {
        if (client.lastPong.elapsed() > PONG_TIMEOUT_MS) {
            dead.append(client.socket);
        } else {
            client.socket->ping();
        }
    }
    for (QWebSocket* socket : dead) {
        qWarning() << "Event channel: no pong, dropping" << socket->peerAddress().toString();
        release(socket);
        socket->abort();
        socket->deleteLater();
    }
}

QString EventChannel::encode(const QString& type, const QJsonObject& data) {
    const QJsonObject message{
        {"type", type},
        {"time", ApiJson::time(QDateTime::currentDateTimeUtc())},
        {"data", data},
    };
    return QString::fromUtf8(QJsonDocument(message).toJson(QJsonDocument::Compact));
}

bool EventChannel::wants(const Client& client, const QString& type) {
    if (client.topics.isEmpty()) {
        return true;
    }
    for (const QString& topic : client.topics) {
        if (topic == type || topic == "*") {
            return true;
        }
        if (topic.endsWith(".*") && type.startsWith(topic.left(topic.size() - 1))) {
            return true;
        }
    }
    return false;
}

EventChannel::Client* EventChannel::find(QObject* socket) {
    for (Client& client : m_clients) {
        if (client.socket == socket) {
            return &client;
        }
    }
    return nullptr;
}

bool EventChannel::release(QWebSocket* socket) {
    for (int i = 0; i < m_clients.size(); ++i) {
        if (m_clients[i].socket == socket) {
            qInfo() << "Event channel: client disconnected" << socket->peerAddress().toString()
                    << "user:" << m_clients[i].user.username << "clients:" << m_clients.size() - 1;
            m_clients.removeAt(i);
            socket->disconnect(this);
            return true;
        }
    }
    return false;
}

void EventChannel::closeGracefully(QWebSocket* socket, QWebSocketProtocol::CloseCode code, const QString& reason) {
    // close() 직후에 소켓을 지우면 닫기 프레임이 나가지 않아 상대가 끊긴 줄 모른다.
    // 닫기 절차가 끝나면 지우고, 상대가 응답하지 않으면 잠시 뒤 강제로 끊는다.
    connect(socket, &QWebSocket::disconnected, socket, &QObject::deleteLater);
    QTimer::singleShot(CLOSE_TIMEOUT_MS, socket, [socket]() { socket->abort(); });
    socket->close(code, reason);
}
