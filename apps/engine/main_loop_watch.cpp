#include "main_loop_watch.h"

#include <QCoreApplication>
#include <QDebug>
#include <QFileInfo>
#include <QStringList>

#include <chrono>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

MainLoopWatch::MainLoopWatch() {
    const int fromEnv = qEnvironmentVariableIntValue("VMS_MAIN_LOOP_WARN_MS");
    if (fromEnv > 0) {
        m_warnMs = qMax(20, fromEnv);
    }
#ifdef Q_OS_WIN
    HANDLE thread = nullptr;
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &thread,
                    THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0);
    m_mainThread = thread;
#endif
    m_clock.start();
    m_thread = std::thread([this]() { run(); });
}

MainLoopWatch::~MainLoopWatch() {
    m_stop.store(true);
    m_thread.join();
#ifdef Q_OS_WIN
    if (m_mainThread) {
        CloseHandle(static_cast<HANDLE>(m_mainThread));
    }
#endif
}

qint64 MainLoopWatch::mainThreadCpuMs() const {
#ifdef Q_OS_WIN
    FILETIME created, exited, kernel, user;
    if (m_mainThread && GetThreadTimes(static_cast<HANDLE>(m_mainThread), &created, &exited, &kernel, &user)) {
        const quint64 k = (quint64(kernel.dwHighDateTime) << 32) | kernel.dwLowDateTime;
        const quint64 u = (quint64(user.dwHighDateTime) << 32) | user.dwLowDateTime;
        return qint64((k + u) / 10000);
    }
#endif
    return -1;
}

void MainLoopWatch::run() {
    qint64 postedAt = 0;
    bool sampled = false;
    qint64 lastTick = m_clock.elapsed();
    while (!m_stop.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(TICK_MS));
        // 감시 스레드 자신이 늦게 깨어났으면(시스템이 바쁘거나 프로세스가 멈춰 있었다) 메인 루프 탓이 아니다.
        const qint64 now = m_clock.elapsed();
        const qint64 late = now - lastTick - TICK_MS;
        lastTick = now;
        if (late > m_watchLateMs.load()) {
            m_watchLateMs.store(late);
        }
        if (m_waiting.load()) {
#ifdef Q_OS_WIN
            // 부친 일이 아직 실행되지 않았다. 기준의 절반을 넘겼으면 메인 스레드가 어디 있는지 한 번 떠 둔다.
            if (!sampled && m_mainThread && m_clock.elapsed() - postedAt >= m_warnMs / 2) {
                sampled = true;
                HANDLE thread = static_cast<HANDLE>(m_mainThread);
                quint64 frames[MAX_FRAMES];
                int count = 0;
                // 멈춰 둔 동안에는 메모리 할당이나 로그처럼 잠금을 잡는 일을 하지 않는다(메인 스레드가 쥐고 있을 수 있다).
                if (SuspendThread(thread) != DWORD(-1)) {
                    CONTEXT context{};
                    context.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
                    if (GetThreadContext(thread, &context)) {
                        while (count < MAX_FRAMES && context.Rip != 0) {
                            frames[count++] = context.Rip;
                            DWORD64 imageBase = 0;
                            PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &imageBase, nullptr);
                            if (!function) {
                                // 잎 함수: 되돌아갈 주소가 스택 꼭대기에 있다
                                if (IsBadReadPtr(reinterpret_cast<void*>(context.Rsp), sizeof(DWORD64))) {
                                    break;
                                }
                                context.Rip = *reinterpret_cast<DWORD64*>(context.Rsp);
                                context.Rsp += sizeof(DWORD64);
                            } else {
                                PVOID handlerData = nullptr;
                                DWORD64 establisherFrame = 0;
                                RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, context.Rip, function, &context,
                                                 &handlerData, &establisherFrame, nullptr);
                            }
                        }
                    }
                    ResumeThread(thread);
                }
                for (int i = 0; i < count; ++i) {
                    m_frames[i] = frames[i];
                }
                m_frameCount.store(count);
            }
#endif
            continue;
        }
        sampled = false;
        m_frameCount.store(0);
        m_watchLateMs.store(0);
        m_cpuAtPost.store(mainThreadCpuMs());
        postedAt = m_clock.elapsed();
        m_waiting.store(true);
        QMetaObject::invokeMethod(QCoreApplication::instance(), [this, postedAt]() { answered(postedAt); },
                                  Qt::QueuedConnection);
    }
}

void MainLoopWatch::answered(qint64 postedAt) {
    const qint64 lag = m_clock.elapsed() - postedAt;
    if (lag > m_maxLagMs) {
        m_maxLagMs = lag;
    }
    if (lag >= m_warnMs) {
        QStringList where;
#ifdef Q_OS_WIN
        const int count = m_frameCount.load();
        for (int i = 0; i < count; ++i) {
            HMODULE module = nullptr;
            wchar_t path[MAX_PATH] = {};
            if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   reinterpret_cast<LPCWSTR>(m_frames[i]), &module) && module
                && GetModuleFileNameW(module, path, MAX_PATH) > 0) {
                where << QString("%1+0x%2").arg(QFileInfo(QString::fromWCharArray(path)).fileName())
                                           .arg(m_frames[i] - reinterpret_cast<quint64>(module), 0, 16);
            } else {
                where << QString("0x%1").arg(m_frames[i], 0, 16);
            }
        }
#endif
        qWarning().noquote() << QString("Main loop did not respond for %1 ms (live video and API answers waited; main thread used %4 ms of CPU meanwhile; watch thread late by %3 ms)%2")
                                    .arg(lag)
                                    .arg(where.isEmpty() ? QString() : " at " + where.join(" < "))
                                    .arg(m_watchLateMs.load())
                                    .arg(m_cpuAtPost.load() < 0 ? -1 : mainThreadCpuMs() - m_cpuAtPost.load());
    }
    m_waiting.store(false);
}
