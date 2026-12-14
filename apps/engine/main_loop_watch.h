#ifndef MAIN_LOOP_WATCH_H
#define MAIN_LOOP_WATCH_H

#include <QElapsedTimer>
#include <QtGlobal>
#include <atomic>
#include <thread>

// 엔진 메인 스레드 감시.
// API 처리, 라이브·재생 전송, DB 쓰기가 모두 메인 스레드의 이벤트 루프에서 돈다. 한 가지가 오래 걸리면 그동안
// 영상 전송이 멈춘다. 감시 스레드가 0.1초마다 메인 루프에 일을 하나 부치고, 그것이 실행될 때까지 걸린 시간을 잰다.
// (QTimer 로 재면 안 된다: Windows 에서는 소켓 이벤트가 이어지는 동안 타이머가 밀려 실제보다 크게 나온다.)
//
// 기준(기본 500 ms, 환경 변수 VMS_MAIN_LOOP_WARN_MS)을 넘으면 경고를 남기고, Windows 에서는 기다리는 동안
// 메인 스레드가 어디에 있었는지(모듈 + 오프셋의 호출 스택)를 함께 남긴다. vms_engine.exe 의 주소는
//   addr2line -f -C -e vms_engine.exe <오프셋 + 0x140000000>
// 으로 함수 이름을 찾는다.
class MainLoopWatch {
public:
    MainLoopWatch();    // 메인 스레드에서, QCoreApplication 을 만든 뒤에
    ~MainLoopWatch();   // 이벤트 루프가 끝난 뒤에 (감시 스레드를 멈추고 기다린다)

    // 시작한 뒤 가장 길었던 지연(ms). 메인 스레드에서 읽는다.
    qint64 maxLagMs() const { return m_maxLagMs; }

private:
    void run();
    void answered(qint64 postedAt);
    qint64 mainThreadCpuMs() const;   // 메인 스레드가 지금까지 쓴 CPU 시간. 알 수 없으면 -1

    static constexpr int TICK_MS = 100;
    static constexpr int MAX_FRAMES = 24;

    QElapsedTimer m_clock;
    int m_warnMs = 500;
    qint64 m_maxLagMs = 0;                 // 메인 스레드만
    std::atomic<bool> m_stop{false};
    std::atomic<bool> m_waiting{false};
    // 감시 스레드가 뜬 스택. m_waiting 이 true 인 동안 감시 스레드가 쓰고, 메인 스레드는 answered 에서 읽는다.
    std::atomic<int> m_frameCount{0};
    std::atomic<qint64> m_cpuAtPost{-1};
    std::atomic<qint64> m_watchLateMs{0};   // 기다리는 동안 감시 스레드 자신이 가장 늦게 깨어난 정도
    quint64 m_frames[MAX_FRAMES] = {};
    void* m_mainThread = nullptr;
    std::thread m_thread;
};

#endif // MAIN_LOOP_WATCH_H
