#ifndef ENGINE_FIREWALL_H
#define ENGINE_FIREWALL_H

#include <QString>
#include <QStringList>

// "다른 PC 의 접속 허용"을 켰을 때 Windows 방화벽에 API 포트를 여는 규칙을 관리한다.
// 규칙 이름은 포트마다 다르다("VMS Engine (TCP 8600)"): 시험용으로 다른 포트에 띄운 엔진이
// 실제 엔진의 규칙을 건드리지 않게 하기 위함이다.
//
// 규칙을 넣고 빼려면 관리자 권한이 필요하다. 서비스(LocalSystem)로 돌 때는 스스로 하고,
// 콘솔에서 일반 권한으로 돌 때는 있는지 확인만 하고 직접 넣을 명령을 로그에 남긴다.
// netsh 의 출력은 Windows 언어에 따라 달라지므로 종료 코드만 본다.
namespace EngineFirewall {

enum class State {
    Unknown,   // 확인하지 못했다 (netsh 를 실행할 수 없음)
    Open,      // 이 포트의 규칙이 있다
    Missing,   // 규칙이 없다
};

QString ruleName(int port);
QString netshPath();
// 규칙이 있는지 묻는 netsh 인자. 일반 권한으로도 된다 (종료 코드 0 = 있음).
QStringList queryArguments(int port);
// 사용자가 직접 규칙을 넣을 때 쓸 명령 한 줄.
QString manualCommand(int port);

bool isElevated();
State query(int port);                    // 끝날 때까지 기다린다(최대 5초). 시작할 때만 쓸 것
bool open(int port, QString* error);      // 관리자 권한 필요. 같은 이름의 규칙이 있으면 바꾼다
bool close(int port, QString* error);     // 관리자 권한 필요

// 엔진이 시작할 때 한 번 부른다: 설정에 맞춰 규칙을 넣거나 빼고, 지금 상태를 돌려준다.
// 엔진이 넣은 규칙의 포트는 settings.ini 에 적어 두어, 포트를 바꾸거나 허용을 끄면 그 규칙을 지운다.
// 사용자가 직접 넣은 규칙은 적혀 있지 않으므로 지우지 않는다.
State applyAtStartup(int port, bool allowRemote);
// 서비스를 지울 때: 엔진이 넣은 규칙이 있으면 지운다.
void removeOwnRule();

} // namespace EngineFirewall

#endif // ENGINE_FIREWALL_H
