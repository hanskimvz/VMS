#include "live_channel.h"

#include <QDebug>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>

#include "media_frame.h"
#include "stream_hub.h"

// 연결 하나. 메인 스레드에서만 산다. 허브는 다른 스레드에서 wake 만 부른다.
class LiveChannel::Connection : public QObject {
public:
    Connection(LiveChannel* channel, QWebSocket* socket, const QString& hubKey, const QString& token)
        : QObject(channel), m_channel(channel), m_socket(socket), m_hubKey(hubKey), m_token(token)
    {
        m_socket->setParent(this);
        connect(m_socket, &QWebSocket::bytesWritten, this, [this](qint64) {
            m_lastProgress.restart();
            drain();
        });
        connect(m_socket, &QWebSocket::disconnected, this, [this]() { m_channel->remove(this); });
        m_lastProgress.start();
    }

    ~Connection() override {
        m_channel->m_hub->unsubscribe(m_subscription);
    }

    bool start() {
        m_subscription = m_channel->m_hub->subscribe(m_hubKey, [this]() {
            // 카메라 세션 스레드에서 불린다. 메인 스레드로 넘기기만 한다.
            QMetaObject::invokeMethod(this, [this]() { drain(); }, Qt::QueuedConnection);
        });
        return m_subscription != nullptr;
    }

    const QString& token() const { return m_token; }
    const QString& hubKey() const { return m_hubKey; }
    QWebSocket* socket() const { return m_socket; }
    quint64 droppedPackets() const { return m_subscription ? m_subscription->droppedPackets() : 0; }

    // 송신 버퍼가 찬 채로 얼마나 그대로인지 (ms). 밀려 있지 않으면 0.
    qint64 stalledFor() const {
        return m_socket->bytesToWrite() > 0 ? m_lastProgress.elapsed() : 0;
    }

    // 소켓을 이 객체에서 떼어 돌려준다. 그 뒤 이 객체는 지워도 된다.
    QWebSocket* releaseSocket() {
        QWebSocket* socket = m_socket;
        socket->disconnect(this);
        socket->setParent(nullptr);
        m_socket = nullptr;
        m_closed = true;
        return socket;
    }

private:
    void drain() {
        if (m_closed || !m_subscription) {
            return;
        }
        m_subscription->beginDrain();
        while (!m_closed && m_socket->bytesToWrite() < SEND_BUFFER_LIMIT) {
            const QList<StreamItem> items = m_subscription->take(16);
            if (items.isEmpty()) {
                break;
            }
            for (const StreamItem& item : items) {
                send(item);
                if (m_closed) {
                    break;
                }
            }
        }
        // 지금 바로 소켓에 쓴다. 그러지 않으면 Qt 는 "쓸 수 있음" 알림(네이티브 메시지)을 받은 뒤에야 보내는데,
        // 연결이 많으면 그 알림이 줄을 이어 다른 스레드가 부친 이벤트(위의 wake 포함)가 0.1~0.5초씩 밀린다
        // (Windows 의 Qt 이벤트 루프는 네이티브 메시지가 남아 있는 동안 부친 이벤트를 처리하지 않는다).
        if (!m_closed && m_socket->bytesToWrite() > 0) {
            m_socket->flush();
        }
        // 송신 버퍼 때문에 멈췄으면 bytesWritten 이 다시 부른다.
    }

    void send(const StreamItem& item) {
        switch (item.type) {
        case StreamItem::Type::Tracks:
            m_socket->sendTextMessage(QString::fromUtf8(
                QJsonDocument(MediaFrame::infoMessage(item.tracks)).toJson(QJsonDocument::Compact)));
            break;
        case StreamItem::Type::State:
            m_socket->sendTextMessage(QString::fromUtf8(QJsonDocument(QJsonObject{
                {"type", "stream.state"}, {"state", item.state}, {"error", item.error},
            }).toJson(QJsonDocument::Compact)));
            break;
        case StreamItem::Type::Packet: {
            const MediaPacket& packet = *item.packet;
            MediaFrameHeader header;
            header.track = packet.track;
            header.flags = item.flags | (packet.keyframe ? MediaFrame::Keyframe : 0);
            header.sequence = packet.track < SEQUENCE_TRACKS ? ++m_sequence[packet.track] : 0;
            header.pts = packet.ptsUs;
            header.wallClock = packet.wallClockMs;
            m_socket->sendBinaryMessage(MediaFrame::encode(header, packet.payload));
            break;
        }
        case StreamItem::Type::Closed: {
            // 스트림이 없어졌다. 알리고 닫는다. remove 가 이 객체를 지우므로 이 뒤로는 멤버를 건드리지 않는다.
            LiveChannel* channel = m_channel;
            QWebSocket* socket = releaseSocket();
            socket->sendTextMessage(errorMessage("stream_closed", item.error));
            closeGracefully(socket, QWebSocketProtocol::CloseCodeGoingAway, "stream closed");
            channel->remove(this);
            break;
        }
        case StreamItem::Type::Gap:
        case StreamItem::Type::End:
            break;   // 재생 전용. 라이브에서는 나오지 않는다
        }
    }

