#include "user_settings_page.h"
#include "app_settings.h"
#include "database.h"
#include "user_edit_dialog.h"

#include <QCheckBox>
#include <QDebug>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QUuid>
#include <QVBoxLayout>

UserSettingsPage::UserSettingsPage(QWidget* parent)
    : SettingsPage(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(15);

    // --- Login ---
    QGroupBox* loginGroup = createGroup(tr("Login"), this);
    auto* loginLayout = new QVBoxLayout(loginGroup);
    loginLayout->setContentsMargins(15, 20, 15, 15);
    loginLayout->setSpacing(8);

    m_requireLoginCheck = new QCheckBox(tr("Require a user to log in when VMS starts"), loginGroup);
    loginLayout->addWidget(m_requireLoginCheck);
    loginLayout->addWidget(createHint(
        tr("Needs at least one enabled Administrator. Only Administrators can open the Device Manage "
           "and Sys. Settings tabs; without login everyone has full access."), loginGroup));

    layout->addWidget(loginGroup);

    // --- Users ---
    QGroupBox* userGroup = createGroup(tr("Users"), this);
    auto* userLayout = new QVBoxLayout(userGroup);
    userLayout->setContentsMargins(15, 20, 15, 15);
    userLayout->setSpacing(10);

    auto* buttonRow = new QHBoxLayout();
    m_addBtn = new QPushButton(tr("Add..."), userGroup);
    m_editBtn = new QPushButton(tr("Edit..."), userGroup);
    m_deleteBtn = new QPushButton(tr("Delete"), userGroup);
    buttonRow->addWidget(m_addBtn);
    buttonRow->addWidget(m_editBtn);
    buttonRow->addWidget(m_deleteBtn);
    buttonRow->addStretch();
    userLayout->addLayout(buttonRow);

    m_userTable = new QTableWidget(userGroup);
    m_userTable->setColumnCount(5);
    m_userTable->setHorizontalHeaderLabels(
        {tr("Username"), tr("Display Name"), tr("Role"), tr("Status"), tr("Last Login")});
    m_userTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_userTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_userTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_userTable->setAlternatingRowColors(true);
    m_userTable->verticalHeader()->setVisible(false);
    m_userTable->horizontalHeader()->setStretchLastSection(true);
    m_userTable->setColumnWidth(0, 160);
    m_userTable->setColumnWidth(1, 200);
    m_userTable->setColumnWidth(2, 130);
    m_userTable->setColumnWidth(3, 100);
    userLayout->addWidget(m_userTable, 1);

    m_statusLabel = createHint(QString(), userGroup);
    userLayout->addWidget(m_statusLabel);

    layout->addWidget(userGroup, 1);

    connect(m_requireLoginCheck, &QCheckBox::toggled, this, &SettingsPage::changed);
    connect(m_addBtn, &QPushButton::clicked, this, &UserSettingsPage::onAddUser);
    connect(m_editBtn, &QPushButton::clicked, this, &UserSettingsPage::onEditUser);
    connect(m_deleteBtn, &QPushButton::clicked, this, &UserSettingsPage::onDeleteUser);
    connect(m_userTable, &QTableWidget::itemSelectionChanged, this, &UserSettingsPage::onSelectionChanged);
    connect(m_userTable, &QTableWidget::cellDoubleClicked, this, &UserSettingsPage::onEditUser);

    refreshUsers();
}

void UserSettingsPage::setDatabase(Database* database) {
    m_database = database;
    refreshUsers();
}

void UserSettingsPage::setCurrentUser(const UserAccount& user) {
    m_currentUser = user;
    refreshUsers();
}

// 화면의 체크(아직 Apply 전일 수 있다)와 저장된 값 중 하나라도 켜져 있으면 로그인을 요구하는 것으로 본다.
// 체크만 풀고 Apply 하지 않은 채 마지막 관리자를 지우면 다음 실행 때 아무도 못 들어오기 때문이다.
bool UserSettingsPage::loginRequired() const {
    return m_requireLoginCheck->isChecked() || AppSettings().requireLogin();
}

QString UserSettingsPage::roleText(UserRole role) {
    switch (role) {
    case UserRole::Administrator: return tr("Administrator");
    case UserRole::Operator:      return tr("Operator");
    case UserRole::Viewer:        break;
    }
    return tr("Viewer");
}

bool UserSettingsPage::databaseReady() const {
    return m_database && m_database->isOpen();
}

void UserSettingsPage::load(const AppSettings& settings) {
    m_requireLoginCheck->setChecked(settings.requireLogin());
    refreshUsers();
}

bool UserSettingsPage::validate(QString* error) {
    if (m_requireLoginCheck->isChecked() && !hasOtherLoginAdmin(QString())) {
        *error = tr("Login cannot be required yet: add an enabled Administrator with a password first.");
        return false;
    }
    return true;
}

void UserSettingsPage::save(AppSettings& settings) {
    settings.setRequireLogin(m_requireLoginCheck->isChecked());
}

bool UserSettingsPage::hasOtherLoginAdmin(const QString& exceptId) const {
    for (const UserAccount& user : m_users) {
        if (user.id != exceptId && user.enabled && user.isAdministrator() && !user.passwordHash.isEmpty()) {
            return true;
        }
    }
    return false;
}

