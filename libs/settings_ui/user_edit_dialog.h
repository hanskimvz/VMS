#ifndef USER_EDIT_DIALOG_H
#define USER_EDIT_DIALOG_H

#include <QDialog>
#include "user_account.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;

// 사용자 한 명을 추가하거나 수정한다. 수정할 때 비밀번호 칸을 비워 두면 기존 비밀번호를 유지한다.
// 이름 중복 같은 DB 수준의 검사는 호출한 쪽(UserSettingsPage)이 한다.
class UserEditDialog : public QDialog {
    Q_OBJECT

public:
    static constexpr int MIN_PASSWORD_LENGTH = 8;

    // user.id 가 비어 있으면 추가, 있으면 수정.
    explicit UserEditDialog(const UserAccount& user, QWidget* parent = nullptr);

    // accept 된 뒤의 결과. 새 비밀번호를 넣었으면 passwordHash 가 새로 만들어져 있다.
    UserAccount user() const { return m_user; }

    void accept() override;

private:
    UserAccount m_user;

    QLineEdit* m_usernameEdit = nullptr;
    QLineEdit* m_displayNameEdit = nullptr;
    QComboBox* m_roleCombo = nullptr;
    QCheckBox* m_enabledCheck = nullptr;
    QLineEdit* m_passwordEdit = nullptr;
    QLineEdit* m_confirmEdit = nullptr;
    QLabel* m_errorLabel = nullptr;
};

#endif // USER_EDIT_DIALOG_H
