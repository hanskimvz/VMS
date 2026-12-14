#ifndef USER_EDIT_DIALOG_H
#define USER_EDIT_DIALOG_H

#include <QDialog>
#include "user_account.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;

// 사용자 한 명을 추가하거나 수정한다. 수정할 때 비밀번호 칸을 비워 두면 기존 비밀번호를 유지한다.
// 비밀번호는 평문으로 돌려준다(엔진이 해시를 만든다). 이름 중복 같은 검사는 엔진이 한다.
class UserEditDialog : public QDialog {
    Q_OBJECT

public:
    static constexpr int MIN_PASSWORD_LENGTH = 8;

    // user.id 가 비어 있으면 추가, 있으면 수정.
    explicit UserEditDialog(const UserAccount& user, QWidget* parent = nullptr);

    // accept 된 뒤의 결과 (passwordHash 는 쓰지 않는다).
    UserAccount user() const { return m_user; }
    // 입력한 새 비밀번호. 수정할 때 비워 두었으면 빈 문자열(기존 비밀번호 유지).
    QString password() const { return m_password; }

    void accept() override;

private:
    UserAccount m_user;
    QString m_password;

    QLineEdit* m_usernameEdit = nullptr;
    QLineEdit* m_displayNameEdit = nullptr;
    QComboBox* m_roleCombo = nullptr;
    QCheckBox* m_enabledCheck = nullptr;
    QLineEdit* m_passwordEdit = nullptr;
    QLineEdit* m_confirmEdit = nullptr;
    QLabel* m_errorLabel = nullptr;
};

#endif // USER_EDIT_DIALOG_H
