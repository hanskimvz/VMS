#include "engine_firewall.h"
#include "app_settings.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QProcess>

#include <windows.h>

namespace {

// 0 = 성공. 실행하지 못했으면 -1.
int runNetsh(const QStringList& arguments) {
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(EngineFirewall::netshPath(), arguments);
    if (!process.waitForFinished(5000)) {
        process.kill();
        process.waitForFinished(1000);
        return -1;
    }
    if (process.exitStatus() != QProcess::NormalExit) {
        return -1;
    }
    return process.exitCode();
}

} // namespace

namespace EngineFirewall {

QString ruleName(int port) {
    return QString("VMS Engine (TCP %1)").arg(port);
}

QString netshPath() {
    // PATH 에서 찾지 않는다: 서비스는 LocalSystem 으로 돌기 때문에 다른 netsh.exe 가 끼어들면 안 된다.
    wchar_t buffer[MAX_PATH] = {};
    const UINT length = GetSystemDirectoryW(buffer, MAX_PATH);
    const QString systemDir = (length > 0 && length < MAX_PATH) ? QString::fromWCharArray(buffer, int(length))
                                                                : QString("C:/Windows/System32");
    return QDir(systemDir).filePath("netsh.exe");
}

QStringList queryArguments(int port) {
    return {"advfirewall", "firewall", "show", "rule", "name=" + ruleName(port)};
}

QString manualCommand(int port) {
    return QString("netsh advfirewall firewall add rule name=\"%1\" dir=in action=allow protocol=TCP localport=%2")
        .arg(ruleName(port)).arg(port);
}

bool isElevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    const bool ok = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size);
    CloseHandle(token);
    return ok && elevation.TokenIsElevated != 0;
}

State query(int port) {
    const int code = runNetsh(queryArguments(port));
    return code == 0 ? State::Open : code < 0 ? State::Unknown : State::Missing;
}

bool close(int port, QString* error) {
    const int code = runNetsh({"advfirewall", "firewall", "delete", "rule", "name=" + ruleName(port)});
    if (code != 0 && query(port) == State::Open) {
        *error = QString("netsh delete rule failed (exit code %1)").arg(code);
        return false;
    }
    return true;   // 지웠거나 처음부터 없었다
}

bool open(int port, QString* error) {
    // 실행 파일을 옮겨도(build → deploy) 규칙이 맞도록, 같은 이름의 옛 규칙을 지우고 다시 넣는다.
    runNetsh({"advfirewall", "firewall", "delete", "rule", "name=" + ruleName(port)});
    const QString program = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    const int code = runNetsh({"advfirewall", "firewall", "add", "rule", "name=" + ruleName(port),
                               "dir=in", "action=allow", "protocol=TCP", QString("localport=%1").arg(port),
                               "program=" + program, "profile=domain,private",
                               "description=VMS engine API (HTTP + WebSocket). Added by vms_engine.exe."});
    if (code != 0) {
        *error = QString("netsh add rule failed (exit code %1)").arg(code);
        return false;
    }
    return true;
}

State applyAtStartup(int port, bool allowRemote) {
    const bool elevated = isElevated();
    AppSettings settings;

    // 엔진이 전에 넣은 규칙이 지금 설정과 맞지 않으면 지운다.
    const int ownPort = settings.firewallRulePort();
    if (ownPort > 0 && (ownPort != port || !allowRemote)) {
        QString error;
        if (!elevated) {
            qWarning().noquote() << QString("Firewall: the rule '%1' added earlier is no longer needed but this process "
                                            "is not elevated. Remove it by hand: netsh advfirewall firewall delete rule name=\"%1\"")
                                        .arg(ruleName(ownPort));
        } else if (close(ownPort, &error)) {
            qInfo().noquote() << "Firewall: removed the rule" << ruleName(ownPort);
            settings.setFirewallRulePort(0);
            settings.sync();
        } else {
            qWarning().noquote() << "Firewall:" << error;
        }
    }
    if (!allowRemote) {
        return State::Missing;
    }

    State state = query(port);
    if (state == State::Open) {
        qInfo().noquote() << "Firewall: the rule" << ruleName(port) << "is present";
        return state;
    }
    if (state == State::Unknown) {
        qWarning() << "Firewall: cannot run netsh, the firewall state is unknown";
        return state;
    }
    if (!elevated) {
        qWarning().noquote() << QString("Firewall: remote access is on but there is no rule for TCP %1, so other PCs "
                                        "may not reach the engine. Run the engine as a service, or add the rule from an "
                                        "administrator prompt: %2").arg(port).arg(manualCommand(port));
        return State::Missing;
    }
    QString error;
    if (!open(port, &error)) {
        qWarning().noquote() << "Firewall:" << error;
        return State::Missing;
    }
    qInfo().noquote() << "Firewall: added the rule" << ruleName(port) << "(domain and private networks)";
    settings.setFirewallRulePort(port);
    settings.sync();
    return State::Open;
}

void removeOwnRule() {
    AppSettings settings;
    const int ownPort = settings.firewallRulePort();
    if (ownPort <= 0) {
        return;
    }
    QString error;
    if (close(ownPort, &error)) {
        settings.setFirewallRulePort(0);
        settings.sync();
    }
}

} // namespace EngineFirewall
