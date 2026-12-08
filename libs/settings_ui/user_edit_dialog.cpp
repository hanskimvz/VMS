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
    setWindowTitle(adding ? tr("Add User") : tr("Edit User"));
    setMinimumWidth(380);

    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout();
    form->setSpacing(10);

    m_usernameEdit = new QLineEdit(m_user.username, this);
    m_usernameEdit->setMaxLength(32);
    form->addRow(tr("Username:"), m_usernameEdit);

    m_displayNameEdit = new QLineEdit(m_user.displayName, this);
    m_displayNameEdit->setMaxLength(64);
    form->addRow(tr("Display name:"), m_displayNameEdit);

    m_roleCombo = new QComboBox(this);
    m_roleCombo->addItem(tr("Administrator"), static_cast<int>(UserRole::Administrator));
    m_roleCombo->addItem(tr("Operator"), static_cast<int>(UserRole::Operator));
    m_roleCombo->addItem(tr("Viewer"), static_cast<int>(UserRole::Viewer));
    m_roleCombo->setCurrentIndex(m_roleCombo->findData(static_cast<int>(m_user.role)));
    m_roleCombo->setToolTip(tr("Administrator: everything.\n"
                               "Operator and Viewer: no Device Manage or Sys. Settings tab."));
    form->addRow(tr("Role:"), m_roleCombo);

    m_enabledCheck = new QCheckBox(tr("This user can log in"), this);
    m_enabledCheck->setChecked(m_user.enabled);
    form->addRow(QString(), m_enabledCheck);

    m_passwordEdit = new QLineEdit(this);
    m_passwordEdit->setEchoMode(QLineEdit::Password);
    m_confirmEdit = new QLineEdit(this);
    m_confirmEdit->setEchoMode(QLineEdit::Password);
    if (!adding) {
        m_passwordEdit->setPlaceholderText(tr("Leave empty to keep the current password"));
    }
    form->addRow(adding ? tr("Password:") : tr("New password:"), m_passwordEdit);
    form->addRow(tr("Confirm password:"), m_confirmEdit);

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
        fail(tr("The username may contain only letters, digits, '.', '_' and '-'."), m_usernameEdit);
        return;
    }

    const QString password = m_passwordEdit->text();
    const bool passwordRequired = m_user.passwordHash.isEmpty();
    if (passwordRequired || !password.isEmpty()) {
        if (password.size() < MIN_PASSWORD_LENGTH) {
            fail(tr("The password must be at least %1 characters long.").arg(MIN_PASSWORD_LENGTH), m_passwordEdit);
            return;
        }
        if (password != m_confirmEdit->text()) {
            fail(tr("The two passwords do not match."), m_confirmEdit);
            return;
        }
        m_user.setPassword(password);
    }

    m_user.username = username;
    m_user.displayName = m_displayNameEdit->text().trimmed();
    m_user.role = static_cast<UserRole>(m_roleCombo->currentData().toInt());
    m_user.enabled = m_enabledCheck->isChecked();

    QDialog::accept();
}
