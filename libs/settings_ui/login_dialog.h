#ifndef LOGIN_DIALOG_H
#define LOGIN_DIALOG_H

#include <QDialog>
#include "user_account.h"

class UserStore;
class QLabel;
class QLineEdit;
class QPushButton;

// 프로그램을 시작할 때 사용자 이름과 비밀번호를 묻는다. AppSettings::requireLogin() 이 켜져 있을 때만 띄운다.
// Accepted 로 끝나면 user() 가 로그인한 사용자다.
class LoginDialog : public QDialog {
    Q_OBJECT

public:
    explicit LoginDialog(UserStore* database, QWidget* parent = nullptr);

    // true 면 관리자만 통과시킨다 (system_settings.exe).
    void setAdministratorOnly(bool on) { m_administratorOnly = on; }

    UserAccount user() const { return m_user; }

    void accept() override;

private:
    void showError(const QString& message);

    UserStore* m_database;
    UserAccount m_user;
    bool m_administratorOnly = false;
    int m_failedAttempts = 0;

    QLineEdit* m_usernameEdit = nullptr;
    QLineEdit* m_passwordEdit = nullptr;
    QLabel* m_errorLabel = nullptr;
    QPushButton* m_loginBtn = nullptr;
};

#endif // LOGIN_DIALOG_H
