#ifndef AUTH_MANAGER_H
#define AUTH_MANAGER_H

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QString>
#include <QTimer>
#include "user_account.h"

class UserStore;

// 엔진 API 의 로그인과 토큰 관리 (doc/engine-architecture.md 6.2절).
//   - 토큰은 임의의 256비트 값이고 엔진 메모리에만 있다. 엔진이 재시작하면 다시 로그인해야 한다.
//   - 마지막 사용 후 SESSION_IDLE_SECONDS 가 지나면 만료된다.
//   - 같은 계정으로 MAX_FAILURES 번 연속 실패하면 LOCK_SECONDS 동안 로그인을 막는다.
// 메인 스레드에서만 쓴다 (UserStore 를 직접 읽는다).
class AuthManager : public QObject {
    Q_OBJECT

public:
    enum class LoginResult {
        Ok,
        InvalidCredentials,   // 없는 계정, 틀린 비밀번호, 꺼진 계정. 구분해서 알려주지 않는다
        Locked
    };

    static constexpr int SESSION_IDLE_SECONDS = 12 * 60 * 60;
    static constexpr int MAX_FAILURES = 5;
    static constexpr int LOCK_SECONDS = 30;

    explicit AuthManager(UserStore* database, QObject* parent = nullptr);

    LoginResult login(const QString& username, const QString& password, QString* token, UserAccount* user);
    // 계정 없이 관리자 세션을 만든다. "로그인 요구" 설정이 꺼져 있고 같은 PC 에서 온 요청일 때만 부른다
    // (그 판단은 부르는 쪽이 한다).
    QString loginLocalAdministrator(UserAccount* user);

    // 토큰이 유효하면 사용 시각을 갱신하고 true. user 가 있으면 세션의 사용자를 채운다.
    bool validate(const QString& token, UserAccount* user = nullptr);
    QDateTime expiresAt(const QString& token) const;
    void logout(const QString& token);
    // 이 사용자의 세션을 모두 닫는다 (삭제되었거나 권한·비밀번호가 바뀌었다).
    void closeSessionsOf(const QString& userId);

    int sessionCount() const { return m_sessions.size(); }

signals:
    // 로그아웃했거나 만료되었다. 이 토큰으로 열린 WebSocket 을 닫는 데 쓴다.
    void sessionClosed(const QString& token);

private slots:
    void removeExpiredSessions();

private:
    struct Session {
        UserAccount user;
        QDateTime lastUsed;
    };
    struct FailureCount {
        int count = 0;
        QDateTime lockedUntil;
    };

    QString createSession(const UserAccount& user);

    UserStore* m_database;
    QHash<QString, Session> m_sessions;         // token → 세션
    QHash<QString, FailureCount> m_failures;    // 소문자 username → 연속 실패
    QTimer m_expiryTimer;
};

#endif // AUTH_MANAGER_H
