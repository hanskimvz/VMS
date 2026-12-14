// ApiServer 의 관리자용 엔드포인트: 엔진 설정, 저장 공간, 사용자.
#include "api_server.h"

#include <QDebug>
#include <QDir>
#include <QJsonArray>
#include <QRegularExpression>
#include <QStorageInfo>
#include <QUuid>

#include "api_json.h"
#include "app_settings.h"
#include "auth_manager.h"
#include "database.h"
#include "device_registry.h"
#include "event_channel.h"
#include "webhook_notifier.h"

#include <QPromise>
#include <QUrl>

namespace {

using Status = QHttpServerResponse::StatusCode;

constexpr int MIN_PASSWORD_LENGTH = 8;

// 로그인할 수 있는 관리자: 켜져 있고 비밀번호가 있다.
bool isLoginAdministrator(const UserAccount& user) {
    return user.enabled && user.isAdministrator() && !user.passwordHash.isEmpty();
}

bool hasLoginAdministrator(const QList<UserAccount>& users, const QString& exceptId = QString()) {
    for (const UserAccount& user : users) {
        if (user.id != exceptId && isLoginAdministrator(user)) {
            return true;
        }
    }
    return false;
}

UserAccount findUser(const QList<UserAccount>& users, const QString& id) {
    for (const UserAccount& user : users) {
        if (user.id == id) {
            return user;
        }
    }
    return UserAccount();
}

bool nameTaken(const QList<UserAccount>& users, const QString& username, const QString& exceptId) {
    for (const UserAccount& user : users) {
        if (user.id != exceptId && user.username.compare(username, Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

bool validUsername(const QString& username) {
    static const QRegularExpression pattern("^[A-Za-z0-9._-]{1,32}$");
    return pattern.match(username).hasMatch();
}

bool validRoleName(const QString& name) {
    return name == "administrator" || name == "operator" || name == "viewer";
}

// 엔진이 시작할 때 한 번 읽는 항목. 바꾸면 엔진을 다시 시작해야 반영된다.
bool needsRestart(const QString& setting) {
    return setting == "storage.root" || setting == "storage.segmentSeconds"
        || setting == "api.port" || setting == "api.allowRemote";
}

} // namespace

// --- 설정 ---

QHttpServerResponse ApiServer::handleSettingsGet(const QHttpServerRequest& request) {
    if (auto denied = authorize(request, UserRole::Administrator)) {
        return std::move(*denied);
    }
    return QHttpServerResponse(AppSettings().engineJson());
}

QHttpServerResponse ApiServer::handleSettingsPut(const QHttpServerRequest& request) {
    UserAccount actor;
    if (auto denied = authorize(request, UserRole::Administrator, &actor)) {
        return std::move(*denied);
    }
    std::optional<QHttpServerResponse> bodyError;
    const auto body = readJsonBody(request, &bodyError);
    if (!body) {
        return std::move(*bodyError);
    }

    AppSettings settings;

    // 로그인을 켜려면 로그인할 수 있는 관리자가 있어야 한다. 없으면 아무도 설정을 되돌릴 수 없다.
    const QJsonValue requireLogin = body->value("system").toObject().value("requireLogin");
    if (requireLogin.isBool() && requireLogin.toBool() && !settings.requireLogin()
        && !hasLoginAdministrator(m_registry->database()->users()->loadUsers())) {
        return errorResponse(Status::Conflict, "no_administrator",
                             "Add an enabled administrator with a password before requiring login");
    }
    // 녹화 폴더는 엔진 PC 의 경로다. 여기서 만들 수 있는지 확인한다.
    const QJsonValue root = body->value("storage").toObject().value("root");
    if (root.isString()) {
        const QString dir = QDir::fromNativeSeparators(root.toString().trimmed());
        if (!QDir::isAbsolutePath(dir) || !QDir().mkpath(dir)) {
            return errorResponse(Status::BadRequest, "invalid_storage_root",
                                 QString("Cannot use '%1' as the recording folder on the engine PC").arg(dir));
        }
    }

    QStringList changed;
    QString problem;
    if (!settings.applyEngineJson(*body, &changed, &problem)) {
        return errorResponse(Status::BadRequest, "invalid_request", problem);
    }
    settings.sync();

    bool restartRequired = false;
    for (const QString& name : std::as_const(changed)) {
        restartRequired = restartRequired || needsRestart(name);
    }
    const QJsonObject current = settings.engineJson();
    if (!changed.isEmpty()) {
        qInfo().noquote() << QString("API: settings changed by %1: %2%3")
                                 .arg(actor.username, changed.join(", "),
                                      restartRequired ? " (restart required)" : "");
        m_events->publish("settings.changed",
                          QJsonObject{{"settings", current},
                                      {"changed", QJsonArray::fromStringList(changed)},
                                      {"restartRequired", restartRequired}},
                          UserRole::Administrator);
    }
    return QHttpServerResponse(QJsonObject{
        {"settings", current},
        {"changed", QJsonArray::fromStringList(changed)},
        {"restartRequired", restartRequired},
    });
}

QHttpServerResponse ApiServer::handleStorage(const QHttpServerRequest& request) {
    if (auto denied = authorize(request, UserRole::Administrator)) {
        return std::move(*denied);
    }
    const QString root = AppSettings().storageRoot();

    // 폴더가 아직 없을 수 있다. 있는 조상 폴더가 놓인 드라이브를 찾는다.
    QDir probe(root);
    while (!probe.exists() && probe.cdUp()) {
    }
    const QStorageInfo recordVolume(probe.absolutePath());

    QJsonArray drives;
    const QList<QStorageInfo> volumes = QStorageInfo::mountedVolumes();
    for (const QStorageInfo& volume : volumes) {
        if (!volume.isValid() || !volume.isReady() || volume.bytesTotal() <= 0) {
            continue;
        }
        drives.append(QJsonObject{
            {"path", volume.rootPath()},
            {"name", volume.name()},
            {"fileSystem", QString::fromLatin1(volume.fileSystemType())},
            {"totalBytes", volume.bytesTotal()},
            {"freeBytes", volume.bytesAvailable()},
            {"recording", recordVolume.isValid() && volume.rootPath() == recordVolume.rootPath()},
        });
    }
    Database* database = m_registry->database();
    return QHttpServerResponse(QJsonObject{
        {"root", root},
        {"drives", drives},
        {"recordingCount", database->recordings()->recordingCount()},
        {"recordingBytes", database->recordings()->totalRecordingSize()},
    });
}

// --- 사용자 ---

QHttpServerResponse ApiServer::handleUserList(const QHttpServerRequest& request) {
    if (auto denied = authorize(request, UserRole::Administrator)) {
        return std::move(*denied);
    }
    QJsonArray items;
    const QList<UserAccount> users = m_registry->database()->users()->loadUsers();
    for (const UserAccount& user : users) {
        items.append(ApiJson::user(user));
    }
    return QHttpServerResponse(QJsonObject{{"items", items}});
}

QHttpServerResponse ApiServer::handleUserCreate(const QHttpServerRequest& request) {
    UserAccount actor;
    if (auto denied = authorize(request, UserRole::Administrator, &actor)) {
        return std::move(*denied);
    }
    std::optional<QHttpServerResponse> bodyError;
    const auto body = readJsonBody(request, &bodyError);
    if (!body) {
        return std::move(*bodyError);
    }

    const QString username = body->value("username").toString().trimmed();
    const QString password = body->value("password").toString();
    const QString role = body->value("role").toString("operator");
    if (!validUsername(username)) {
        return errorResponse(Status::BadRequest, "invalid_request",
                             "username must be 1 to 32 characters of letters, digits, '.', '_' or '-'");
    }
    if (!validRoleName(role)) {
        return errorResponse(Status::BadRequest, "invalid_request", "role must be administrator, operator or viewer");
    }
    if (password.size() < MIN_PASSWORD_LENGTH) {
        return errorResponse(Status::BadRequest, "password_too_short",
                             QString("password must be at least %1 characters").arg(MIN_PASSWORD_LENGTH));
    }
    Database* database = m_registry->database();
    if (nameTaken(database->users()->loadUsers(), username, QString())) {
        return errorResponse(Status::Conflict, "user_exists", QString("User '%1' already exists").arg(username));
    }

    UserAccount user;
    user.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    user.username = username;
    user.displayName = body->value("displayName").toString().trimmed();
    user.role = ApiJson::roleFromName(role);
    user.enabled = body->value("enabled").toBool(true);
    user.createdAt = QDateTime::currentDateTimeUtc();
    user.setPassword(password);
    if (!database->users()->saveUser(user)) {
        return errorResponse(Status::InternalServerError, "database_error", "Could not save the user");
    }
    qInfo().noquote() << QString("API: user added by %1: %2 (%3)").arg(actor.username, user.username, role);
    return QHttpServerResponse(ApiJson::user(user), Status::Created);
}

QHttpServerResponse ApiServer::handleUserUpdate(const QString& id, const QHttpServerRequest& request) {
    UserAccount actor;
    if (auto denied = authorize(request, UserRole::Administrator, &actor)) {
        return std::move(*denied);
    }
    std::optional<QHttpServerResponse> bodyError;
    const auto body = readJsonBody(request, &bodyError);
    if (!body) {
        return std::move(*bodyError);
    }
    Database* database = m_registry->database();
    const QList<UserAccount> users = database->users()->loadUsers();
    UserAccount user = findUser(users, id);
    if (!user.isValid()) {
        return errorResponse(Status::NotFound, "user_not_found", QString("User %1 does not exist").arg(id));
    }
    const bool wasLoginAdministrator = isLoginAdministrator(user);

    if (body->contains("username")) {
        const QString username = body->value("username").toString().trimmed();
        if (!validUsername(username)) {
            return errorResponse(Status::BadRequest, "invalid_request",
                                 "username must be 1 to 32 characters of letters, digits, '.', '_' or '-'");
        }
        if (nameTaken(users, username, id)) {
            return errorResponse(Status::Conflict, "user_exists", QString("User '%1' already exists").arg(username));
        }
        user.username = username;
    }
    if (body->contains("displayName")) {
        user.displayName = body->value("displayName").toString().trimmed();
    }
    if (body->contains("role")) {
        const QString role = body->value("role").toString();
        if (!validRoleName(role)) {
            return errorResponse(Status::BadRequest, "invalid_request", "role must be administrator, operator or viewer");
        }
        user.role = ApiJson::roleFromName(role);
    }
    if (body->contains("enabled")) {
        user.enabled = body->value("enabled").toBool(true);
    }
    const QString password = body->value("password").toString();
    if (!password.isEmpty()) {
        if (password.size() < MIN_PASSWORD_LENGTH) {
            return errorResponse(Status::BadRequest, "password_too_short",
                                 QString("password must be at least %1 characters").arg(MIN_PASSWORD_LENGTH));
        }
        user.setPassword(password);
    }

    // 로그인을 요구하는 동안에는 로그인할 수 있는 관리자가 한 명은 남아야 한다.
    if (AppSettings().requireLogin() && wasLoginAdministrator && !isLoginAdministrator(user)
        && !hasLoginAdministrator(users, id)) {
        return errorResponse(Status::Conflict, "last_admin",
                             "The last administrator cannot be disabled or demoted while login is required");
    }
    if (!database->users()->saveUser(user)) {
        return errorResponse(Status::InternalServerError, "database_error", "Could not save the user");
    }
    // 권한이나 비밀번호가 바뀌었을 수 있다. 그 사용자의 세션은 다시 로그인하게 한다(자기 자신은 빼고).
    if (id != actor.id) {
        m_auth->closeSessionsOf(id);
    }
    qInfo().noquote() << QString("API: user updated by %1: %2 (%3, %4)")
                             .arg(actor.username, user.username, ApiJson::roleName(user.role),
                                  user.enabled ? "enabled" : "disabled");
    return QHttpServerResponse(ApiJson::user(user));
}

QHttpServerResponse ApiServer::handleUserDelete(const QString& id, const QHttpServerRequest& request) {
    UserAccount actor;
    if (auto denied = authorize(request, UserRole::Administrator, &actor)) {
        return std::move(*denied);
    }
    Database* database = m_registry->database();
    const QList<UserAccount> users = database->users()->loadUsers();
    const UserAccount user = findUser(users, id);
    if (!user.isValid()) {
        return errorResponse(Status::NotFound, "user_not_found", QString("User %1 does not exist").arg(id));
    }
    if (id == actor.id) {
        return errorResponse(Status::Conflict, "cannot_delete_self", "You cannot delete the account you are logged in with");
    }
    if (AppSettings().requireLogin() && isLoginAdministrator(user) && !hasLoginAdministrator(users, id)) {
        return errorResponse(Status::Conflict, "last_admin",
                             "The last administrator cannot be deleted while login is required");
    }
    if (!database->users()->removeUser(id)) {
        return errorResponse(Status::InternalServerError, "database_error", "Could not delete the user");
    }
    m_auth->closeSessionsOf(id);
    qInfo().noquote() << QString("API: user deleted by %1: %2").arg(actor.username, user.username);
    return QHttpServerResponse(QJsonObject());
}

QHttpServerResponse ApiServer::handlePasswordChange(const QHttpServerRequest& request) {
    UserAccount actor;
    if (auto denied = authorize(request, UserRole::Viewer, &actor)) {
        return std::move(*denied);
    }
    std::optional<QHttpServerResponse> bodyError;
    const auto body = readJsonBody(request, &bodyError);
    if (!body) {
        return std::move(*bodyError);
    }
    Database* database = m_registry->database();
    // 세션에 든 복사본이 아니라 DB 의 지금 값을 본다. 계정 없이 들어온 세션(로컬 관리자)은 여기서 걸린다.
    UserAccount user = findUser(database->users()->loadUsers(), actor.id);
    if (!user.isValid()) {
        return errorResponse(Status::Conflict, "no_account", "This session is not logged in with a user account");
    }
    if (!user.checkPassword(body->value("oldPassword").toString())) {
        return errorResponse(Status::Forbidden, "invalid_credentials", "The current password is wrong");
    }
    const QString password = body->value("newPassword").toString();
    if (password.size() < MIN_PASSWORD_LENGTH) {
        return errorResponse(Status::BadRequest, "password_too_short",
                             QString("password must be at least %1 characters").arg(MIN_PASSWORD_LENGTH));
    }
    user.setPassword(password);
    if (!database->users()->saveUser(user)) {
        return errorResponse(Status::InternalServerError, "database_error", "Could not save the user");
    }
    qInfo().noquote() << QString("API: password changed by %1").arg(user.username);
    return QHttpServerResponse(QJsonObject());
}

// POST /notify/test { "url"?: "http(s)://...", "secret"?: "..." }  (관리자)
// 웹훅 주소로 시험 본문을 한 번 보내고 받는 쪽의 답을 기다렸다가 알려 준다 (최대 10초).
// url 이 없으면 저장된 notify/webhookUrl 로 보낸다. 설정 화면이 저장 전에 입력한 주소를 확인할 수 있게 url 을 받는다.
// secret 이 있으면 그 키로 서명하고(빈 문자열 = 서명 없음), 없으면 저장된 notify/webhookSecret 을 쓴다.
// 응답: { ok, httpStatus, error }. 전송이 실패해도 요청 자체는 200 이다 (실패는 ok = false 로 알린다).
QFuture<QHttpServerResponse> ApiServer::handleNotifyTest(const QHttpServerRequest& request) {
    auto promise = std::make_shared<QPromise<QHttpServerResponse>>();
    promise->start();
    QFuture<QHttpServerResponse> future = promise->future();
    const auto respond = [promise](QHttpServerResponse&& response) {
        promise->addResult(std::move(response));
        promise->finish();
    };

    if (auto denied = authorize(request, UserRole::Administrator)) {
        respond(std::move(*denied));
        return future;
    }
    if (!m_webhook) {
        respond(errorResponse(Status::NotFound, "not_available", "Event notification is not available in this engine"));
        return future;
    }
    QString url;
    QString secret;   // null = 저장된 키
    if (!request.body().trimmed().isEmpty()) {
        std::optional<QHttpServerResponse> bodyError;
        const auto body = readJsonBody(request, &bodyError);
        if (!body) {
            respond(std::move(*bodyError));
            return future;
        }
        url = body->value("url").toString().trimmed();
        if (body->contains("secret")) {
            secret = body->value("secret").toString();
            if (secret.isNull()) {
                secret = QString("");
            }
        }
    }
    if (url.isEmpty()) {
        url = AppSettings().webhookUrl();
    }
    const QUrl parsed(url);
    if (url.isEmpty() || !parsed.isValid() || parsed.host().isEmpty()
        || (parsed.scheme() != "http" && parsed.scheme() != "https")) {
        respond(errorResponse(Status::BadRequest, "invalid_request", "url must be an http(s) address (or set notify.webhookUrl first)"));
        return future;
    }
    m_webhook->sendTest(url, secret, [respond](bool ok, int httpStatus, const QString& error) {
        respond(QHttpServerResponse(QJsonObject{{"ok", ok}, {"httpStatus", httpStatus}, {"error", error}}));
    });
    return future;
}
