#ifndef LIVE_CHANNEL_H
#define LIVE_CHANNEL_H

#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QWebSocket>
#include <memory>

class StreamHub;

// 라이브 미디어 채널: /api/v1/ws/live/{cameraId}?stream=main|sub (doc/engine-architecture.md 6.6절).
// 연결 하나가 스트림 하나다. StreamHub 에 구독을 걸고, 대기열에서 꺼낸 것을
//   트랙 구성 → 텍스트 {"type":"info", ...}
//   접속 상태 → 텍스트 {"type":"stream.state", ...}
//   패킷      → 바이너리 (24바이트 헤더 + 압축 프레임, MediaFrame::encode)
// 로 보낸다. 연결을 닫는 것이 곧 구독 해제다.
//
// 느린 클라이언트: 소켓의 송신 버퍼가 SEND_BUFFER_LIMIT 를 넘으면 더 꺼내지 않는다. 그러면 허브 쪽 대기열이
// 차고, 허브가 쌓인 패킷을 버린 뒤 다음 키프레임부터 다시 넣는다. 카메라 세션(녹화)은 이 과정에서 기다리지 않는다.
// STALL_TIMEOUT_MS 동안 송신 버퍼가 전혀 줄지 않는 연결은 끊는다.
//
// 메인 스레드에서 보낸다. 16채널 녹화 + 시청 연결 48개에서 메인 스레드가 코어 하나의 15% 정도라
// 전송 스레드는 만들지 않았다(측정: doc/engine-architecture.md 11절 3‑3). 옮기려면 QWebSocket 안의
// QTcpSocket 이 QWebSocket 의 자식이 아니라서 moveToThread 로 함께 따라오지 않는다는 점을 먼저 풀어야 한다.
// 꺼낸 것을 보낸 뒤에는 flush 로 바로 소켓에 쓴다(이유는 drain 의 주석).
class LiveChannel : public QObject {
    Q_OBJECT

public:
    static constexpr qint64 SEND_BUFFER_LIMIT = 512 * 1024;
    static constexpr int STALL_TIMEOUT_MS = 30 * 1000;
    static constexpr int CLOSE_TIMEOUT_MS = 3 * 1000;

    explicit LiveChannel(StreamHub* hub, QObject* parent = nullptr);
    ~LiveChannel();

    // 인증을 통과한 연결을 넘겨받아 hubKey 스트림을 보내기 시작한다. 스트림이 없으면 오류를 보내고 닫는다.
    void addClient(std::unique_ptr<QWebSocket> socket, const QString& hubKey, const QString& token);
    // {"type":"error", code, message} 를 보내고 닫는다. 받아들일 수 없는 연결에 쓴다.
    static void reject(std::unique_ptr<QWebSocket> socket, const QString& code, const QString& message);

    void closeSession(const QString& token);
    void closeAll();

    int clientCount() const { return m_connections.size(); }

private:
    class Connection;
    friend class Connection;

    void remove(Connection* connection);
    static void closeGracefully(QWebSocket* socket, QWebSocketProtocol::CloseCode code, const QString& reason);
    static QString errorMessage(const QString& code, const QString& message);

    StreamHub* m_hub;
    QList<Connection*> m_connections;
    QTimer m_stallTimer;
};

#endif // LIVE_CHANNEL_H
