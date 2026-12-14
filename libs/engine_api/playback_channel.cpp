#include "playback_channel.h"

#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimeZone>
#include <QTimer>

#include "api_json.h"
#include "media_frame.h"
#include "playback_feed.h"

namespace {

QString toText(const QJsonObject& json) {
    return QString::fromUtf8(QJsonDocument(json).toJson(QJsonDocument::Compact));
}

QJsonValue isoTime(qint64 ms) {
    return ApiJson::time(QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::UTC));
}

} // namespace

class PlaybackChannel::Connection : public QObject {
public:
    Connection(PlaybackChannel* channel, QWebSocket* socket, PlaybackFeed* feed, const QString& label, const QString& token)
        : QObject(channel), m_channel(channel), m_socket(socket), m_feed(feed), m_label(label), m_token(token)
    {
        m_socket->setParent(this);
        m_feed->setParent(this);
        connect(m_socket, &QWebSocket::bytesWritten, this, [this](qint64) { drain(); });
        connect(m_socket, &QWebSocket::textMessageReceived, this, [this](const QString& message) { onControl(message); });
        connect(m_socket, &QWebSocket::disconnected, this, [this]() { m_channel->remove(this); });

        m_feed->setWake([this]() {
            // 재생 세션의 작업 스레드에서 불린다. 메인 스레드로 넘기기만 한다.
            QMetaObject::invokeMethod(this, [this]() { drain(); }, Qt::QueuedConnection);
        });
        m_feed->begin();
    }

    ~Connection() override {
        m_feed->end();   // 작업 스레드를 멈춘다. 이 뒤로 wake 는 오지 않는다.
    }

    const QString& token() const { return m_token; }
    const QString& label() const { return m_label; }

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
        if (m_closed) {
            return;
        }
        m_feed->beginDrain();
        while (!m_closed && m_socket->bytesToWrite() < SEND_BUFFER_LIMIT) {
            const QList<StreamItem> items = m_feed->take(8);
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
        // 바로 소켓에 쓴다 (이유는 LiveChannel 의 drain 참고).
        if (!m_closed && m_socket->bytesToWrite() > 0) {
            m_socket->flush();
        }
    }

    void send(const StreamItem& item) {
        switch (item.type) {
        case StreamItem::Type::Tracks:
            m_socket->sendTextMessage(toText(MediaFrame::infoMessage(item.tracks)));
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
        case StreamItem::Type::Gap:
            m_socket->sendTextMessage(toText(QJsonObject{
                {"type", "gap"}, {"from", isoTime(item.gapFromMs)}, {"to", isoTime(item.gapToMs)},
            }));
            break;
        case StreamItem::Type::End:
            m_socket->sendTextMessage(toText(QJsonObject{{"type", "end"}}));
            break;
        case StreamItem::Type::State:
            break;   // 라이브 전용
        case StreamItem::Type::Closed: {
            PlaybackChannel* channel = m_channel;
            QWebSocket* socket = releaseSocket();
            socket->sendTextMessage(toText(QJsonObject{
                {"type", "error"}, {"code", "playback_failed"}, {"message", item.error},
            }));
            closeGracefully(socket, QWebSocketProtocol::CloseCodeNormal, "playback failed");
            channel->remove(this);
            break;
        }
        }
    }

    void onControl(const QString& message) {
        const QJsonObject json = QJsonDocument::fromJson(message.toUtf8()).object();
        const QString type = json.value("type").toString();
        if (type == "seek") {
            const QDateTime time = ApiJson::parseTime(json.value("time").toString());
            if (time.isValid()) {
                m_feed->seek(time.toMSecsSinceEpoch());
            }
        } else if (type == "speed") {
            const double value = json.value("value").toDouble();
            if (value >= 0.1 && value <= 32.0) {
                m_feed->setSpeed(value);
            }
        } else if (type == "pause") {
            m_feed->pause();
        } else if (type == "resume") {
            m_feed->resume();
        } else if (type == "step") {
            m_feed->step();
        }
        // 모르는 메시지는 무시한다.
    }

    static constexpr int SEQUENCE_TRACKS = 8;

    PlaybackChannel* m_channel;
    QWebSocket* m_socket;
    PlaybackFeed* m_feed;
    QString m_label;
    QString m_token;
    quint32 m_sequence[SEQUENCE_TRACKS] = {};
    bool m_closed = false;
};

PlaybackChannel::PlaybackChannel(QObject* parent)
    : QObject(parent)
{
}

PlaybackChannel::~PlaybackChannel() {
    closeAll();
}

void PlaybackChannel::closeGracefully(QWebSocket* socket, QWebSocketProtocol::CloseCode code, const QString& reason) {
    connect(socket, &QWebSocket::disconnected, socket, &QObject::deleteLater);
    QTimer::singleShot(CLOSE_TIMEOUT_MS, socket, [socket]() { socket->abort(); });
    socket->close(code, reason);
}

void PlaybackChannel::addClient(std::unique_ptr<QWebSocket> socket, PlaybackFeed* feed, const QString& label, const QString& token) {
    m_connections.append(new Connection(this, socket.release(), feed, label, token));
    qInfo().noquote() << QString("Playback channel: client started %1 (%2 playback(s))").arg(label).arg(m_connections.size());
}

void PlaybackChannel::remove(Connection* connection) {
    if (!m_connections.removeOne(connection)) {
        return;
    }
    qInfo().noquote() << QString("Playback channel: client ended %1 (%2 playback(s))").arg(connection->label()).arg(m_connections.size());
    connection->deleteLater();
}

void PlaybackChannel::closeSession(const QString& token) {
    const QList<Connection*> connections = m_connections;
    for (Connection* connection : connections) {
        if (connection->token() == token) {
            QWebSocket* socket = connection->releaseSocket();
            remove(connection);
            closeGracefully(socket, QWebSocketProtocol::CloseCodePolicyViolated, "session expired");
        }
    }
}

void PlaybackChannel::closeAll() {
    const QList<Connection*> connections = m_connections;
    for (Connection* connection : connections) {
        QWebSocket* socket = connection->releaseSocket();
        remove(connection);
        closeGracefully(socket, QWebSocketProtocol::CloseCodeGoingAway, "engine stopping");
    }
}
