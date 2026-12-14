#ifndef STREAM_MANAGER_H
#define STREAM_MANAGER_H

#include <QObject>
#include <QHash>
#include <QString>

class CameraDirectory;
class EngineClient;
class MediaStream;
class StreamReceiver;

// 카메라별 라이브 세션(StreamReceiver)을 맡는다.
// 영상은 카메라에 직접 붙지 않고 엔진의 중계(/ws/live)로 받는다: 카메라의 주소와 계정은 여기서 쓰지 않는다.
// startStream 은 곧바로 true 를 돌려주고, 접속은 그 뒤에 이루어진다. 끊기면 스스로 다시 붙고
// (RELAY_RETRY_MS 간격), 안 되는 사유는 streamError 로 알린다. 스트림 상태(Online/Offline)는 엔진이
// 확인해서 카메라 목록으로 알려 주므로 여기서는 기록하지 않는다.
// cameras 와 engine 은 이 객체보다 오래 살아야 한다.
class StreamManager : public QObject {
    Q_OBJECT

public:
    StreamManager(CameraDirectory* cameras, EngineClient* engine, QObject* parent = nullptr);
    ~StreamManager();

    static constexpr int RELAY_RETRY_MS = 2000;

    // 라이브 세션 하나의 상태. 화면 칸에 "접속 중" 같은 글을 보여 주는 데 쓴다.
    enum class LiveState {
        Connecting,          // 엔진에 스트림을 요청했고 첫 그림을 기다린다
        Streaming,           // 그림이 오고 있다
        CameraReconnecting,  // 엔진이 카메라와 끊겨 다시 붙는 중이다 (detail: 엔진이 알려 준 사유)
        EngineOffline,       // 엔진에 닿지 않는다. 스스로 다시 시도한다
        Failed,              // 엔진이 거절했다 (detail: 사유). 스스로 다시 시도한다
    };
    // 세션이 없으면 Connecting.
    LiveState streamState(const QString& id) const { return m_states.value(id).state; }
    QString streamStateDetail(const QString& id) const { return m_states.value(id).detail; }

    bool startStream(const QString& id, bool useSubStream = false);
    bool stopStream(const QString& id);
    bool restartStream(const QString& id, bool useSubStream);

    StreamReceiver* getStreamReceiver(const QString& id) const;
    bool isUsingSubStream(const QString& id) const;

signals:
    void streamStarted(const QString& id);
    void streamStopped(const QString& id);
    void streamError(const QString& id, const QString& message);
    // 세션의 상태가 바뀌었다 (startStream 직후의 Connecting 포함).
    void streamStateChanged(const QString& id, StreamManager::LiveState state, const QString& detail);

private:
    CameraDirectory* m_cameras;
    EngineClient* m_engine;
    QHash<QString, StreamReceiver*> m_streamReceivers;
    QHash<QString, bool> m_useSubStream;
    struct StateInfo {
        LiveState state = LiveState::Connecting;
        QString detail;
    };
    void setState(const QString& id, LiveState state, const QString& detail = QString());
    QHash<QString, StateInfo> m_states;
    QHash<QString, MediaStream*> m_relayStreams;   // 카메라별 미디어 채널. 리시버의 자식이다
};

#endif // STREAM_MANAGER_H
