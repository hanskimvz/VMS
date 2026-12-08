#ifndef USER_SETTINGS_PAGE_H
#define USER_SETTINGS_PAGE_H

#include "settings_page.h"
#include "user_account.h"

#include <QList>

class Database;
class QCheckBox;
class QLabel;
class QPushButton;
class QTableWidget;

// 사용자와 로그인 설정.
// "로그인 요구" 체크는 다른 페이지처럼 Apply 로 저장되지만, 사용자 추가·수정·삭제는 누르는 즉시 DB 에 반영된다.
// 로그인을 요구하는 동안에는 로그인할 수 있는 관리자가 한 명은 남도록 막는다(스스로 잠그지 않게).
class UserSettingsPage : public SettingsPage {
    Q_OBJECT

public:
    explicit UserSettingsPage(QWidget* parent = nullptr);

    void setDatabase(Database* database);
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
    void refreshUsers();
    UserAccount selectedUser() const;
    // except 를 뺀 나머지 중에 로그인할 수 있는(사용 중이고 비밀번호가 있는) 관리자가 있는가.
    bool hasOtherLoginAdmin(const QString& exceptId) const;
    bool databaseReady() const;
    bool loginRequired() const;
    static QString roleText(UserRole role);

    Database* m_database = nullptr;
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
