#ifndef USER_STORE_H
#define USER_STORE_H

#include <QDateTime>
#include <QList>
#include <QSqlDatabase>
#include <QString>
#include "user_account.h"

// users 테이블: VMS 로그인 사용자. username 은 대소문자를 가리지 않고 유일하다. 비밀번호는 해시만 있다.
// SQL 은 이 클래스 안에만 둔다. Database 가 연결을 열고 이 객체를 만들어 준다(Database::users()).
// 연결을 만든 스레드(엔진의 메인 스레드)에서만 쓴다.
class UserStore {
public:
    // Database 가 열려 있는 동안 true.
    bool isOpen() const { return m_db.isOpen(); }

    bool saveUser(const UserAccount& user);
    bool removeUser(const QString& id);
    QList<UserAccount> loadUsers();
    // 없으면 id 가 빈 값.
    UserAccount loadUserByName(const QString& username);

private:
    friend class Database;
    UserStore() = default;
    void attach(const QSqlDatabase& db) { m_db = db; }
    void detach() { m_db = QSqlDatabase(); }

    QSqlDatabase m_db;
};

#endif // USER_STORE_H
