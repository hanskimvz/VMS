#ifndef MEDIA_STREAM_H
#define MEDIA_STREAM_H

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QObject>
#include <QString>
#include <QWebSocket>
#include "media_frame.h"

class EngineClient;

// 엔진의 미디어 채널 연결 하나 (doc/engine-architecture.md 6.6절). 스트림 하나에 객체 하나를 쓴다.
//
//   MediaStream stream(&client);
//   connect(&stream, &MediaStream::infoReceived, ...);    // 트랙 구성. 디코더를 (다시) 만든다
//   connect(&stream, &MediaStream::frameReceived, ...);   // 압축 프레임 하나
//   stream.openLive(cameraId);
//
// 받은 것을 풀어서 넘기기만 한다. 디코드는 받는 쪽의 일이다(이 라이브러리는 FFmpeg 을 쓰지 않는다).
// 끊겨도 스스로 다시 붙지 않는다. closed() 를 받은 쪽이 다시 openLive 를 부른다.
// EngineClient 가 엔진에 붙어 있어야(토큰이 있어야) 열 수 있다.
class MediaStream : public QObject {
    Q_OBJECT

public:
    explicit MediaStream(EngineClient* client, QObject* parent = nullptr);
    ~MediaStream();

    // 이미 열려 있으면 닫고 새로 연다.
    void openLive(const QString& cameraId, bool subStream = false);
    // 녹화 재생. start(그 시각)부터 speed 배속으로 보내 달라고 한다. 운영자 이상.
    void openPlayback(const QString& cameraId, const QDateTime& start, double speed = 1.0);

    // --- 재생 제어 (재생으로 열었을 때만 뜻이 있다) ---
    void seek(const QDateTime& time);
    void setSpeed(double speed);   // 0.25 ~ 16. 4 이상은 키프레임만 온다
    void pause();
    void resume();
    void step();                   // 멈춘 상태에서 다음 프레임 하나

    void close();
    bool isOpen() const { return m_socket != nullptr; }

signals:
    void opened();
    void infoReceived(const QList<MediaTrackInfo>& tracks);
    void frameReceived(const MediaFrameHeader& header, const QByteArray& payload);
    // state: "connecting" | "streaming" | "reconnecting" (엔진과 카메라 사이의 상태)
    void stateChanged(const QString& state, const QString& error);
    // 재생: 녹화가 없는 구간 [from, to) 을 건너뛰었다.
    void gapReceived(const QDateTime& from, const QDateTime& to);
    // 재생: 더 재생할 녹화가 없다. seek 하면 다시 이어진다.
    void endReceived();
    // 엔진이 error 메시지를 보냈거나 연결하지 못했다. 이어서 closed() 가 온다.
    void failed(const QString& code, const QString& message);
    // 연결이 끝났다 (close() 를 직접 부른 경우는 오지 않는다).
    void closed();

private:
    void onTextMessage(const QString& message);
    void onBinaryMessage(const QByteArray& message);
    void finish();
    void open(const QUrl& url);
    void sendControl(const QJsonObject& message);

    EngineClient* m_client;
    QWebSocket* m_socket = nullptr;
};

#endif // MEDIA_STREAM_H
