#include "engine_service.h"

#include <QCoreApplication>
#include <QDir>

#include <cstdio>
#include <string>
#include <thread>

#include <windows.h>

namespace {

std::wstring g_name;
std::function<void()> g_onStop;
SERVICE_STATUS_HANDLE g_statusHandle = nullptr;
HANDLE g_startedEvent = nullptr;    // ServiceMain 이 SCM 에 등록을 마쳤다
HANDLE g_finishedEvent = nullptr;   // 엔진이 정리를 마쳤다. ServiceMain 이 "중지됨"을 알리고 돌아간다
std::thread g_dispatcherThread;
DWORD g_exitCode = 0;
DWORD g_checkPoint = 1;

void setStatus(DWORD state, DWORD waitHintMs = 0, DWORD exitCode = NO_ERROR) {
    if (!g_statusHandle) {
        return;
    }
    SERVICE_STATUS status{};
    status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    status.dwCurrentState = state;
    status.dwWin32ExitCode = exitCode;
    status.dwWaitHint = waitHintMs;
    if (state == SERVICE_RUNNING) {
        status.dwControlsAccepted = SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN;
    }
    if (state == SERVICE_START_PENDING || state == SERVICE_STOP_PENDING) {
        status.dwCheckPoint = g_checkPoint++;
    }
    SetServiceStatus(g_statusHandle, &status);
}

DWORD WINAPI controlHandler(DWORD control, DWORD, LPVOID, LPVOID) {
    switch (control) {
    case SERVICE_CONTROL_STOP:
    case SERVICE_CONTROL_SHUTDOWN:
        // 녹화 세션이 세그먼트를 닫고 끝날 시간을 달라고 한다.
        setStatus(SERVICE_STOP_PENDING, 30000);
        if (g_onStop) {
            g_onStop();
        }
        return NO_ERROR;
    case SERVICE_CONTROL_INTERROGATE:
        return NO_ERROR;
    default:
        return ERROR_CALL_NOT_IMPLEMENTED;
    }
}

// SCM 의 디스패처 스레드에서 불린다. 엔진 자체는 main 스레드에서 돈다(Qt 의 이벤트 루프는 거기 있어야 한다).
// 여기서는 등록만 하고 엔진이 끝나기를 기다린다.
void WINAPI serviceMain(DWORD, LPWSTR*) {
    g_statusHandle = RegisterServiceCtrlHandlerExW(g_name.c_str(), controlHandler, nullptr);
    setStatus(SERVICE_START_PENDING, 30000);
    SetEvent(g_startedEvent);
    WaitForSingleObject(g_finishedEvent, INFINITE);
    setStatus(SERVICE_STOPPED, 0, g_exitCode);
}

std::wstring quoted(const QString& text) {
    // 서비스 명령줄은 CreateProcess 가 해석한다. 공백이나 따옴표가 있으면 감싼다.
    if (!text.isEmpty() && !text.contains(' ') && !text.contains('\t') && !text.contains('"')) {
        return text.toStdWString();
    }
    QString escaped = text;
    escaped.replace('"', "\\\"");
    return QString("\"%1\"").arg(escaped).toStdWString();
}

QString lastErrorText(DWORD error) {
    wchar_t* buffer = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, error, MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US),
                   reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    QString text = buffer ? QString::fromWCharArray(buffer).trimmed() : QString();
    if (buffer) {
        LocalFree(buffer);
    }
    return QString("%1 (error %2)").arg(text.isEmpty() ? QStringLiteral("Unknown error") : text).arg(error);
}

int fail(const char* what, DWORD error) {
    std::fprintf(stderr, "%s: %s\n", what, qPrintable(lastErrorText(error)));
    if (error == ERROR_ACCESS_DENIED) {
        std::fprintf(stderr, "Run this from an administrator command prompt.\n");
    }
    return 1;
}

} // namespace

namespace EngineService {

int install(const QString& name, const QStringList& arguments) {
    const QString exePath = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    std::wstring commandLine = quoted(exePath) + L" --service";
    for (const QString& argument : arguments) {
        commandLine += L" " + quoted(argument);
    }

    SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CREATE_SERVICE);
    if (!manager) {
        return fail("Cannot open the service control manager", GetLastError());
    }
    const std::wstring serviceName = name.toStdWString();
    SC_HANDLE service = CreateServiceW(manager, serviceName.c_str(), L"VMS Engine",
                                       SERVICE_ALL_ACCESS, SERVICE_WIN32_OWN_PROCESS,
                                       SERVICE_AUTO_START, SERVICE_ERROR_NORMAL,
                                       commandLine.c_str(), nullptr, nullptr, nullptr,
                                       nullptr /* LocalSystem */, nullptr);
    if (!service) {
        const DWORD error = GetLastError();
        CloseServiceHandle(manager);
        if (error == ERROR_SERVICE_EXISTS) {
            std::fprintf(stderr, "The service '%s' is already installed. Run --uninstall first to change its options.\n",
                         qPrintable(name));
            return 1;
        }
        return fail("Cannot create the service", error);
    }

