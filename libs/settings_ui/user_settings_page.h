#ifndef USER_SETTINGS_PAGE_H
#define USER_SETTINGS_PAGE_H

#include "settings_page.h"
#include "user_account.h"

#include <QList>

class EngineClient;
struct ApiResult;
class QCheckBox;
class QLabel;
class QPushButton;
class QTableWidget;

// 사용자와 로그인 설정.
// "로그인 요구" 체크는 다른 페이지처럼 Apply 로 저장되지만, 사용자 추가·수정·삭제는 누르는 즉시 엔진에 보낸다
// (GET/POST/PUT/DELETE /users). 이름 중복, 마지막 관리자 보호 같은 규칙은 엔진이 검사하고 여기서는 그 답을 보여 준다.
class UserSettingsPage : public SettingsPage {
    Q_OBJECT

public:
    explicit UserSettingsPage(QWidget* parent = nullptr);

    void setEngineClient(EngineClient* client);
    // 지금 로그인한 사용자. 자기 자신은 지우지 못하게 한다. 로그인 없이 쓰는 중이면 빈 값.
    void setCurrentUser(const UserAccount& user);

    void load(const AppSettings& settings) override;
    bool validate(QString* error) override;
    void save(AppSettings& settings) override;

private slots:
    void onAddUser();
    void onEditUser();
    void onDeleteUser();
    void onSelectionChanged();

private:
    void refreshUsers();     // 엔진에서 목록을 다시 받는다
    void showUsers();        // m_users 를 표에 그린다
    UserAccount selectedUser() const;
    bool engineReady() const;
    // 대화상자를 열고, 확인하면 엔진에 보낸다. 엔진이 거절하면 이유를 보여 주고 입력한 내용으로 다시 연다.
    void editUser(const UserAccount& draft);
    // 엔진이 거절한 이유를 사용자에게 보여 줄 문장으로.
    QString errorText(const ApiResult& result, const QString& username) const;
    static QString roleText(UserRole role);

    EngineClient* m_client = nullptr;
    int m_listSerial = 0;
    UserAccount m_currentUser;
    QList<UserAccount> m_users;

    QCheckBox* m_requireLoginCheck = nullptr;
    QTableWidget* m_userTable = nullptr;
    QPushButton* m_addBtn = nullptr;
    QPushButton* m_editBtn = nullptr;
    QPushButton* m_deleteBtn = nullptr;
    QLabel* m_statusLabel = nullptr;
};

#endif // USER_SETTINGS_PAGE_H
