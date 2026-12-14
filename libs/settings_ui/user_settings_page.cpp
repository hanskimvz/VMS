#include "user_settings_page.h"
#include "app_settings.h"
#include "api_json.h"
#include "engine_client.h"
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
#include <QJsonArray>
#include <QVBoxLayout>

UserSettingsPage::UserSettingsPage(QWidget* parent)
    : SettingsPage(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(15);

    // --- Login ---
    QGroupBox* loginGroup = createGroup(tr("user_settings_page.login"), this);
    auto* loginLayout = new QVBoxLayout(loginGroup);
    loginLayout->setContentsMargins(15, 20, 15, 15);
    loginLayout->setSpacing(8);

    m_requireLoginCheck = new QCheckBox(tr("user_settings_page.require_login"), loginGroup);
    loginLayout->addWidget(m_requireLoginCheck);
    loginLayout->addWidget(createHint(
        tr("user_settings_page.require_login_hint"), loginGroup));

    layout->addWidget(loginGroup);

    // --- Users ---
    QGroupBox* userGroup = createGroup(tr("user_settings_page.users"), this);
    auto* userLayout = new QVBoxLayout(userGroup);
    userLayout->setContentsMargins(15, 20, 15, 15);
    userLayout->setSpacing(10);

    auto* buttonRow = new QHBoxLayout();
    m_addBtn = new QPushButton(tr("user_settings_page.add"), userGroup);
    m_editBtn = new QPushButton(tr("common.edit"), userGroup);
    m_deleteBtn = new QPushButton(tr("common.delete"), userGroup);
    buttonRow->addWidget(m_addBtn);
    buttonRow->addWidget(m_editBtn);
    buttonRow->addWidget(m_deleteBtn);
    buttonRow->addStretch();
    userLayout->addLayout(buttonRow);

    m_userTable = new QTableWidget(userGroup);
    m_userTable->setColumnCount(5);
    m_userTable->setHorizontalHeaderLabels(
        {tr("user_settings_page.username"), tr("user_settings_page.display_name"), tr("user_settings_page.role"), tr("user_settings_page.status"), tr("user_settings_page.last_login")});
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

    showUsers();
}

void UserSettingsPage::setEngineClient(EngineClient* client) {
    m_client = client;
    refreshUsers();
}

void UserSettingsPage::setCurrentUser(const UserAccount& user) {
    m_currentUser = user;
    showUsers();
}

QString UserSettingsPage::roleText(UserRole role) {
    switch (role) {
    case UserRole::Administrator: return tr("common.administrator");
    case UserRole::Operator:      return tr("common.operator");
    case UserRole::Viewer:        break;
    }
    return tr("common.viewer");
}

bool UserSettingsPage::engineReady() const {
    return m_client && m_client->isConnected();
}

void UserSettingsPage::load(const AppSettings& settings) {
    m_requireLoginCheck->setChecked(settings.requireLogin());
    refreshUsers();
}

bool UserSettingsPage::validate(QString* error) {
    // 엔진도 같은 검사를 한다(no_administrator). 여기서는 Apply 전에 미리 알려 줄 뿐이다.
    if (m_requireLoginCheck->isChecked()) {
        bool hasAdministrator = false;
        for (const UserAccount& user : std::as_const(m_users)) {
            hasAdministrator = hasAdministrator || (user.enabled && user.isAdministrator());
        }
        if (!hasAdministrator) {
            *error = tr("user_settings_page.login_needs_administrator");
            return false;
        }
    }
    return true;
}

void UserSettingsPage::save(AppSettings& settings) {
    settings.setRequireLogin(m_requireLoginCheck->isChecked());
}

void UserSettingsPage::refreshUsers() {
    if (!engineReady()) {
        ++m_listSerial;
        m_users.clear();
        showUsers();
        return;
    }
    const int serial = ++m_listSerial;
    m_client->get("/users", QUrlQuery(), this, [this, serial](const ApiResult& result) {
        if (serial != m_listSerial) {
            return;
        }
        m_users.clear();
        if (result.ok) {
            const QJsonArray items = result.body.value("items").toArray();
            for (const QJsonValue& item : items) {
                m_users.append(ApiJson::userFromJson(item.toObject()));
            }
        } else {
            qWarning() << "Users: cannot read the list:" << result.errorCode << result.errorMessage;
        }
        showUsers();
        if (!result.ok) {
            m_statusLabel->setText(tr("user_settings_page.request_failed").arg(result.errorCode, result.errorMessage));
        }
    });
}