    wchar_t description[] = L"Records the registered IP cameras and serves the VMS clients (HTTP + WebSocket API).";
    SERVICE_DESCRIPTIONW descriptionInfo{description};
    ChangeServiceConfig2W(service, SERVICE_CONFIG_DESCRIPTION, &descriptionInfo);

    // 프로세스가 죽으면 5초 뒤에 다시 띄운다. 하루 동안 문제없이 돌면 실패 횟수를 0 으로 되돌린다.
    SC_ACTION actions[3] = {{SC_ACTION_RESTART, 5000}, {SC_ACTION_RESTART, 5000}, {SC_ACTION_RESTART, 5000}};
    SERVICE_FAILURE_ACTIONSW failureActions{};
    failureActions.dwResetPeriod = 24 * 60 * 60;
    failureActions.cActions = 3;
    failureActions.lpsaActions = actions;
    if (!ChangeServiceConfig2W(service, SERVICE_CONFIG_FAILURE_ACTIONS, &failureActions)) {
        std::fprintf(stderr, "Warning: could not set the restart-on-failure options: %s\n",
                     qPrintable(lastErrorText(GetLastError())));
    }

    CloseServiceHandle(service);
    CloseServiceHandle(manager);

    std::printf("Installed the service '%s' (automatic start, restarts 5 s after a crash).\n", qPrintable(name));
    std::printf("  Command: %s\n", qPrintable(QString::fromStdWString(commandLine)));
    std::printf("  Start it now:  sc start %s\n", qPrintable(name));
    std::printf("  Stop it:       sc stop %s\n", qPrintable(name));
    std::printf("Do not run vms_engine.exe from a console while the service is running:\n"
                "both would record the same cameras and use the same port.\n");
    return 0;
}

int uninstall(const QString& name) {
    SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!manager) {
        return fail("Cannot open the service control manager", GetLastError());
    }
    SC_HANDLE service = OpenServiceW(manager, name.toStdWString().c_str(),
                                     SERVICE_STOP | SERVICE_QUERY_STATUS | DELETE);
    if (!service) {
        const DWORD error = GetLastError();
        CloseServiceHandle(manager);
        if (error == ERROR_SERVICE_DOES_NOT_EXIST) {
            std::fprintf(stderr, "The service '%s' is not installed.\n", qPrintable(name));
            return 1;
        }
        return fail("Cannot open the service", error);
    }

    // 돌고 있으면 멈추고, 세그먼트를 닫을 시간을 기다린다 (최대 40초).
    SERVICE_STATUS status{};
    if (ControlService(service, SERVICE_CONTROL_STOP, &status)) {
        std::printf("Stopping the service...\n");
        for (int i = 0; i < 80 && status.dwCurrentState != SERVICE_STOPPED; ++i) {
            Sleep(500);
            if (!QueryServiceStatus(service, &status)) {
                break;
            }
        }
    }

    int result = 0;
    if (!DeleteService(service)) {
        result = fail("Cannot delete the service", GetLastError());
    } else {
        std::printf("Removed the service '%s'.\n", qPrintable(name));
    }
    CloseServiceHandle(service);
    CloseServiceHandle(manager);
    return result;
}

bool begin(const QString& name, std::function<void()> onStop) {
    g_name = name.toStdWString();
    g_onStop = std::move(onStop);
    g_startedEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_finishedEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);

    // StartServiceCtrlDispatcher 는 서비스가 끝날 때까지 돌아오지 않는다. 그래서 따로 스레드에서 부르고,
    // main 스레드는 평소처럼 엔진을 돌린다. SCM 이 띄운 프로세스가 아니면 곧바로 실패하고 돌아온다.
    HANDLE failedEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_dispatcherThread = std::thread([failedEvent]() {
        static wchar_t emptyName[] = L"";
        SERVICE_TABLE_ENTRYW table[] = {{emptyName, serviceMain}, {nullptr, nullptr}};
        if (!StartServiceCtrlDispatcherW(table)) {
            SetEvent(failedEvent);
        }
    });

    HANDLE handles[2] = {g_startedEvent, failedEvent};
    const DWORD which = WaitForMultipleObjects(2, handles, FALSE, 30000);
    if (which != WAIT_OBJECT_0) {
        // 연결하지 못했다. 디스패처가 아직 SCM 을 기다리는 중일 수 있으므로 스레드는 기다리지 않고 놓아준다.
        g_dispatcherThread.detach();
        return false;
    }
    CloseHandle(failedEvent);
    return true;
}

void reportRunning() {
    setStatus(SERVICE_RUNNING);
}

void end(int exitCode) {
    g_exitCode = (exitCode == 0) ? NO_ERROR : ERROR_SERVICE_SPECIFIC_ERROR;
    SetEvent(g_finishedEvent);
    if (g_dispatcherThread.joinable()) {
        g_dispatcherThread.join();
    }
}

} // namespace EngineService