    static constexpr int SEQUENCE_TRACKS = 8;

    LiveChannel* m_channel;
    QWebSocket* m_socket;
    QString m_hubKey;
    QString m_token;
    std::shared_ptr<StreamSubscription> m_subscription;
    quint32 m_sequence[SEQUENCE_TRACKS] = {};
    QElapsedTimer m_lastProgress;
    bool m_closed = false;
};

LiveChannel::LiveChannel(StreamHub* hub, QObject* parent)
    : QObject(parent)
    , m_hub(hub)
{
    m_stallTimer.setInterval(5000);
    connect(&m_stallTimer, &QTimer::timeout, this, [this]() {
        const QList<Connection*> connections = m_connections;
        for (Connection* connection : connections) {
            if (connection->stalledFor() > STALL_TIMEOUT_MS) {
                qWarning().noquote() << "Live channel: dropping a stalled client of" << connection->hubKey();
                QWebSocket* socket = connection->releaseSocket();
                remove(connection);
                socket->abort();
                socket->deleteLater();
            }
        }
    });
    m_stallTimer.start();
}

LiveChannel::~LiveChannel() {
    closeAll();
}

QString LiveChannel::errorMessage(const QString& code, const QString& message) {
    return QString::fromUtf8(QJsonDocument(QJsonObject{
        {"type", "error"}, {"code", code}, {"message", message},
    }).toJson(QJsonDocument::Compact));
}

void LiveChannel::closeGracefully(QWebSocket* socket, QWebSocketProtocol::CloseCode code, const QString& reason) {
    // close() 직후에 지우면 닫기 프레임이 나가지 않는다. 닫기 절차가 끝나면 지우고, 응답이 없으면 강제로 끊는다.
    connect(socket, &QWebSocket::disconnected, socket, &QObject::deleteLater);
    QTimer::singleShot(CLOSE_TIMEOUT_MS, socket, [socket]() { socket->abort(); });
    socket->close(code, reason);
}

void LiveChannel::reject(std::unique_ptr<QWebSocket> socket, const QString& code, const QString& message) {
    QWebSocket* raw = socket.release();
    raw->sendTextMessage(errorMessage(code, message));
    closeGracefully(raw, QWebSocketProtocol::CloseCodeNormal, code);
}

void LiveChannel::addClient(std::unique_ptr<QWebSocket> socket, const QString& hubKey, const QString& token) {
    auto* connection = new Connection(this, socket.release(), hubKey, token);
    if (!connection->start()) {
        std::unique_ptr<QWebSocket> back(connection->releaseSocket());
        delete connection;
        reject(std::move(back), "stream_unavailable", "The engine has no session for this stream");
        return;
    }
    m_connections.append(connection);
    qInfo().noquote() << QString("Live channel: client joined %1 (%2 client(s))").arg(hubKey).arg(m_connections.size());
}

void LiveChannel::remove(Connection* connection) {
    if (!m_connections.removeOne(connection)) {
        return;
    }
    qInfo().noquote() << QString("Live channel: client left %1 (%2 client(s), dropped %3 packet(s) for it)")
        .arg(connection->hubKey()).arg(m_connections.size()).arg(connection->droppedPackets());
    connection->deleteLater();
}

void LiveChannel::closeSession(const QString& token) {
    const QList<Connection*> connections = m_connections;
    for (Connection* connection : connections) {
        if (connection->token() == token) {
            QWebSocket* socket = connection->releaseSocket();
            remove(connection);
            socket->sendTextMessage(errorMessage("session_expired", "The session has ended"));
            closeGracefully(socket, QWebSocketProtocol::CloseCodePolicyViolated, "session expired");
        }
    }
}

void LiveChannel::closeAll() {
    const QList<Connection*> connections = m_connections;
    for (Connection* connection : connections) {
        QWebSocket* socket = connection->releaseSocket();
        remove(connection);
        closeGracefully(socket, QWebSocketProtocol::CloseCodeGoingAway, "engine stopping");
    }
}
