#include "auth_manager.h"

#include <QDebug>
#include <QRandomGenerator>
#include "user_store.h"

AuthManager::AuthManager(UserStore* database, QObject* parent)
    : QObject(parent)
    , m_database(database)
{
    connect(&m_expiryTimer, &QTimer::timeout, this, &AuthManager::removeExpiredSessions);
    m_expiryTimer.start(60 * 1000);
}

AuthManager::LoginResult AuthManager::login(const QString& username, const QString& password,
                                            QString* token, UserAccount* user) {
    const QString key = username.trimmed().toLower();
    const QDateTime now = QDateTime::currentDateTimeUtc();

    FailureCount& failures = m_failures[key];
    if (failures.lockedUntil.isValid() && now < failures.lockedUntil) {
        return LoginResult::Locked;
    }

    UserAccount account = m_database ? m_database->loadUserByName(username.trimmed()) : UserAccount();
    if (!account.isValid() || !account.enabled || !account.checkPassword(password)) {
        failures.count++;
        if (failures.count >= MAX_FAILURES) {
            failures.count = 0;
            failures.lockedUntil = now.addSecs(LOCK_SECONDS);
            qWarning() << "Login locked for" << LOCK_SECONDS << "s after repeated failures:" << key;
        }
        return LoginResult::InvalidCredentials;
    }
    m_failures.remove(key);

    account.lastLogin = now;
    m_database->saveUser(account);

    if (token) {
        *token = createSession(account);
    }
    if (user) {
        *user = account;
    }
    qInfo() << "API login:" << account.username;
    return LoginResult::Ok;
}

QString AuthManager::loginLocalAdministrator(UserAccount* user) {
    UserAccount account;
    account.id = "local";
    account.username = "local";
    account.displayName = "Local Administrator";
    account.role = UserRole::Administrator;
    account.lastLogin = QDateTime::currentDateTimeUtc();
    if (user) {
        *user = account;
    }
    return createSession(account);
}

bool AuthManager::validate(const QString& token, UserAccount* user) {
    auto it = m_sessions.find(token);
    if (token.isEmpty() || it == m_sessions.end()) {
        return false;
    }
    const QDateTime now = QDateTime::currentDateTimeUtc();
    if (it->lastUsed.secsTo(now) > SESSION_IDLE_SECONDS) {
        m_sessions.erase(it);
        emit sessionClosed(token);
        return false;
    }
    it->lastUsed = now;
    if (user) {
        *user = it->user;
    }
    return true;
}

QDateTime AuthManager::expiresAt(const QString& token) const {
    const auto it = m_sessions.constFind(token);
    return it == m_sessions.constEnd() ? QDateTime() : it->lastUsed.addSecs(SESSION_IDLE_SECONDS);
}

void AuthManager::logout(const QString& token) {
    if (m_sessions.remove(token) > 0) {
        emit sessionClosed(token);
    }
}

void AuthManager::closeSessionsOf(const QString& userId) {
    if (userId.isEmpty()) {
        return;
    }
    QStringList tokens;
    for (auto it = m_sessions.constBegin(); it != m_sessions.constEnd(); ++it) {
        if (it->user.id == userId) {
            tokens.append(it.key());
        }
    }
    for (const QString& token : std::as_const(tokens)) {
        m_sessions.remove(token);
        emit sessionClosed(token);
    }
}

void AuthManager::removeExpiredSessions() {
    const QDateTime now = QDateTime::currentDateTimeUtc();
    QStringList expired;
    for (auto it = m_sessions.constBegin(); it != m_sessions.constEnd(); ++it) {
        if (it->lastUsed.secsTo(now) > SESSION_IDLE_SECONDS) {
            expired.append(it.key());
        }
    }
    for (const QString& token : expired) {
        m_sessions.remove(token);
        emit sessionClosed(token);
    }

    // 잠금이 풀린 지 오래된 실패 기록을 지워 표가 계속 자라지 않게 한다.
    for (auto it = m_failures.begin(); it != m_failures.end();) {
        const bool lockOver = !it->lockedUntil.isValid() || it->lockedUntil.secsTo(now) > 600;
        it = (it->count == 0 && lockOver) ? m_failures.erase(it) : std::next(it);
    }
}

QString AuthManager::createSession(const UserAccount& user) {
    quint32 random[8];
    QRandomGenerator::system()->fillRange(random);
    const QString token = QString::fromLatin1(
        QByteArray(reinterpret_cast<const char*>(random), sizeof(random)).toHex());

    Session session;
    session.user = user;
    session.user.passwordHash.clear();   // 세션에는 해시를 들고 있지 않는다
    session.lastUsed = QDateTime::currentDateTimeUtc();
    m_sessions.insert(token, session);
    return token;
}