void UserSettingsPage::refreshUsers() {
    const bool ready = databaseReady();
    m_users = ready ? m_database->loadUsers() : QList<UserAccount>();

    const QString selectedId = selectedUser().id;
    m_userTable->setRowCount(0);

    for (const UserAccount& user : std::as_const(m_users)) {
        const int row = m_userTable->rowCount();
        m_userTable->insertRow(row);

        QString name = user.username;
        if (user.id == m_currentUser.id) {
            name += tr("  (you)");
        }
        const QStringList cells = {
            name,
            user.displayName,
            roleText(user.role),
            user.enabled ? tr("Enabled") : tr("Disabled"),
            user.lastLogin.isValid() ? QLocale().toString(user.lastLogin.toLocalTime(), QLocale::ShortFormat)
                                     : tr("Never"),
        };
        for (int col = 0; col < cells.size(); ++col) {
            auto* item = new QTableWidgetItem(cells[col]);
            item->setData(Qt::UserRole, user.id);
            if (!user.enabled) {
                item->setForeground(QColor("#888888"));
            }
            m_userTable->setItem(row, col, item);
        }
        if (user.id == selectedId) {
            m_userTable->selectRow(row);
        }
    }

    m_addBtn->setEnabled(ready);
    m_userTable->setEnabled(ready);
    m_requireLoginCheck->setEnabled(ready);
    if (!ready) {
        m_statusLabel->setText(tr("The database is not open, so users cannot be shown or changed."));
    } else if (m_users.isEmpty()) {
        m_statusLabel->setText(tr("No users yet. Add an Administrator before requiring login."));
    } else {
        m_statusLabel->setText(tr("%1 user(s). Changes to users are saved immediately.").arg(m_users.size()));
    }
    onSelectionChanged();
}

UserAccount UserSettingsPage::selectedUser() const {
    const QTableWidgetItem* item = m_userTable->item(m_userTable->currentRow(), 0);
    if (!item || !item->isSelected()) {
        return UserAccount();
    }
    const QString id = item->data(Qt::UserRole).toString();
    for (const UserAccount& user : m_users) {
        if (user.id == id) {
            return user;
        }
    }
    return UserAccount();
}

void UserSettingsPage::onSelectionChanged() {
    const bool hasSelection = databaseReady() && selectedUser().isValid();
    m_editBtn->setEnabled(hasSelection);
    m_deleteBtn->setEnabled(hasSelection);
}

void UserSettingsPage::onAddUser() {
    if (!databaseReady()) {
        return;
    }

    UserAccount fresh;
    // 첫 사용자는 관리자여야 로그인을 켤 수 있다.
    fresh.role = m_users.isEmpty() ? UserRole::Administrator : UserRole::Operator;

    UserEditDialog dialog(fresh, this);
    while (dialog.exec() == QDialog::Accepted) {
        UserAccount user = dialog.user();
        if (m_database->loadUserByName(user.username).isValid()) {
            QMessageBox::warning(this, tr("Add User"),
                                 tr("A user named \"%1\" already exists.").arg(user.username));
            continue;   // 입력한 내용은 대화상자에 남아 있다
        }
        user.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        user.createdAt = QDateTime::currentDateTimeUtc();
        if (!m_database->saveUser(user)) {
            QMessageBox::critical(this, tr("Add User"), tr("The user could not be saved to the database."));
        } else {
            qInfo() << "User added:" << user.username << "role:" << userRoleName(user.role);
        }
        break;
    }
    refreshUsers();
}

void UserSettingsPage::onEditUser() {
    const UserAccount original = selectedUser();
    if (!databaseReady() || !original.isValid()) {
        return;
    }

    UserEditDialog dialog(original, this);
    while (dialog.exec() == QDialog::Accepted) {
        const UserAccount user = dialog.user();

        const UserAccount sameName = m_database->loadUserByName(user.username);
        if (sameName.isValid() && sameName.id != user.id) {
            QMessageBox::warning(this, tr("Edit User"),
                                 tr("A user named \"%1\" already exists.").arg(user.username));
            continue;
        }
        // 로그인을 요구하는데 마지막 관리자를 끄거나 강등하면 아무도 설정을 못 바꾼다.
        const bool stillLoginAdmin = user.enabled && user.isAdministrator();
        if (loginRequired() && !stillLoginAdmin && !hasOtherLoginAdmin(user.id)) {
            QMessageBox::warning(this, tr("Edit User"),
                                 tr("\"%1\" is the last Administrator who can log in. Keep this user enabled as "
                                    "an Administrator, or turn off the login requirement first.")
                                     .arg(original.username));
            continue;
        }
        if (!m_database->saveUser(user)) {
            QMessageBox::critical(this, tr("Edit User"), tr("The user could not be saved to the database."));
        } else {
            qInfo() << "User updated:" << user.username << "role:" << userRoleName(user.role)
                    << "enabled:" << user.enabled;
        }
        break;
    }
    refreshUsers();
}

void UserSettingsPage::onDeleteUser() {
    const UserAccount user = selectedUser();
    if (!databaseReady() || !user.isValid()) {
        return;
    }

    if (user.id == m_currentUser.id) {
        QMessageBox::warning(this, tr("Delete User"), tr("You cannot delete the user you are logged in as."));
        return;
    }
    if (loginRequired() && !hasOtherLoginAdmin(user.id)) {
        QMessageBox::warning(this, tr("Delete User"),
                             tr("\"%1\" is the last Administrator who can log in. Turn off the login "
                                "requirement first.").arg(user.username));
        return;
    }

    const auto answer = QMessageBox::question(this, tr("Delete User"),
                                              tr("Delete the user \"%1\"?").arg(user.username),
                                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) {
        return;
    }
    if (!m_database->removeUser(user.id)) {
        QMessageBox::critical(this, tr("Delete User"), tr("The user could not be deleted."));
    } else {
        qInfo() << "User deleted:" << user.username;
    }
    refreshUsers();
}
