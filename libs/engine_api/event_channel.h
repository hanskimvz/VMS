#ifndef EVENT_CHANNEL_H
#define EVENT_CHANNEL_H

#include <QElapsedTimer>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QWebSocket>
#include <memory>
#include "user_account.h"

// 이벤트 채널: 엔진에서 생긴 일을 접속한 클라이언트에 WebSocket 텍스트 메시지(JSON)로 알린다
// (doc/engine-architecture.md 6.5절).
//
//   서버 → 클라이언트   { "type": "camera.status", "time": "...Z", "data": { ... } }
//   클라이언트 → 서버   { "type": "subscribe", "topics": ["camera.*", "system.alert"] }   (선택)
//
// 놓친 이벤트를 다시 보내 주지 않는다. 클라이언트는 다시 붙은 뒤 REST 로 전체 상태를 새로 받는다.
// 메인 스레드에서만 쓴다.
class EventChannel : public QObject {
    Q_OBJECT

public:
    static constexpr int PING_INTERVAL_MS = 15 * 1000;
    static constexpr int PONG_TIMEOUT_MS = 45 * 1000;
    static constexpr int CLOSE_TIMEOUT_MS = 3 * 1000;

    explicit EventChannel(QObject* parent = nullptr);
    ~EventChannel();

    // 인증을 통과한 연결을 넘겨받는다. 이후 소켓의 수명은 이 객체가 관리한다.
    void addClient(std::unique_ptr<QWebSocket> socket, const UserAccount& user, const QString& token);

    // minimumRole 이상의 권한을 가진 클라이언트에게 보낸다 (Viewer 면 로그인한 모두).
    void publish(const QString& type, const QJsonObject& data, UserRole minimumRole = UserRole::Viewer);
    // 관리자와 그 밖의 사용자에게 서로 다른 내용을 보낸다 (카메라 접속 정보처럼 관리자만 볼 필드가 있을 때).
    void publish(const QString& type, const QJsonObject& administratorData, const QJsonObject& otherData);

    // 이 토큰으로 붙은 연결에 session.expired 를 보내고 끊는다.
    void closeSession(const QString& token);
    void closeAll();

    int clientCount() const { return m_clients.size(); }

private slots:
    void onTextMessage(const QString& message);
    void onDisconnected();
    void onPong();
    void onPingTimer();

private:
    struct Client {
        QWebSocket* socket = nullptr;
        UserAccount user;
        QString token;
        QStringList topics;        // 비어 있으면 전부. "camera.*" 는 앞부분 일치
        QElapsedTimer lastPong;
    };

    static QString encode(const QString& type, const QJsonObject& data);
    static bool wants(const Client& client, const QString& type);
    Client* find(QObject* socket);
    // 목록에서 빼고 이 객체와의 연결을 끊는다. 소켓을 지우는 것은 부르는 쪽이 한다. 목록에 있었으면 true.
    bool release(QWebSocket* socket);
    static void closeGracefully(QWebSocket* socket, QWebSocketProtocol::CloseCode code, const QString& reason);

    QList<Client> m_clients;
    QTimer m_pingTimer;
};

#endif // EVENT_CHANNEL_H