void UserSettingsPage::showUsers() {
    const bool ready = engineReady();

    const QString selectedId = selectedUser().id;
    m_userTable->setRowCount(0);

    for (const UserAccount& user : std::as_const(m_users)) {
        const int row = m_userTable->rowCount();
        m_userTable->insertRow(row);

        QString name = user.username;
        if (user.id == m_currentUser.id) {
            name += tr("user_settings_page.you_suffix");
        }
        const QStringList cells = {
            name,
            user.displayName,
            roleText(user.role),
            user.enabled ? tr("user_settings_page.enabled") : tr("user_settings_page.disabled"),
            user.lastLogin.isValid() ? QLocale().toString(user.lastLogin.toLocalTime(), QLocale::ShortFormat)
                                     : tr("user_settings_page.never"),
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
    if (!ready) {
        m_statusLabel->setText(tr("user_settings_page.engine_not_connected"));
    } else if (m_users.isEmpty()) {
        m_statusLabel->setText(tr("user_settings_page.no_users"));
    } else {
        m_statusLabel->setText(tr("user_settings_page.user_count").arg(m_users.size()));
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
    const bool hasSelection = engineReady() && selectedUser().isValid();
    m_editBtn->setEnabled(hasSelection);
    m_deleteBtn->setEnabled(hasSelection);
}

QString UserSettingsPage::errorText(const ApiResult& result, const QString& username) const {
    if (result.errorCode == "user_exists") {
        return tr("user_settings_page.user_exists").arg(username);
    }
    if (result.errorCode == "last_admin") {
        return tr("user_settings_page.last_administrator_edit").arg(username);
    }
    if (result.errorCode == "cannot_delete_self") {
        return tr("user_settings_page.cannot_delete_self");
    }
    return tr("user_settings_page.request_failed").arg(result.errorCode, result.errorMessage);
}

void UserSettingsPage::onAddUser() {
    if (!engineReady()) {
        return;
    }
    UserAccount fresh;
    // 첫 사용자는 관리자여야 로그인을 켤 수 있다.
    fresh.role = m_users.isEmpty() ? UserRole::Administrator : UserRole::Operator;
    editUser(fresh);
}

void UserSettingsPage::onEditUser() {
    const UserAccount original = selectedUser();
    if (!engineReady() || !original.isValid()) {
        return;
    }
    editUser(original);
}

void UserSettingsPage::editUser(const UserAccount& draft) {
    const bool adding = !draft.isValid();
    const QString title = adding ? tr("common.add_user") : tr("common.edit_user");

    UserEditDialog dialog(draft, this);
    if (dialog.exec() != QDialog::Accepted || !engineReady()) {
        return;
    }
    const UserAccount user = dialog.user();
    QJsonObject body{
        {"username", user.username},
        {"displayName", user.displayName},
        {"role", ApiJson::roleName(user.role)},
        {"enabled", user.enabled},
    };
    if (!dialog.password().isEmpty()) {
        body.insert("password", dialog.password());
    }

    const auto done = [this, user, title](const ApiResult& result) {
        if (result.ok) {
            qInfo() << "User saved:" << user.username << "role:" << userRoleName(user.role) << "enabled:" << user.enabled;
            refreshUsers();
            return;
        }
        qWarning() << "User not saved:" << user.username << result.errorCode << result.errorMessage;
        QMessageBox::warning(this, title, errorText(result, user.username));
        editUser(user);   // 입력한 내용으로 다시 연다 (비밀번호는 다시 넣어야 한다)
    };
    if (adding) {
        m_client->post("/users", body, this, done);
    } else {
        m_client->put("/users/" + user.id, body, this, done);
    }
}

void UserSettingsPage::onDeleteUser() {
    const UserAccount user = selectedUser();
    if (!engineReady() || !user.isValid()) {
        return;
    }
    if (user.id == m_currentUser.id) {
        QMessageBox::warning(this, tr("user_settings_page.delete_user"), tr("user_settings_page.cannot_delete_self"));
        return;
    }
    const auto answer = QMessageBox::question(this, tr("user_settings_page.delete_user"),
                                              tr("user_settings_page.confirm_delete_user").arg(user.username),
                                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) {
        return;
    }
    m_client->del("/users/" + user.id, this, [this, user](const ApiResult& result) {
        if (result.ok) {
            qInfo() << "User deleted:" << user.username;
        } else {
            qWarning() << "User not deleted:" << user.username << result.errorCode << result.errorMessage;
            QMessageBox::warning(this, tr("user_settings_page.delete_user"),
                                 result.errorCode == "last_admin"
                                     ? tr("user_settings_page.last_administrator_delete").arg(user.username)
                                     : errorText(result, user.username));
        }
        refreshUsers();
    });
}
