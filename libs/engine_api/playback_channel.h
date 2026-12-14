#ifndef PLAYBACK_CHANNEL_H
#define PLAYBACK_CHANNEL_H

#include <QList>
#include <QObject>
#include <QString>
#include <QWebSocket>
#include <memory>

class PlaybackFeed;

// 재생 미디어 채널: /api/v1/ws/playback/{cameraId}?start=<시각>&speed=1 (doc/engine-architecture.md 6.6절).
// 연결 하나가 재생 하나다. PlaybackFeed 가 내놓는 것을 라이브와 같은 형식으로 보낸다:
//   트랙 구성 → {"type":"info", ...}      패킷 → 바이너리 프레임
//   빈 구간   → {"type":"gap","from","to"}  더 없음 → {"type":"end"}   오류 → {"type":"error", ...} 뒤 닫음
// 클라이언트가 보내는 제어: {"type":"seek","time":"...Z"}, {"type":"speed","value":2},
//   {"type":"pause"}, {"type":"resume"}, {"type":"step"}.
//
// 라이브와 달리 프레임을 버리지 않는다. 소켓의 송신 버퍼가 SEND_BUFFER_LIMIT 를 넘으면 꺼내기를 멈추고,
// 그러면 재생 세션이 읽기를 멈추고 기다린다. 메인 스레드에서만 쓴다.
class PlaybackChannel : public QObject {
    Q_OBJECT

public:
    static constexpr qint64 SEND_BUFFER_LIMIT = 512 * 1024;
    static constexpr int CLOSE_TIMEOUT_MS = 3 * 1000;

    explicit PlaybackChannel(QObject* parent = nullptr);
    ~PlaybackChannel();

    // 연결과 재생 세션을 넘겨받아 보내기 시작한다. 둘의 수명은 이 객체가 관리한다.
    void addClient(std::unique_ptr<QWebSocket> socket, PlaybackFeed* feed, const QString& label, const QString& token);

    void closeSession(const QString& token);
    void closeAll();

    int clientCount() const { return m_connections.size(); }

private:
    class Connection;
    friend class Connection;

    void remove(Connection* connection);
    static void closeGracefully(QWebSocket* socket, QWebSocketProtocol::CloseCode code, const QString& reason);

    QList<Connection*> m_connections;
};

#endif // PLAYBACK_CHANNEL_H
