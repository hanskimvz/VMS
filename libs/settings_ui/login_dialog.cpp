#include "login_dialog.h"
#include "app_settings.h"
#include "user_store.h"

#include <QDebug>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

LoginDialog::LoginDialog(UserStore* database, QWidget* parent)
    : QDialog(parent)
    , m_database(database)
{
    setWindowTitle(tr("login_dialog.window_title"));
    setMinimumWidth(340);

    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(12);

    const QString systemName = AppSettings().systemName();
    auto* titleLabel = new QLabel(systemName.isEmpty() ? tr("login_dialog.log_in_to_vms") : tr("login_dialog.log_in_to_system").arg(systemName),
                                  this);
    titleLabel->setStyleSheet("font-size: 15px; font-weight: bold; color: #4da6ff;");
    layout->addWidget(titleLabel);

    auto* form = new QFormLayout();
    form->setSpacing(10);
    m_usernameEdit = new QLineEdit(this);
    m_usernameEdit->setMaxLength(32);
    form->addRow(tr("common.username_label"), m_usernameEdit);
    m_passwordEdit = new QLineEdit(this);
    m_passwordEdit->setEchoMode(QLineEdit::Password);
    form->addRow(tr("common.password_label"), m_passwordEdit);
    layout->addLayout(form);

    m_errorLabel = new QLabel(this);
    m_errorLabel->setWordWrap(true);
    m_errorLabel->setStyleSheet("color: #ff6b6b;");
    m_errorLabel->hide();
    layout->addWidget(m_errorLabel);

    auto* buttons = new QDialogButtonBox(this);
    m_loginBtn = buttons->addButton(tr("login_dialog.log_in"), QDialogButtonBox::AcceptRole);
    buttons->addButton(QDialogButtonBox::Cancel);
    m_loginBtn->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &LoginDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &LoginDialog::reject);
    layout->addWidget(buttons);

    m_usernameEdit->setFocus();
}

void LoginDialog::showError(const QString& message) {
    m_errorLabel->setText(message);
    m_errorLabel->show();
    m_passwordEdit->clear();
    m_passwordEdit->setFocus();

    // 틀릴수록 다음 시도까지 더 기다리게 한다 (최대 10초). 대입 시도를 느리게 만드는 정도의 장치다.
    ++m_failedAttempts;
    m_loginBtn->setEnabled(false);
    QTimer::singleShot(qMin(m_failedAttempts, 10) * 1000, this, [this]() { m_loginBtn->setEnabled(true); });
}

void LoginDialog::accept() {
    if (!m_loginBtn->isEnabled()) {
        return;   // 대기 중에 Enter 로 들어온 경우
    }
    if (!m_database || !m_database->isOpen()) {
        showError(tr("login_dialog.database_unavailable"));
        return;
    }

    const QString username = m_usernameEdit->text().trimmed();
    UserAccount user = m_database->loadUserByName(username);

    // 이름이 없는지, 비밀번호가 틀렸는지, 꺼진 계정인지는 구분해서 알려 주지 않는다.
    if (!user.isValid() || !user.enabled || !user.checkPassword(m_passwordEdit->text())) {
        qWarning() << "Login failed for user:" << username;
        showError(tr("login_dialog.wrong_credentials"));
        return;
    }
    if (m_administratorOnly && !user.isAdministrator()) {
        qWarning() << "Login refused, not an administrator:" << username;
        showError(tr("login_dialog.administrator_only"));
        return;
    }

    // DB 는 읽기 전용으로 열려 있다(쓰는 것은 엔진뿐이다). 그래서 마지막 로그인 시각은 여기서 적지 않는다.
    // TODO: 로그인이 엔진(POST /auth/login)으로 옮겨 가면 그쪽에서 적는다.
    user.lastLogin = QDateTime::currentDateTimeUtc();
    m_user = user;
    qInfo() << "User logged in:" << user.username << "role:" << userRoleName(user.role);

    QDialog::accept();
}
