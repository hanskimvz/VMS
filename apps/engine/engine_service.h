#ifndef ENGINE_SERVICE_H
#define ENGINE_SERVICE_H

#include <QString>
#include <QStringList>
#include <functional>

// vms_engine.exe 를 Windows 서비스로 등록하고, 서비스로 떴을 때 서비스 제어 관리자(SCM)와 이야기하는 부분.
//
//   vms_engine.exe --install [옵션...]    서비스 등록 (관리자 권한). 자동 시작, 죽으면 5초 뒤 다시 시작.
//   vms_engine.exe --uninstall            서비스 중지 후 삭제 (관리자 권한)
//   vms_engine.exe --service ...          SCM 이 이렇게 실행한다. 사람이 직접 치는 옵션이 아니다.
//
// 서비스는 LocalSystem 계정으로 돈다. 그 계정의 %APPDATA% 는 사용자의 것과 다르므로, 등록할 때의
// 데이터 폴더(DB, settings.ini, 로그)를 --data-dir 로 명령줄에 박아 둔다.
namespace EngineService {

constexpr const char* DEFAULT_NAME = "VMSEngine";

// 서비스를 등록한다. arguments 는 서비스가 뜰 때 --service 뒤에 붙일 옵션들이다.
// 결과를 콘솔에 영어로 출력하고 종료 코드를 돌려준다(0 = 성공).
int install(const QString& name, const QStringList& arguments);
int uninstall(const QString& name);

// 서비스로 떴을 때 처음에 부른다. SCM 에 연결하고 "시작 중"을 알린다.
// onStop 은 SCM 의 제어 스레드에서 불린다(중지, 시스템 종료): 이벤트 루프에 종료를 부탁만 할 것.
// SCM 이 띄운 것이 아니면(사람이 콘솔에서 --service 를 쳤다) false.
bool begin(const QString& name, std::function<void()> onStop);
// 준비가 끝났다: "실행 중"으로 알린다.
void reportRunning();
// 정리가 끝났다: "중지됨"을 알리고 SCM 과의 연결을 닫는다. begin 이 true 였을 때만 부른다.
void end(int exitCode);

} // namespace EngineService

#endif // ENGINE_SERVICE_H
