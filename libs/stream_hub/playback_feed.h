#ifndef PLAYBACK_FEED_H
#define PLAYBACK_FEED_H

#include <QList>
#include <QObject>
#include <QString>
#include <functional>
#include "stream_hub.h"

// 녹화 재생 하나를 API 쪽(PlaybackChannel)에서 다루는 창구. 구현은 libs/playback 의 PlaybackSession 이다.
// API 라이브러리가 FFmpeg 과 녹화 파일을 모르도록 인터페이스만 여기에 둔다.
//
// 라이브(StreamSubscription)와 달리 **버리지 않는다.** 받는 쪽이 take 로 꺼내 가지 않으면 구현은
// 대기열이 찬 곳에서 읽기를 멈추고 기다린다. 재생은 한 프레임도 빠지면 안 되고, 급할 것도 없기 때문이다.
//
// 모든 함수는 API 스레드(메인)에서 부른다. wake 는 구현의 작업 스레드에서 불리므로 그 안에서는
// 메인 스레드로 넘기는 일(queued 호출)만 해야 한다.
class PlaybackFeed : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    // 읽기를 시작한다. 그 전에 setWake 를 불러 두어야 한다.
    virtual void begin() = 0;
    // 작업 스레드를 멈추고 기다린다. 돌아온 뒤에는 wake 가 불리지 않는다.
    virtual void end() = 0;

    virtual void setWake(std::function<void()> wake) = 0;
    // 꺼내기 시작할 때 부른다. 이 뒤에 들어오는 항목은 wake 를 다시 부른다.
    virtual void beginDrain() = 0;
    // 항목 종류: Tracks, Packet, Gap, End, Closed(오류. error 에 사유).
    virtual QList<StreamItem> take(int maxItems) = 0;

    // --- 제어 (doc/engine-architecture.md 6.6절 ④) ---
    virtual void seek(qint64 wallClockMs) = 0;
    virtual void setSpeed(double speed) = 0;
    virtual void pause() = 0;
    virtual void resume() = 0;
    // 멈춘 상태에서 다음 영상 프레임 하나.
    virtual void step() = 0;
};

#endif // PLAYBACK_FEED_H
