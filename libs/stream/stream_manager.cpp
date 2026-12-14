#include "stream_manager.h"
#include "camera_directory.h"
#include "stream_receiver.h"
#include "engine_client.h"
#include "media_stream.h"
#include <QDebug>
#include <QTimer>

StreamManager::StreamManager(CameraDirectory* cameras, EngineClient* engine, QObject* parent)
    : QObject(parent)
    , m_cameras(cameras)
    , m_engine(engine)
{
    // 삭제된 카메라의 세션은 닫는다.
    connect(m_cameras, &CameraDirectory::cameraRemoved, this, &StreamManager::stopStream);
}

StreamManager::~StreamManager() {
    for (auto it = m_streamReceivers.begin(); it != m_streamReceivers.end(); ++it) {
        if (it.value()) {
            it.value()->stop();
            delete it.value();
        }
    }
    m_streamReceivers.clear();
}

void StreamManager::setState(const QString& id, LiveState state, const QString& detail) {
    if (!m_streamReceivers.contains(id)) {
        return;   // 이미 멈춘 세션의 늦은 알림
    }
    StateInfo& info = m_states[id];
    if (info.state == state && info.detail == detail) {
        return;
    }
    info.state = state;
    info.detail = detail;
    emit streamStateChanged(id, state, detail);
}

// 엔진의 중계를 받아 디코드만 한다.
bool StreamManager::startStream(const QString& id, bool useSubStream) {
    if (!m_cameras->contains(id)) {
        return false;
    }

    if (m_streamReceivers.contains(id)) {
        if (m_useSubStream.value(id, false) == useSubStream) {
            return true;
        }
        stopStream(id);
    }

    auto* receiver = new StreamReceiver();
    receiver->openRelay();

    // 미디어 채널(WebSocket)은 메인 스레드에서 받고, 받은 것을 리시버의 대기열에 넣는다. 디코드는 리시버의 스레드가 한다.
    // 리시버의 자식으로 두어 리시버와 함께 지워지게 한다.
    auto* media = new MediaStream(m_engine, receiver);
    connect(media, &MediaStream::infoReceived, receiver,
            [receiver](const QList<MediaTrackInfo>& tracks) { receiver->setRelayTracks(tracks); });
    connect(media, &MediaStream::frameReceived, receiver,
            [receiver](const MediaFrameHeader& header, const QByteArray& payload) { receiver->pushRelayFrame(header, payload); });
    // 실시간 그림이 오면 Streaming 이다. 엔진이 보관해 둔 GOP(CatchUp)는 카메라가 끊겨 있어도 오므로 세지 않는다.
    connect(media, &MediaStream::frameReceived, this, [this, id](const MediaFrameHeader& header, const QByteArray&) {
        if (!header.isCatchUp() && m_states.value(id).state != LiveState::Streaming) {
            setState(id, LiveState::Streaming);
        }
    });
    connect(media, &MediaStream::stateChanged, this, [this, id](const QString& state, const QString& error) {
        if (state == "reconnecting") {
            // 칸에 상태로 보여 준다. 엔진이 다시 시도할 때마다 오므로 streamError(상태 표시줄)로는 알리지 않는다.
            setState(id, LiveState::CameraReconnecting, error);
        } else if (state == "connecting" && m_states.value(id).state != LiveState::CameraReconnecting) {
            // 닿지 않는 카메라는 엔진이 시도할 때마다 connecting → reconnecting 을 되풀이한다. 글이 깜박이지 않게 둔다.
            setState(id, LiveState::Connecting);
        }
        // "streaming" 은 첫 실시간 그림이 왔을 때 바꾼다 (위).
    });
    connect(media, &MediaStream::failed, this, [this, id](const QString& code, const QString& message) {
        if (code == "not_connected" || code == "network_error") {
            setState(id, LiveState::EngineOffline);
        } else {
            setState(id, LiveState::Failed, message);
        }
        // 엔진과 끊겨 있는 동안의 재시도 실패는 알리지 않는다. 상태 표시줄에 엔진 연결 상태가 따로 있다.
        if (code != "not_connected" && code != "network_error") {
            emit streamError(id, message);
        }
    });
    // 끊기면(엔진 재시작, 카메라 세션 재생성, 일시적인 거절) 잠시 뒤 다시 붙는다. 리시버가 지워지면 타이머도 사라진다.
    connect(media, &MediaStream::closed, this, [this, id]() {
        // 잘 나오다 끊겼으면 다시 붙는 동안 "접속 중". 실패 사유가 이미 있으면 그대로 둔다.
        if (m_states.value(id).state == LiveState::Streaming) {
            setState(id, LiveState::Connecting);
        }
    });
    connect(media, &MediaStream::closed, media, [media, id, useSubStream]() {
        QTimer::singleShot(RELAY_RETRY_MS, media, [media, id, useSubStream]() {
            if (!media->isOpen()) {
                media->openLive(id, useSubStream);
            }
        });
    });
    connect(receiver, &StreamReceiver::error, this,
            [this, id](const QString& message) { emit streamError(id, message); });

    qDebug() << "Starting relayed stream for" << id << (useSubStream ? "sub-stream" : "main-stream");
    receiver->start();
    media->openLive(id, useSubStream);

    m_streamReceivers[id] = receiver;
    m_relayStreams[id] = media;
    m_useSubStream[id] = useSubStream;
    m_states[id] = StateInfo{};
    emit streamStarted(id);
    emit streamStateChanged(id, LiveState::Connecting, QString());
    return true;
}

bool StreamManager::restartStream(const QString& id, bool useSubStream) {
    if (!m_cameras->contains(id)) {
        return false;
    }

    if (!m_streamReceivers.contains(id)) {
        return startStream(id, useSubStream);
    }

    if (m_useSubStream.value(id, false) == useSubStream) {
        return true;
    }

    stopStream(id);
    return startStream(id, useSubStream);
}

StreamReceiver* StreamManager::getStreamReceiver(const QString& id) const {
    return m_streamReceivers.value(id, nullptr);
}

bool StreamManager::isUsingSubStream(const QString& id) const {
    return m_useSubStream.value(id, false);
}

bool StreamManager::stopStream(const QString& id) {
    if (!m_streamReceivers.contains(id)) {
        return false;
    }

    StreamReceiver* receiver = m_streamReceivers.take(id);
    m_useSubStream.remove(id);
    m_states.remove(id);
    if (MediaStream* media = m_relayStreams.take(id)) {
        media->close();   // 엔진 쪽 구독도 여기서 끝난다. 객체는 리시버와 함께 지워진다.
    }

    if (receiver) {
        receiver->stop();
        // VideoWidget 등이 아직 포인터를 들고 있을 수 있으므로 이벤트 루프에서 지운다.
        // 참조하는 쪽은 QPointer 를 쓰고, streamStopped 로 정리 기회를 받는다.
        receiver->deleteLater();
    }

    // 라이브 뷰를 닫는 것은 카메라가 사라진 것이 아니다. 스트림 상태(Online/Offline)는 건드리지 않는다.
    emit streamStopped(id);

    return true;
}
