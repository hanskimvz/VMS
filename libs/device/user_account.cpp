#include "user_account.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QPasswordDigestor>
#include <QRandomGenerator>
#include <QStringList>

namespace {

const char kScheme[] = "pbkdf2-sha256";
const int kIterations = 60000;
const int kSaltBytes = 16;
const int kKeyBytes = 32;

QByteArray derive(const QString& password, const QByteArray& salt, int iterations) {
    return QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha256, password.toUtf8(), salt,
                                               iterations, kKeyBytes);
}

// 길이가 같으면 내용과 무관하게 같은 시간이 걸리는 비교.
bool constantTimeEquals(const QByteArray& a, const QByteArray& b) {
    if (a.size() != b.size()) {
        return false;
    }
    unsigned char diff = 0;
    for (qsizetype i = 0; i < a.size(); ++i) {
        diff |= static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b[i]);
    }
    return diff == 0;
}

} // namespace

void UserAccount::setPassword(const QString& password) {
    quint32 random[kSaltBytes / sizeof(quint32)];
    QRandomGenerator::system()->fillRange(random);
    const QByteArray salt(reinterpret_cast<const char*>(random), kSaltBytes);

    passwordHash = QString("%1$%2$%3$%4")
        .arg(kScheme)
        .arg(kIterations)
        .arg(QString::fromLatin1(salt.toBase64()),
             QString::fromLatin1(derive(password, salt, kIterations).toBase64()));
}

bool UserAccount::checkPassword(const QString& password) const {
    const QStringList parts = passwordHash.split('$');
    if (parts.size() != 4 || parts[0] != kScheme) {
        return false;
    }
    const int iterations = parts[1].toInt();
    const QByteArray salt = QByteArray::fromBase64(parts[2].toLatin1());
    const QByteArray expected = QByteArray::fromBase64(parts[3].toLatin1());
    if (iterations <= 0 || salt.isEmpty() || expected.isEmpty()) {
        return false;
    }
    return constantTimeEquals(derive(password, salt, iterations), expected);
}

const char* userRoleName(UserRole role) {
    switch (role) {
    case UserRole::Administrator: return "Administrator";
    case UserRole::Operator:      return "Operator";
    case UserRole::Viewer:        return "Viewer";
    }
    return "Viewer";
}
