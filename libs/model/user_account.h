#ifndef USER_ACCOUNT_H
#define USER_ACCOUNT_H

#include <QDateTime>
#include <QString>

// VMS 에 로그인하는 사용자. 카메라 계정(CameraInfo::username)과는 무관하다.
enum class UserRole {
    Administrator = 0,   // 모든 화면. 장치와 시스템 설정을 바꿀 수 있다
    Operator = 1,        // 라이브와 재생
    Viewer = 2           // 라이브만 (역할별 세부 제한은 아직 탭 단위로만 적용된다)
};

struct UserAccount {
    QString id;
    QString username;        // 로그인 이름. 대소문자를 구분하지 않고 유일하다
    QString displayName;
    UserRole role = UserRole::Viewer;
    QString passwordHash;    // "pbkdf2-sha256$<반복>$<salt base64>$<hash base64>". 평문은 저장하지 않는다
    bool enabled = true;
    QDateTime createdAt;
    QDateTime lastLogin;

    bool isValid() const { return !id.isEmpty(); }
    bool isAdministrator() const { return role == UserRole::Administrator; }

    // 새 salt 로 비밀번호 해시를 만들어 passwordHash 에 넣는다.
    void setPassword(const QString& password);
    // 해시가 비어 있거나 형식이 틀리면 항상 false.
    bool checkPassword(const QString& password) const;
};

// 화면에 보여 줄 역할 이름 (영어 원문. 표시할 때 tr 로 감싼다).
const char* userRoleName(UserRole role);

#endif // USER_ACCOUNT_H
