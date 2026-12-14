#include "user_store.h"
#include <QSqlQuery>
#include <QSqlError>
#include <QDebug>

static UserAccount userFromRow(const QSqlQuery& query) {
    UserAccount user;
    user.id = query.value("id").toString();
    user.username = query.value("username").toString();
    user.displayName = query.value("display_name").toString();
    user.role = static_cast<UserRole>(qBound(0, query.value("role").toInt(), 2));
    user.passwordHash = query.value("password_hash").toString();
    user.enabled = query.value("enabled").toBool();
    user.createdAt = query.value("created_at").toDateTime();
    user.lastLogin = query.value("last_login").toDateTime();
    return user;
}

bool UserStore::saveUser(const UserAccount& user) {
    QSqlQuery query(m_db);
    // id 가 같을 때만 덮어쓴다. INSERT OR REPLACE 를 쓰면 이름이 겹치는 "다른" 사용자를 지워 버린다.
    // 이름이 겹치면 UNIQUE 위반으로 실패한다.
    query.prepare(
        "INSERT INTO users "
        "(id, username, display_name, role, password_hash, enabled, created_at, last_login) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?) "
        "ON CONFLICT(id) DO UPDATE SET "
        "username = excluded.username, display_name = excluded.display_name, role = excluded.role, "
        "password_hash = excluded.password_hash, enabled = excluded.enabled, last_login = excluded.last_login"
    );
    query.addBindValue(user.id);
    query.addBindValue(user.username);
    query.addBindValue(user.displayName);
    query.addBindValue(static_cast<int>(user.role));
    query.addBindValue(user.passwordHash);
    query.addBindValue(user.enabled ? 1 : 0);
    query.addBindValue(user.createdAt);
    query.addBindValue(user.lastLogin);

    if (!query.exec()) {
        qWarning() << "Failed to save user:" << query.lastError().text();
        return false;
    }
    return true;
}

bool UserStore::removeUser(const QString& id) {
    QSqlQuery query(m_db);
    query.prepare("DELETE FROM users WHERE id = ?");
    query.addBindValue(id);
    return query.exec();
}

QList<UserAccount> UserStore::loadUsers() {
    QList<UserAccount> users;
    QSqlQuery query(m_db);
    if (query.exec("SELECT * FROM users ORDER BY username")) {
        while (query.next()) {
            users.append(userFromRow(query));
        }
    }
    return users;
}

UserAccount UserStore::loadUserByName(const QString& username) {
    QSqlQuery query(m_db);
    query.prepare("SELECT * FROM users WHERE username = ?");   // 열이 COLLATE NOCASE 라 대소문자를 가리지 않는다
    query.addBindValue(username);
    if (query.exec() && query.next()) {
        return userFromRow(query);
    }
    return UserAccount();
}
