#ifndef TEST_SCRIPT_H
#define TEST_SCRIPT_H

#include <QList>
#include <QObject>
#include <QStringList>

class QAbstractItemView;
class QWidget;

// 화면을 스크립트로 눌러 보는 시험 도구 (실행 옵션 --ui-script <파일>). 사람이 마우스로 하는 일을 한 줄에 하나씩
// 적어 두면 차례로 실행하고, 결과를 로그에 "UI script: ..." 로 남긴다. 제품 기능이 아니다: 화면을 직접
// 눌러 볼 수 없는 자동 확인(빌드 뒤의 점검)에서 버튼, 목록, 메뉴, 단축키가 실제로 이어져 있는지 보려고 있다.
//
// 스크립트 (UTF-8, # 은 주석, 글자에 빈칸이 있으면 "..." 로 싼다). 줄 사이는 300 ms 쉰다.
//   wait <ms>                    기다린다
//   click <글자|objectName>      보이는 버튼(글자가 같은 것, 없으면 그 글자가 들어 있는 단 하나)을 마우스로 누른다
//   combo <항목 글자>            그 항목이 있는 보이는 콤보에서 그 항목을 고른다 (사용자가 고른 것처럼 activated 도 낸다)
//   type <placeholder|objectName|""|@n> <글자>   입력 칸에 글자를 넣는다 ("" = 보이는 첫 입력 칸, @n = dump 에 나온
//                                순서로 n 번째(0부터): 이름 없는 칸이 여럿인 대화상자에서 쓴다)
//   key <F11|Esc|Return|PgDown ...>            단축키면 그 단축키를, 아니면 포커스가 있는 위젯에 키를 보낸다
//   row <n> [어디] / dblrow <n> [어디]   보이는 표·목록(트리 제외)의 n 번째 줄(0부터)을 누른다 / 두 번 누른다.
//                                목록이 여럿 보이면 "어디"에 그 목록이나 그것을 담은 위젯의 objectName 또는 클래스 이름을 적는다
//                                (예: dblrow 0 AiSearchView)
//   context video <n>            n 번째로 보이는 영상 셀(0부터, 왼쪽 위부터)에서 오른쪽 버튼 메뉴를 연다
//   context tree <글자>          카메라 트리에서 그 글자의 항목에 오른쪽 버튼 메뉴를 연다
//   menu <글자>                  열려 있는 메뉴(하위 메뉴 포함)에서 그 항목을 고른다
//   menu-list                    열려 있는 메뉴의 항목을 로그에 적는다 (꺼진 항목은 "(off)")
//   menu-close                   열려 있는 메뉴를 닫는다
//   wheel video <n> <칸>         영상 셀 가운데에서 휠을 돌린다 (+ 는 확대)
//   drag video <n> <dx> <dy>     영상 셀 가운데에서 왼쪽 버튼으로 끈다
//   mclick video <n>             영상 셀을 가운데 버튼으로 누른다
//   dblclick video <n>           영상 셀을 두 번 누른다
//   show <글자>                  그 글자가 들어 있는 라벨·버튼을 스크롤 영역 안에서 보이는 곳으로 가져온다
//   label <글자>                 그 글자가 들어 있는 보이는 라벨·버튼이 있는지 로그에 적는다 (없으면 실패로 센다)
//   dump                         지금 누를 수 있는 버튼·콤보·입력 칸을 로그에 적는다 (스크립트를 쓸 때 쓴다)
//   screenshot <png>             메인 창을 그림으로 저장한다
//   screenshot-active <png>      떠 있는 대화상자(없으면 메뉴, 그것도 없으면 메인 창)를 그림으로 저장한다
//   quit                         대화상자·메뉴를 닫고 프로그램을 끝낸다 (실패한 줄이 있으면 종료 코드 1)
//
// 대화상자(exec)나 메뉴가 떠 있는 동안에도 다음 줄은 실행된다: 줄을 실행하기 전에 다음 줄의 타이머를 먼저 건다.
// 대화상자가 떠 있으면 그 안의 위젯만 찾는다. Windows 의 파일 대화상자(네이티브)는 다룰 수 없다.
class UiScript : public QObject {
    Q_OBJECT

public:
    UiScript(QWidget* window, QObject* parent = nullptr);

    // 파일을 읽는다. 실패하면 false (로그에 이유).
    bool load(const QString& filePath);
    void start();

private:
    void runNext();
    bool execute(const QStringList& words);
    template <typename T> QList<T*> visibleWidgets() const;
    QWidget* videoCell(int index) const;
    QAbstractItemView* listView(const QString& where = QString()) const;
    bool click(QWidget* widget, const QPoint& pos, Qt::MouseButton button, bool twice);
    void closePopups();

    static constexpr int GAP_MS = 300;

    QWidget* m_window;
    QList<QStringList> m_commands;
    int m_index = 0;
    int m_failed = 0;
};

#endif // TEST_SCRIPT_H
