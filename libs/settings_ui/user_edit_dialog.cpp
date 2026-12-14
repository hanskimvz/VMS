#include "user_edit_dialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QRegularExpression>
#include <QVBoxLayout>

UserEditDialog::UserEditDialog(const UserAccount& user, QWidget* parent)
    : QDialog(parent)
    , m_user(user)
{
    const bool adding = !m_user.isValid();
    setWindowTitle(adding ? tr("common.add_user") : tr("common.edit_user"));
    setMinimumWidth(380);

    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout();
    form->setSpacing(10);

    m_usernameEdit = new QLineEdit(m_user.username, this);
    m_usernameEdit->setMaxLength(32);
    form->addRow(tr("common.username_label"), m_usernameEdit);

    m_displayNameEdit = new QLineEdit(m_user.displayName, this);
    m_displayNameEdit->setMaxLength(64);
    form->addRow(tr("user_edit_dialog.display_name_label"), m_displayNameEdit);

    m_roleCombo = new QComboBox(this);
    m_roleCombo->addItem(tr("common.administrator"), static_cast<int>(UserRole::Administrator));
    m_roleCombo->addItem(tr("common.operator"), static_cast<int>(UserRole::Operator));
    m_roleCombo->addItem(tr("common.viewer"), static_cast<int>(UserRole::Viewer));
    m_roleCombo->setCurrentIndex(m_roleCombo->findData(static_cast<int>(m_user.role)));
    m_roleCombo->setToolTip(tr("user_edit_dialog.role_hint"));
    form->addRow(tr("user_edit_dialog.role_label"), m_roleCombo);

    m_enabledCheck = new QCheckBox(tr("user_edit_dialog.enabled"), this);
    m_enabledCheck->setChecked(m_user.enabled);
    form->addRow(QString(), m_enabledCheck);

    m_passwordEdit = new QLineEdit(this);
    m_passwordEdit->setEchoMode(QLineEdit::Password);
    m_confirmEdit = new QLineEdit(this);
    m_confirmEdit->setEchoMode(QLineEdit::Password);
    if (!adding) {
        m_passwordEdit->setPlaceholderText(tr("user_edit_dialog.password_placeholder"));
    }
    form->addRow(adding ? tr("common.password_label") : tr("user_edit_dialog.new_password_label"), m_passwordEdit);
    form->addRow(tr("user_edit_dialog.confirm_password_label"), m_confirmEdit);

    layout->addLayout(form);

    m_errorLabel = new QLabel(this);
    m_errorLabel->setWordWrap(true);
    m_errorLabel->setStyleSheet("color: #ff6b6b;");
    m_errorLabel->hide();
    layout->addWidget(m_errorLabel);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &UserEditDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &UserEditDialog::reject);
    layout->addWidget(buttons);
}

void UserEditDialog::accept() {
    const auto fail = [this](const QString& message, QWidget* focus) {
        m_errorLabel->setText(message);
        m_errorLabel->show();
        focus->setFocus();
    };

    const QString username = m_usernameEdit->text().trimmed();
    static const QRegularExpression validName("^[A-Za-z0-9._-]{1,32}$");
    if (!validName.match(username).hasMatch()) {
        fail(tr("user_edit_dialog.username_invalid"), m_usernameEdit);
        return;
    }

    const QString password = m_passwordEdit->text();
    const bool passwordRequired = !m_user.isValid();   // 추가할 때는 반드시 정한다
    if (passwordRequired || !password.isEmpty()) {
        if (password.size() < MIN_PASSWORD_LENGTH) {
            fail(tr("user_edit_dialog.password_too_short").arg(MIN_PASSWORD_LENGTH), m_passwordEdit);
            return;
        }
        if (password != m_confirmEdit->text()) {
            fail(tr("user_edit_dialog.password_mismatch"), m_confirmEdit);
            return;
        }
    }
    m_password = password;

    m_user.username = username;
    m_user.displayName = m_displayNameEdit->text().trimmed();
    m_user.role = static_cast<UserRole>(m_roleCombo->currentData().toInt());
    m_user.enabled = m_enabledCheck->isChecked();

    QDialog::accept();
}
