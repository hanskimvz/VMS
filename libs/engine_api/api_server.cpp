#include "api_server.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHttpHeaders>
#include <QHttpServerResponder>
#include <QHttpServerWebSocketUpgradeResponse>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslServer>
#include <QTcpServer>
#include <QUrlQuery>
#include <QWebSocket>

#include "api_json.h"
#include "app_settings.h"
#include "auth_manager.h"
#include "database.h"
#include "device_registry.h"
#include "discovery_service.h"
#include "event_channel.h"
#include "live_channel.h"
#include "playback_channel.h"
#include "playback_feed.h"
#include "stream_hub.h"
#include "local_interfaces.h"
#include "onvif_json.h"
#include "onvif_service.h"
#include "ptz_service.h"

#include <QPromise>

namespace {

using Status = QHttpServerResponse::StatusCode;
using Method = QHttpServerRequest::Method;

const char kApiPrefix[] = "/api/v1";
const char kEventsPath[] = "/api/v1/ws/events";
const char kLivePrefix[] = "/api/v1/ws/live/";
const char kPlaybackPrefix[] = "/api/v1/ws/playback/";
const char kWebSocketPrefix[] = "/api/v1/ws/";

// 목록 응답의 공통 모양. 지금은 한 번에 다 주므로 nextCursor 는 항상 null 이다.
QJsonObject listBody(const QJsonArray& items) {
    return QJsonObject{
        {"items", items},
        {"nextCursor", QJsonValue(QJsonValue::Null)},
    };
}

} // namespace

ApiServer::ApiServer(DeviceRegistry* registry, const Options& options, QObject* parent)
    : QObject(parent)
    , m_registry(registry)
    , m_options(options)
{
    m_auth = new AuthManager(m_registry->database()->users(), this);
    m_events = new EventChannel(this);
    connect(m_auth, &AuthManager::sessionClosed, m_events, &EventChannel::closeSession);
    m_onvif = new OnvifService(m_registry, this);
    m_ptz = new PtzService(m_registry, this);
    m_discovery = new DiscoveryService(m_events, this);

    registerRoutes();
    registerWebSocket();
    connectRegistry();
}

ApiServer::~ApiServer() {
    stop();
}

bool ApiServer::start() {
    if (m_tcp) {
        return true;
    }
    auto* tcp = new QTcpServer(this);
    const QHostAddress address = m_options.allowRemote ? QHostAddress(QHostAddress::Any)
                                                       : QHostAddress(QHostAddress::LocalHost);
    if (!tcp->listen(address, m_options.port)) {
        qCritical() << "API server: cannot listen on" << address.toString() << "port" << m_options.port
                    << ":" << tcp->errorString();
        delete tcp;
        return false;
    }
    if (!m_http.bind(tcp)) {
        qCritical() << "API server: cannot bind the HTTP server to the socket";
        delete tcp;
        return false;
    }
    m_tcp = tcp;
    m_uptime.start();
    if (!m_options.tlsCertFile.isEmpty() && !startTls(address)) {
        qWarning() << "API server: HTTPS is off. The HTTP port keeps working.";
    }
    if (!m_options.requireAuth) {
        if (m_options.allowRemote) {
            qWarning() << "API server: authentication is OFF and remote access is ON."
                       << "Anyone who can reach this port has administrator access.";
        } else {
            qInfo() << "API server: authentication is off (any local client is an administrator)";
        }
    }
    if (!m_options.webRoot.isEmpty()) {
        qInfo().noquote() << QString("API server: web UI at http://%1:%2/ (files: %3)")
            .arg(m_options.allowRemote ? QString("<this PC>") : address.toString()).arg(m_options.port)
            .arg(QDir::toNativeSeparators(m_options.webRoot));
    }
    qInfo().noquote() << QString("API server: http://%1:%2%3 (%4)")
        .arg(address.toString()).arg(m_options.port).arg(kApiPrefix)
        .arg(m_options.allowRemote ? "remote access allowed" : "local only");
    return true;
}

// 인증서와 키를 읽어 HTTPS 포트를 연다. 실패하면 이유를 로그에 남기고 false (HTTP 는 영향받지 않는다).
bool ApiServer::startTls(const QHostAddress& address) {
    if (!QSslSocket::supportsSsl()) {
        qCritical() << "API server: this Qt has no usable TLS backend (OpenSSL DLLs missing?)";
        return false;
    }
    QFile certFile(m_options.tlsCertFile);
    if (!certFile.open(QIODevice::ReadOnly)) {
        qCritical().noquote() << "API server: cannot read the certificate file"
                              << QDir::toNativeSeparators(m_options.tlsCertFile) << ":" << certFile.errorString();
        return false;
    }
    QList<QSslCertificate> chain;
    QSslKey key;
    const QString suffix = QFileInfo(m_options.tlsCertFile).suffix().toLower();
    if (suffix == "pfx" || suffix == "p12") {
        QSslCertificate certificate;
        QList<QSslCertificate> caCertificates;
        if (!QSslCertificate::importPkcs12(&certFile, &key, &certificate, &caCertificates,
                                           m_options.tlsKeyPassword.toUtf8())) {
            qCritical() << "API server: cannot read the PKCS#12 file (wrong password, or not a certificate with a key)";
            return false;
        }
        chain << certificate << caCertificates;
    } else {
        chain = QSslCertificate::fromData(certFile.readAll(), QSsl::Pem);
        QFile keyFile(m_options.tlsKeyFile);
        if (m_options.tlsKeyFile.isEmpty() || !keyFile.open(QIODevice::ReadOnly)) {
            qCritical().noquote() << "API server: cannot read the private key file"
                                  << (m_options.tlsKeyFile.isEmpty() ? QString("(--tls-key was not given)")
                                                                     : QDir::toNativeSeparators(m_options.tlsKeyFile));
            return false;
        }
        const QByteArray keyData = keyFile.readAll();
        for (const QSsl::KeyAlgorithm algorithm : {QSsl::Rsa, QSsl::Ec}) {
            key = QSslKey(keyData, algorithm, QSsl::Pem, QSsl::PrivateKey, m_options.tlsKeyPassword.toUtf8());
            if (!key.isNull()) {
                break;
            }
        }
    }
    if (chain.isEmpty() || chain.first().isNull()) {
        qCritical() << "API server: the certificate file holds no certificate";
        return false;
    }
    if (key.isNull()) {
        qCritical() << "API server: cannot read the private key (RSA or EC in PEM form; wrong password?)";
        return false;
    }
    const QSslCertificate& leaf = chain.first();
    if (QDateTime::currentDateTimeUtc() > leaf.expiryDate()) {
        qWarning().noquote() << "API server: the certificate expired on" << leaf.expiryDate().toString(Qt::ISODate);
    }

    QSslConfiguration configuration = QSslConfiguration::defaultConfiguration();
    configuration.setLocalCertificateChain(chain);
    configuration.setPrivateKey(key);
    configuration.setProtocol(QSsl::TlsV1_2OrLater);
    configuration.setPeerVerifyMode(QSslSocket::VerifyNone);   // 클라이언트 인증서는 요구하지 않는다

    auto* tls = new QSslServer(this);
    tls->setSslConfiguration(configuration);
    if (!tls->listen(address, m_options.tlsPort)) {
        qCritical() << "API server: cannot listen on" << address.toString() << "port" << m_options.tlsPort
                    << "(HTTPS):" << tls->errorString();
        delete tls;
        return false;
    }
    if (!m_http.bind(tls)) {
        qCritical() << "API server: cannot bind the HTTP server to the HTTPS socket";
        delete tls;
        return false;
    }
    m_tls = tls;
    // 핸드셰이크 실패는 여기서만 보인다(키가 인증서와 맞지 않을 때, 브라우저가 인증서를 거절했을 때).
    // 접속마다 나올 수 있으므로 처음 몇 번만 남긴다.
    connect(tls, &QSslServer::errorOccurred, this, [this](QSslSocket*, QAbstractSocket::SocketError error) {
        if (error != QAbstractSocket::RemoteHostClosedError && m_tlsErrorsLogged < 10) {
            ++m_tlsErrorsLogged;
            qWarning() << "API server: an HTTPS connection failed during the TLS handshake:" << error
                       << "(if every connection fails, the key may not belong to the certificate)";
        }
    });
    qInfo().noquote() << QString("API server: https://%1:%2/ (certificate: %3, valid until %4)")
        .arg(m_options.allowRemote ? QString("<this PC>") : address.toString()).arg(m_options.tlsPort)
        .arg(leaf.subjectInfo(QSslCertificate::CommonName).join(", "),
             leaf.expiryDate().toString(Qt::ISODate));
    return true;
}

void ApiServer::setStreamHub(StreamHub* hub) {
    m_hub = hub;
    if (hub && !m_live) {
        m_live = new LiveChannel(hub, this);
        connect(m_auth, &AuthManager::sessionClosed, m_live, &LiveChannel::closeSession);
    }
}

void ApiServer::setPlaybackFactory(std::function<PlaybackFeed*(const QString&, qint64, double)> factory) {
    m_playbackFactory = std::move(factory);
    if (m_playbackFactory && !m_playback) {
        m_playback = new PlaybackChannel(this);
        connect(m_auth, &AuthManager::sessionClosed, m_playback, &PlaybackChannel::closeSession);
    }
}

void ApiServer::stop() {
    m_events->closeAll();
    if (m_playback) {
        m_playback->closeAll();
    }
    if (m_live) {
        m_live->closeAll();
    }
    if (m_tcp) {
        m_tcp->close();
        m_tcp = nullptr;   // QHttpServer 가 bind 때 소유권을 가져갔다
    }
    if (m_tls) {
        m_tls->close();
        m_tls = nullptr;
    }
}

// ---------------------------------------------------------------------------------------------
// 등록
// ---------------------------------------------------------------------------------------------

void ApiServer::registerRoutes() {
    m_http.route("/api/v1/system/info", Method::Get, this,
        [this]() { return handleSystemInfo(); });
    m_http.route("/api/v1/system/status", Method::Get, this,
        [this](const QHttpServerRequest& request) { return handleSystemStatus(request); });

    m_http.route("/api/v1/auth/login", Method::Post, this,
        [this](const QHttpServerRequest& request) { return handleLogin(request); });
    m_http.route("/api/v1/auth/logout", Method::Post, this,
        [this](const QHttpServerRequest& request) { return handleLogout(request); });
    m_http.route("/api/v1/auth/me", Method::Get, this,
        [this](const QHttpServerRequest& request) { return handleMe(request); });

    m_http.route("/api/v1/cameras", Method::Get, this,
        [this](const QHttpServerRequest& request) { return handleCameraList(request); });
    m_http.route("/api/v1/cameras/<arg>", Method::Get, this,
        [this](const QString& id, const QHttpServerRequest& request) { return handleCamera(id, request); });

    m_http.route("/api/v1/cameras", Method::Post, this,
        [this](const QHttpServerRequest& request) { return handleCameraCreate(request); });
    m_http.route("/api/v1/cameras/<arg>", Method::Put, this,
        [this](const QString& id, const QHttpServerRequest& request) { return handleCameraUpdate(id, request); });
    m_http.route("/api/v1/cameras/<arg>", Method::Delete, this,
        [this](const QString& id, const QHttpServerRequest& request) { return handleCameraDelete(id, request); });

    m_http.route("/api/v1/cameras/<arg>/ptz", Method::Get, this,
        [this](const QString& id, const QHttpServerRequest& request) { return handlePtzStatus(id, request); });
    m_http.route("/api/v1/cameras/<arg>/ptz", Method::Post, this,
        [this](const QString& id, const QHttpServerRequest& request) { return handlePtzMove(id, request); });

    m_http.route("/api/v1/system/interfaces", Method::Get, this,
        [this](const QHttpServerRequest& request) { return handleInterfaces(request); });
    m_http.route("/api/v1/onvif/call", Method::Post, this,
        [this](const QHttpServerRequest& request) { return handleOnvifCall(request); });
    m_http.route("/api/v1/discovery", Method::Post, this,
        [this](const QHttpServerRequest& request) { return handleDiscoveryStart(request); });
    m_http.route("/api/v1/discovery/<arg>", Method::Get, this,
        [this](const QString& jobId, const QHttpServerRequest& request) { return handleDiscoveryStatus(jobId, request); });
    m_http.route("/api/v1/discovery/<arg>", Method::Delete, this,
        [this](const QString& jobId, const QHttpServerRequest& request) { return handleDiscoveryStop(jobId, request); });

    m_http.route("/api/v1/recordings/timeline", Method::Get, this,
        [this](const QHttpServerRequest& request) { return handleTimeline(request); });
    m_http.route("/api/v1/recordings", Method::Get, this,
        [this](const QHttpServerRequest& request) { return handleRecordings(request); });
    m_http.route("/api/v1/recordings/export", Method::Get, this,
        [this](const QHttpServerRequest& request, QHttpServerResponder& responder) {
            handleRecordingExport(request, responder);
        });
    m_http.route("/api/v1/recordings/<arg>/file", Method::Get, this,
        [this](const QString& id, const QHttpServerRequest& request, QHttpServerResponder& responder) {
            handleRecordingFile(id, request, responder);
        });
    m_http.route("/api/v1/search", Method::Post, this,
        [this](const QHttpServerRequest& request) { return handleSearch(request); });
    m_http.route("/api/v1/search/query", Method::Post, this,
        [this](const QHttpServerRequest& request) { return handleSearchQuery(request); });
    m_http.route("/api/v1/captures", Method::Get, this,
        [this](const QHttpServerRequest& request) { return handleCaptures(request); });
    m_http.route("/api/v1/captures/<arg>", Method::Get, this,
        [this](const QString& id, const QHttpServerRequest& request) { return handleCapture(id, request); });
    m_http.route("/api/v1/captures/<arg>/thumbnail", Method::Get, this,
        [this](const QString& id, const QHttpServerRequest& request, QHttpServerResponder& responder) {
            handleCaptureFile(id, true, request, responder);
        });
    m_http.route("/api/v1/captures/<arg>/image", Method::Get, this,
        [this](const QString& id, const QHttpServerRequest& request, QHttpServerResponder& responder) {
            handleCaptureFile(id, false, request, responder);
        });
    m_http.route("/api/v1/events", Method::Get, this,
        [this](const QHttpServerRequest& request) { return handleEvents(request); });
    m_http.route("/api/v1/events", Method::Post, this,
        [this](const QHttpServerRequest& request) { return handleEventCreate(request); });
    m_http.route("/api/v1/events/<arg>", Method::Delete, this,
        [this](const QString& id, const QHttpServerRequest& request) { return handleEventDelete(id, request); });

    m_http.route("/api/v1/settings", Method::Get, this,
        [this](const QHttpServerRequest& request) { return handleSettingsGet(request); });
    m_http.route("/api/v1/settings", Method::Put, this,
        [this](const QHttpServerRequest& request) { return handleSettingsPut(request); });
    m_http.route("/api/v1/notify/test", Method::Post, this,
        [this](const QHttpServerRequest& request) { return handleNotifyTest(request); });
    m_http.route("/api/v1/system/storage", Method::Get, this,
        [this](const QHttpServerRequest& request) { return handleStorage(request); });
    m_http.route("/api/v1/users", Method::Get, this,
        [this](const QHttpServerRequest& request) { return handleUserList(request); });
    m_http.route("/api/v1/users", Method::Post, this,
        [this](const QHttpServerRequest& request) { return handleUserCreate(request); });
    m_http.route("/api/v1/users/<arg>", Method::Put, this,
        [this](const QString& id, const QHttpServerRequest& request) { return handleUserUpdate(id, request); });
    m_http.route("/api/v1/users/<arg>", Method::Delete, this,
        [this](const QString& id, const QHttpServerRequest& request) { return handleUserDelete(id, request); });
    m_http.route("/api/v1/auth/password", Method::Put, this,
        [this](const QHttpServerRequest& request) { return handlePasswordChange(request); });

    // 맞는 경로가 없을 때도 오류 형식을 지킨다.
    // 웹 화면의 파일도 여기서 나간다 (handleOther).
    m_http.setMissingHandler(this, [this](const QHttpServerRequest& request, QHttpServerResponder& responder) {
        handleOther(request, responder);
    });
}

namespace {

QByteArray mimeTypeOf(const QString& suffix) {
    static const QHash<QString, QByteArray> types{
        {"html", "text/html; charset=utf-8"}, {"js", "text/javascript; charset=utf-8"},
        {"mjs", "text/javascript; charset=utf-8"}, {"css", "text/css; charset=utf-8"},
        {"json", "application/json"}, {"map", "application/json"}, {"txt", "text/plain; charset=utf-8"},
        {"svg", "image/svg+xml"}, {"png", "image/png"}, {"jpg", "image/jpeg"}, {"jpeg", "image/jpeg"},
        {"gif", "image/gif"}, {"webp", "image/webp"}, {"ico", "image/x-icon"},
        {"woff", "font/woff"}, {"woff2", "font/woff2"}, {"ttf", "font/ttf"}, {"wasm", "application/wasm"},
    };
    return types.value(suffix.toLower(), "application/octet-stream");
}

} // namespace

// 웹 화면(정적 파일). API 와 같은 포트로 내려주므로 화면은 같은 출처의 /api/v1 을 그대로 쓴다.
//   /                → index.html
//   /assets/x.js     → 그 파일. 없으면 404
//   /playback        → 파일이 아니라 화면 안의 경로(확장자 없음)다. index.html 을 주고 화면이 알아서 그린다
void ApiServer::handleOther(const QHttpServerRequest& request, QHttpServerResponder& responder) {
    const QString path = request.url().path();   // 퍼센트 인코딩이 풀린 값
    const auto notFound = [&]() {
        const QJsonObject body = ApiJson::error("not_found", QString("No such endpoint: %1").arg(path));
        responder.write(QJsonDocument(body).toJson(QJsonDocument::Compact), "application/json", Status::NotFound);
    };
    if (m_options.webRoot.isEmpty() || request.method() != Method::Get
        || path == "/api" || path.startsWith("/api/")) {
        notFound();
        return;
    }

    // 폴더 밖으로 나가는 경로를 막는다: 위로 올라가는 조각과 드라이브·역슬래시를 받지 않고,
    // 실제 경로(링크를 따라간 뒤)가 웹 폴더 안인지 한 번 더 본다.
    const QString root = QFileInfo(m_options.webRoot).canonicalFilePath();
    const QStringList parts = path.split('/', Qt::SkipEmptyParts);
    bool safe = !root.isEmpty();
    for (const QString& part : parts) {
        if (part == "." || part == ".." || part.contains('\\') || part.contains(':')) {
            safe = false;
        }
    }
    if (!safe) {
        notFound();
        return;
    }
    QFileInfo target(root + "/" + parts.join('/'));
    const bool looksLikeFile = !parts.isEmpty() && parts.last().contains('.');
    if (parts.isEmpty() || (!target.isFile() && !looksLikeFile)) {
        target = QFileInfo(root + "/index.html");
    }
    const QString resolved = target.canonicalFilePath();
    if (resolved.isEmpty() || !target.isFile() || !resolved.startsWith(root + "/")) {
        notFound();
        return;
    }
    auto file = std::make_unique<QFile>(resolved);
    if (!file->open(QIODevice::ReadOnly)) {
        notFound();
        return;
    }

    QHttpHeaders headers;
    headers.append(QHttpHeaders::WellKnownHeader::ContentType, mimeTypeOf(target.suffix()));
    headers.append(QHttpHeaders::WellKnownHeader::XContentTypeOptions, "nosniff");
    // 빌드가 이름에 해시를 붙인 파일(/assets/)은 내용이 바뀌면 이름도 바뀐다. 나머지(index.html)는 매번 확인하게 한다.
    headers.append(QHttpHeaders::WellKnownHeader::CacheControl,
                   path.startsWith("/assets/") ? "public, max-age=31536000, immutable" : "no-cache");
    responder.write(file.release(), headers, Status::Ok);
}

void ApiServer::registerWebSocket() {
    // 업그레이드 요청을 받아들일지 정한다. 여기서 거절하면 WebSocket 이 만들어지지 않는다.
    m_http.addWebSocketUpgradeVerifier(this, [this](const QHttpServerRequest& request) {
        const QString path = request.url().path();
        if (!path.startsWith(kWebSocketPrefix)) {
            return QHttpServerWebSocketUpgradeResponse::passToNext();
        }
        if (path != kEventsPath && !path.startsWith(kLivePrefix) && !path.startsWith(kPlaybackPrefix)) {
            return QHttpServerWebSocketUpgradeResponse::deny(404, "unknown websocket endpoint");
        }
        if (!m_auth->validate(request.query().queryItemValue("token"))) {
            return QHttpServerWebSocketUpgradeResponse::deny(401, "unauthorized");
        }
        return QHttpServerWebSocketUpgradeResponse::accept();
    });
    connect(&m_http, &QHttpServer::newWebSocketConnection, this, &ApiServer::onNewWebSocketConnection);
}

void ApiServer::onNewWebSocketConnection() {
    while (m_http.hasPendingWebSocketConnections()) {
        std::unique_ptr<QWebSocket> socket = m_http.nextPendingWebSocketConnection();
        if (!socket) {
            continue;
        }
        const QUrl url = socket->requestUrl();
        const QString token = QUrlQuery(url).queryItemValue("token");
        UserAccount user;
        // 검사는 업그레이드 때 이미 했지만, 그 사이에 로그아웃했을 수 있고 사용자 정보도 필요하다.
        const QString path = url.path();
        const bool live = path.startsWith(kLivePrefix);
        const bool playback = path.startsWith(kPlaybackPrefix);
        if ((path != kEventsPath && !live && !playback) || !m_auth->validate(token, &user)) {
            socket->close(QWebSocketProtocol::CloseCodePolicyViolated, "unauthorized");
            socket.release()->deleteLater();
            continue;
        }
        if (playback) {
            const QString cameraId = path.mid(static_cast<int>(strlen(kPlaybackPrefix)));
            const QUrlQuery query(url);
            const QDateTime start = ApiJson::parseTime(query.queryItemValue("start", QUrl::FullyDecoded));
            const QString speedText = query.queryItemValue("speed");
            const double speed = speedText.isEmpty() ? 1.0 : speedText.toDouble();
            if (user.role > UserRole::Operator) {   // 값이 클수록 권한이 낮다
                LiveChannel::reject(std::move(socket), "forbidden", "Playback needs the operator role");
            } else if (cameraId.isEmpty() || !start.isValid()) {
                LiveChannel::reject(std::move(socket), "bad_request", "cameraId and start (ISO 8601, UTC) are required");
            } else if (speed < 0.1 || speed > 32.0) {
                LiveChannel::reject(std::move(socket), "bad_request", "speed must be between 0.1 and 32");
            } else if (!m_playback) {
                LiveChannel::reject(std::move(socket), "playback_unavailable", "Playback is not enabled on this engine");
            } else if (PlaybackFeed* feed = m_playbackFactory(cameraId, start.toMSecsSinceEpoch(), speed)) {
                m_playback->addClient(std::move(socket), feed,
                                      QString("%1 @ %2").arg(cameraId, start.toUTC().toString(Qt::ISODate)), token);
            } else {
                LiveChannel::reject(std::move(socket), "too_many_playbacks", "Too many playback sessions");
            }
            continue;
        }
        if (live) {
            // 받아들인 뒤에 알리는 오류는 미디어 채널의 error 메시지로 보낸다(클라이언트가 코드를 읽을 수 있다).
            const QString cameraId = path.mid(static_cast<int>(strlen(kLivePrefix)));
            const QString stream = QUrlQuery(url).queryItemValue("stream");
            if (!m_registry->contains(cameraId)) {
                LiveChannel::reject(std::move(socket), "not_found", "No such camera");
            } else if (!stream.isEmpty() && stream != "main" && stream != "sub") {
                LiveChannel::reject(std::move(socket), "bad_request", "stream must be main or sub");
            } else if (!m_live) {
                LiveChannel::reject(std::move(socket), "stream_unavailable", "Live relay is not enabled on this engine");
            } else {
                const bool sub = stream == "sub";
                if (m_streamDemand && !m_streamDemand(cameraId, sub)) {
                    LiveChannel::reject(std::move(socket), "stream_unavailable", "The engine cannot open this stream right now");
                } else {
                    m_live->addClient(std::move(socket), StreamHub::key(cameraId, sub), token);
                }
            }
            continue;
        }
        m_events->addClient(std::move(socket), user, token);
    }
}

void ApiServer::connectRegistry() {
    connect(m_registry, &DeviceRegistry::cameraAdded, this, [this](const QString& id) {
        const CameraInfo info = m_registry->getCamera(id);
        m_events->publish("camera.added", ApiJson::camera(info, true), ApiJson::camera(info, false));
    });
    connect(m_registry, &DeviceRegistry::cameraUpdated, this, [this](const QString& id) {
        const CameraInfo info = m_registry->getCamera(id);
        m_events->publish("camera.updated", ApiJson::camera(info, true), ApiJson::camera(info, false));
    });
    connect(m_registry, &DeviceRegistry::cameraRemoved, this, [this](const QString& id) {
        m_events->publish("camera.removed", QJsonObject{{"id", id}});
    });
    connect(m_registry, &DeviceRegistry::cameraStatusChanged, this, [this](const QString& id, CameraStatus) {
        m_events->publish("camera.status", ApiJson::cameraStatus(m_registry->getCamera(id)));
    });
}

// ---------------------------------------------------------------------------------------------
// 공통
// ---------------------------------------------------------------------------------------------

QString ApiServer::bearerToken(const QHttpServerRequest& request) {
    const QByteArray header = request.value("Authorization").trimmed();
    if (header.size() > 7 && header.left(7).toLower() == "bearer ") {
        return QString::fromLatin1(header.mid(7).trimmed());
    }
    return QString();
}

QHttpServerResponse ApiServer::errorResponse(Status status, const QString& code, const QString& message) {
    return QHttpServerResponse(ApiJson::error(code, message), status);
}

std::optional<QHttpServerResponse> ApiServer::authorize(const QHttpServerRequest& request, UserRole minimumRole,
                                                        UserAccount* user, QString* token) {
    return authorizeToken(bearerToken(request), minimumRole, user, token);
}

std::optional<QHttpServerResponse> ApiServer::authorizeDownload(const QHttpServerRequest& request, UserRole minimumRole) {
    QString value = bearerToken(request);
    if (value.isEmpty()) {
        value = request.query().queryItemValue("token");
    }
    return authorizeToken(value, minimumRole, nullptr, nullptr);
}

std::optional<QHttpServerResponse> ApiServer::authorizeToken(const QString& value, UserRole minimumRole,
                                                             UserAccount* user, QString* token) {
    UserAccount account;
    if (!m_auth->validate(value, &account)) {
        return errorResponse(Status::Unauthorized, "unauthorized", "Missing, invalid or expired token");
    }
    // UserRole 은 값이 작을수록 권한이 크다.
    if (account.role > minimumRole) {
        return errorResponse(Status::Forbidden, "forbidden",
            QString("This request needs the %1 role").arg(ApiJson::roleName(minimumRole)));
    }
    if (user) {
        *user = account;
    }
    if (token) {
        *token = value;
    }
    return std::nullopt;
}

// ---------------------------------------------------------------------------------------------
// 시스템, 인증
// ---------------------------------------------------------------------------------------------

QHttpServerResponse ApiServer::handleSystemInfo() {
    const AppSettings settings;
    return QHttpServerResponse(QJsonObject{
        {"name", settings.systemName()},
        {"version", QCoreApplication::applicationVersion()},
        {"apiVersion", API_VERSION},
        {"requireLogin", settings.requireLogin()},
    });
}

QHttpServerResponse ApiServer::handleSystemStatus(const QHttpServerRequest& request) {
    if (auto denied = authorize(request, UserRole::Administrator)) {
        return std::move(*denied);
    }
    QJsonObject status{
        {"version", QCoreApplication::applicationVersion()},
        {"uptimeSec", m_uptime.elapsed() / 1000},
        {"clients", m_events->clientCount()},
        {"sessions", m_auth->sessionCount()},
        {"cameraCount", m_registry->cameraCount()},
    };
    if (m_statusProvider) {
        const QJsonObject extra = m_statusProvider();
        for (auto it = extra.constBegin(); it != extra.constEnd(); ++it) {
            status.insert(it.key(), it.value());
        }
    }
    return QHttpServerResponse(status);
}

QHttpServerResponse ApiServer::handleLogin(const QHttpServerRequest& request) {
    const QByteArray body = request.body().trimmed();
    QString token;
    UserAccount user;

    if (body.isEmpty()) {
        // 계정 없는 로그인. 인증을 켜면 "로그인 요구"가 꺼져 있고 같은 PC 에서 온 요청일 때만 된다.
        if (m_options.requireAuth && (!request.remoteAddress().isLoopback() || AppSettings().requireLogin())) {
            return errorResponse(Status::Unauthorized, "invalid_credentials", "Username and password are required");
        }
        token = m_auth->loginLocalAdministrator(&user);
    } else {
        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(body, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            return errorResponse(Status::BadRequest, "invalid_request", "Body must be a JSON object");
        }
        const QJsonObject json = document.object();
        const QString username = json.value("username").toString();
        const QString password = json.value("password").toString();
        if (username.trimmed().isEmpty()) {
            return errorResponse(Status::BadRequest, "invalid_request", "username is required");
        }
        switch (m_auth->login(username, password, &token, &user)) {
        case AuthManager::LoginResult::Ok:
            break;
        case AuthManager::LoginResult::Locked:
            return errorResponse(Status::Unauthorized, "login_locked", "Too many failed attempts, try again later");
        case AuthManager::LoginResult::InvalidCredentials:
            return errorResponse(Status::Unauthorized, "invalid_credentials", "Wrong username or password");
        }
    }

    return QHttpServerResponse(QJsonObject{
        {"token", token},
        {"expiresAt", ApiJson::time(m_auth->expiresAt(token))},
        {"user", ApiJson::user(user)},
    });
}

QHttpServerResponse ApiServer::handleLogout(const QHttpServerRequest& request) {
    QString token;
    if (auto denied = authorize(request, UserRole::Viewer, nullptr, &token)) {
        return std::move(*denied);
    }
    m_auth->logout(token);
    return QHttpServerResponse(QJsonObject());
}

QHttpServerResponse ApiServer::handleMe(const QHttpServerRequest& request) {
    UserAccount user;
    if (auto denied = authorize(request, UserRole::Viewer, &user)) {
        return std::move(*denied);
    }
    return QHttpServerResponse(ApiJson::user(user));
}

// ---------------------------------------------------------------------------------------------
// 카메라
// ---------------------------------------------------------------------------------------------

QHttpServerResponse ApiServer::handleCameraList(const QHttpServerRequest& request) {
    UserAccount user;
    if (auto denied = authorize(request, UserRole::Viewer, &user)) {
        return std::move(*denied);
    }
    QJsonArray items;
    const QList<CameraInfo> cameras = m_registry->getAllCameras();
    for (const CameraInfo& info : cameras) {
        items.append(ApiJson::camera(info, user.isAdministrator()));
    }
    return QHttpServerResponse(listBody(items));
}

QHttpServerResponse ApiServer::handleCamera(const QString& id, const QHttpServerRequest& request) {
    UserAccount user;
    if (auto denied = authorize(request, UserRole::Viewer, &user)) {
        return std::move(*denied);
    }
    if (!m_registry->contains(id)) {
        return errorResponse(Status::NotFound, "camera_not_found", QString("Camera %1 does not exist").arg(id));
    }
    return QHttpServerResponse(ApiJson::camera(m_registry->getCamera(id), user.isAdministrator()));
}

std::optional<QJsonObject> ApiServer::readJsonBody(const QHttpServerRequest& request,
                                                   std::optional<QHttpServerResponse>* error) {
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(request.body(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        *error = errorResponse(Status::BadRequest, "invalid_request", "Body must be a JSON object");
        return std::nullopt;
    }
    return document.object();
}

// 카메라를 바꾸면 DeviceRegistry 가 시그널을 내고, 그것을 받은 쪽이 나머지를 한다:
// RecordManager 는 녹화 세션을 만들거나 다시 만들거나 없애고, 이 서버는 camera.* 이벤트를 클라이언트에 보낸다.
// 그래서 핸들러는 등록부만 고치면 된다. 응답이 나갈 때는 DB 에도 이미 반영되어 있다.

QHttpServerResponse ApiServer::handleCameraCreate(const QHttpServerRequest& request) {
    if (auto denied = authorize(request, UserRole::Administrator)) {
        return std::move(*denied);
    }
    std::optional<QHttpServerResponse> bodyError;
    const std::optional<QJsonObject> json = readJsonBody(request, &bodyError);
    if (!json) {
        return std::move(*bodyError);
    }

    CameraInfo info;
    const QString problem = ApiJson::applyCameraWrite(info, *json);
    if (!problem.isEmpty()) {
        return errorResponse(Status::BadRequest, "invalid_request", problem);
    }
    info.id.clear();   // id 는 등록부가 정한다
    const QString id = m_registry->addCamera(info);
    qInfo().noquote() << QString("API: camera added: %1 (%2)").arg(info.name, id);
    return QHttpServerResponse(ApiJson::camera(m_registry->getCamera(id), true), Status::Created);
}

QHttpServerResponse ApiServer::handleCameraUpdate(const QString& id, const QHttpServerRequest& request) {
    if (auto denied = authorize(request, UserRole::Administrator)) {
        return std::move(*denied);
    }
    if (!m_registry->contains(id)) {
        return errorResponse(Status::NotFound, "camera_not_found", QString("Camera %1 does not exist").arg(id));
    }
    std::optional<QHttpServerResponse> bodyError;
    const std::optional<QJsonObject> json = readJsonBody(request, &bodyError);
    if (!json) {
        return std::move(*bodyError);
    }

    const CameraInfo before = m_registry->getCamera(id);
    CameraInfo after = before;
    const QString problem = ApiJson::applyCameraWrite(after, *json);
    if (!problem.isEmpty()) {
        return errorResponse(Status::BadRequest, "invalid_request", problem);
    }
    // 달라진 것이 없으면 건드리지 않는다. updateCamera 는 스트림 상태를 지우고 녹화 세션을 다시 만들기 때문에,
    // 같은 내용을 다시 저장하는 것만으로 녹화가 한 번 끊긴다.
    const bool changed = ApiJson::cameraWrite(before, true) != ApiJson::cameraWrite(after, true);
    if (changed) {
        m_registry->updateCamera(after);
        qInfo().noquote() << QString("API: camera updated: %1 (%2)").arg(after.name, id);
    }
    return QHttpServerResponse(ApiJson::camera(m_registry->getCamera(id), true));
}

QHttpServerResponse ApiServer::handleCameraDelete(const QString& id, const QHttpServerRequest& request) {
    if (auto denied = authorize(request, UserRole::Administrator)) {
        return std::move(*denied);
    }
    if (!m_registry->contains(id)) {
        return errorResponse(Status::NotFound, "camera_not_found", QString("Camera %1 does not exist").arg(id));
    }
    const QString name = m_registry->getCamera(id).name;
    m_registry->removeCamera(id);
    qInfo().noquote() << QString("API: camera removed: %1 (%2)").arg(name, id);
    return QHttpServerResponse(QJsonObject());
}

// ---------------------------------------------------------------------------------------------
// ONVIF, 장치 검색
// ---------------------------------------------------------------------------------------------

QHttpServerResponse ApiServer::handleInterfaces(const QHttpServerRequest& request) {
    if (auto denied = authorize(request, UserRole::Administrator)) {
        return std::move(*denied);
    }
    QJsonArray items;
    for (const LocalInterface& li : discoveryInterfaces()) {
        items.append(QJsonObject{
            {"address", li.address.toString()},
            {"name", li.iface.humanReadableName()},
            {"label", li.label()},
            {"prefixLength", li.prefixLength},
        });
    }
    return QHttpServerResponse(listBody(items));
}

QFuture<QHttpServerResponse> ApiServer::handleOnvifCall(const QHttpServerRequest& request) {
    // 응답은 카메라가 답한 뒤에 채운다. shared_ptr 인 것은 std::function 에 담으려면 복사할 수 있어야 해서다.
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
    std::optional<QHttpServerResponse> bodyError;
    const std::optional<QJsonObject> json = readJsonBody(request, &bodyError);
    if (!json) {
        respond(std::move(*bodyError));
        return future;
    }
    m_onvif->call(*json, [respond](int httpStatus, const QJsonObject& body) {
        respond(QHttpServerResponse(body, static_cast<Status>(httpStatus)));
    });
    return future;
}

QFuture<QHttpServerResponse> ApiServer::handlePtzStatus(const QString& id, const QHttpServerRequest& request) {
    auto promise = std::make_shared<QPromise<QHttpServerResponse>>();
    promise->start();
    QFuture<QHttpServerResponse> future = promise->future();
    const auto respond = [promise](QHttpServerResponse&& response) {
        promise->addResult(std::move(response));
        promise->finish();
    };

    if (auto denied = authorize(request, UserRole::Operator)) {
        respond(std::move(*denied));
        return future;
    }
    m_ptz->status(id, [respond](int httpStatus, const QJsonObject& body) {
        respond(QHttpServerResponse(body, static_cast<Status>(httpStatus)));
    });
    return future;
}

// 본문: { "action": "up" | "down" | "left" | "right" | "upLeft" | "upRight" | "downLeft" | "downRight"
//                   | "zoomIn" | "zoomOut" | "stop",  "speed": 0.05 ~ 1 (기본 0.5) }
QFuture<QHttpServerResponse> ApiServer::handlePtzMove(const QString& id, const QHttpServerRequest& request) {
    auto promise = std::make_shared<QPromise<QHttpServerResponse>>();
    promise->start();
    QFuture<QHttpServerResponse> future = promise->future();
    const auto respond = [promise](QHttpServerResponse&& response) {
        promise->addResult(std::move(response));
        promise->finish();
    };

    if (auto denied = authorize(request, UserRole::Operator)) {
        respond(std::move(*denied));
        return future;
    }
    std::optional<QHttpServerResponse> bodyError;
    const std::optional<QJsonObject> json = readJsonBody(request, &bodyError);
    if (!json) {
        respond(std::move(*bodyError));
        return future;
    }
    PtzAction action = PtzAction::Stop;
    if (!OnvifJson::ptzActionFromName(json->value("action").toString(), &action)) {
        respond(errorResponse(Status::BadRequest, "invalid_request", "action is not a PTZ action"));
        return future;
    }
    m_ptz->move(id, action, static_cast<float>(json->value("speed").toDouble(0.5)),
                [respond](int httpStatus, const QJsonObject& body) {
        respond(QHttpServerResponse(body, static_cast<Status>(httpStatus)));
    });
    return future;
}

QHttpServerResponse ApiServer::handleDiscoveryStart(const QHttpServerRequest& request) {
    if (auto denied = authorize(request, UserRole::Administrator)) {
        return std::move(*denied);
    }
    // 본문은 전부 선택이다. 비어 있으면 시스템 설정대로 검색한다.
    QJsonObject json;
    if (!request.body().trimmed().isEmpty()) {
        std::optional<QHttpServerResponse> bodyError;
        const std::optional<QJsonObject> parsed = readJsonBody(request, &bodyError);
        if (!parsed) {
            return std::move(*bodyError);
        }
        json = *parsed;
    }
    QString errorCode;
    QString errorMessage;
    const QString jobId = m_discovery->start(json, &errorCode, &errorMessage);
    if (jobId.isEmpty()) {
        const Status status = (errorCode == "too_many_requests") ? Status::TooManyRequests : Status::BadRequest;
        return errorResponse(status, errorCode, errorMessage);
    }
    return QHttpServerResponse(QJsonObject{{"jobId", jobId}}, Status::Accepted);
}

QHttpServerResponse ApiServer::handleDiscoveryStatus(const QString& jobId, const QHttpServerRequest& request) {
    if (auto denied = authorize(request, UserRole::Administrator)) {
        return std::move(*denied);
    }
    const QJsonObject status = m_discovery->status(jobId);
    if (status.isEmpty()) {
        return errorResponse(Status::NotFound, "discovery_not_found", QString("Discovery job %1 does not exist").arg(jobId));
    }
    return QHttpServerResponse(status);
}

QHttpServerResponse ApiServer::handleDiscoveryStop(const QString& jobId, const QHttpServerRequest& request) {
    if (auto denied = authorize(request, UserRole::Administrator)) {
        return std::move(*denied);
    }
    if (!m_discovery->stop(jobId)) {
        return errorResponse(Status::NotFound, "discovery_not_found", QString("Discovery job %1 does not exist").arg(jobId));
    }
    return QHttpServerResponse(QJsonObject());
}

// ---------------------------------------------------------------------------------------------
// 녹화, 이벤트
// ---------------------------------------------------------------------------------------------

namespace {

// cameraId, from, to 를 읽는다. 문제가 있으면 오류 메시지를 돌려준다.
QString readRangeQuery(const QHttpServerRequest& request, QString* cameraId, QDateTime* from, QDateTime* to) {
    const QUrlQuery query = request.query();
    *cameraId = query.queryItemValue("cameraId");
    // '+' 는 QUrlQuery 가 그대로 두므로 시간대 "+09:00" 도 읽힌다.
    *from = ApiJson::parseTime(query.queryItemValue("from", QUrl::FullyDecoded));
    *to = ApiJson::parseTime(query.queryItemValue("to", QUrl::FullyDecoded));
    if (cameraId->isEmpty()) {
        return "cameraId is required";
    }
    if (!from->isValid() || !to->isValid()) {
        return "from and to are required (ISO 8601, UTC)";
    }
    if (*to <= *from) {
        return "to must be later than from";
    }
    return QString();
}

} // namespace

QHttpServerResponse ApiServer::handleRecordings(const QHttpServerRequest& request) {
    if (auto denied = authorize(request, UserRole::Operator)) {
        return std::move(*denied);
    }
    QString cameraId;
    QDateTime from, to;
    const QString problem = readRangeQuery(request, &cameraId, &from, &to);
    if (!problem.isEmpty()) {
        return errorResponse(Status::BadRequest, "invalid_time_range", problem);
    }
    QJsonArray items;
    const QList<RecordingInfo> recordings = m_registry->database()->recordings()->searchRecordings(cameraId, from, to);
    for (const RecordingInfo& info : recordings) {
        items.append(ApiJson::recording(info));
    }
    return QHttpServerResponse(listBody(items));
}

namespace {
// 파일의 한 구간만 보이는 읽기 전용 장치(Range 응답용). 파일 객체를 넘겨받아 함께 지운다.
class FileSlice : public QIODevice {
public:
    FileSlice(QFile* file, qint64 offset, qint64 length) : m_file(file), m_offset(offset), m_length(length) {
        m_file->setParent(this);
        open(QIODevice::ReadOnly);
    }
    bool isSequential() const override { return false; }
    qint64 size() const override { return m_length; }

protected:
    qint64 readData(char* data, qint64 maxSize) override {
        const qint64 left = m_length - pos();
        if (left <= 0) {
            return 0;
        }
        if (!m_file->seek(m_offset + pos())) {
            return -1;
        }
        return m_file->read(data, qMin(maxSize, left));
    }
    qint64 writeData(const char*, qint64) override { return -1; }

private:
    QFile* m_file;
    const qint64 m_offset;
    const qint64 m_length;
};
} // namespace

// 닫힌 세그먼트 파일(MKV)을 그대로 내려보낸다. 파일은 수백 MB 일 수 있으므로 한꺼번에 읽지 않고
// QFile 을 responder 에 맡긴다(Qt 가 소켓이 비는 대로 조각내어 읽어 보낸다).
void ApiServer::handleRecordingFile(const QString& id, const QHttpServerRequest& request, QHttpServerResponder& responder) {
    if (auto denied = authorizeDownload(request, UserRole::Operator)) {
        responder.sendResponse(*denied);
        return;
    }
    const RecordingInfo info = m_registry->database()->recordings()->getRecording(id);
    if (info.id.isEmpty()) {
        responder.sendResponse(errorResponse(Status::NotFound, "recording_not_found",
                                             QString("Recording %1 does not exist").arg(id)));
        return;
    }
    if (!info.endTime.isValid()) {
        // 쓰는 중인 MKV 는 끝이 맺어지지 않아 그대로 주면 깨진 파일이 된다.
        responder.sendResponse(errorResponse(Status::Conflict, "recording_in_progress",
                                             "This segment is still being recorded. Try again after it is closed"));
        return;
    }
    auto file = std::make_unique<QFile>(info.filePath);
    if (!file->open(QIODevice::ReadOnly)) {
        responder.sendResponse(errorResponse(Status::Gone, "file_missing",
                                             "The recording file is no longer on the engine PC"));
        return;
    }

    const QString fileName = downloadFileName(info.cameraId, info.startTime);

    QHttpHeaders headers;
    headers.append(QHttpHeaders::WellKnownHeader::ContentType, "video/x-matroska");
    headers.append(QHttpHeaders::WellKnownHeader::ContentDisposition, QString("attachment; filename=\"%1\"").arg(fileName));
    headers.append(QHttpHeaders::WellKnownHeader::AcceptRanges, "bytes");

    // 이어 받기: "Range: bytes=a-b" / "a-" / "-n" 하나만 받는다. 여러 범위나 다른 단위는 무시하고 전체를 보낸다.
    const qint64 size = file->size();
    const QByteArray rangeHeader = request.value("Range").trimmed().toLower();
    if (rangeHeader.startsWith("bytes=") && !rangeHeader.contains(',')) {
        const QByteArray spec = rangeHeader.mid(6).trimmed();
        const int dash = spec.indexOf('-');
        bool okFirst = false, okLast = false;
        const qint64 first = spec.left(dash).trimmed().toLongLong(&okFirst);
        const qint64 last = spec.mid(dash + 1).trimmed().toLongLong(&okLast);
        qint64 start = -1, end = -1;
        if (dash > 0 && okFirst) {
            start = first;
            end = okLast ? qMin(last, size - 1) : size - 1;
        } else if (dash == 0 && okLast && last > 0) {
            start = qMax<qint64>(0, size - last);   // 끝에서 n 바이트
            end = size - 1;
        }
        if (dash >= 0 && (start >= 0 || okFirst || okLast)) {
            if (start < 0 || start >= size || end < start) {
                QHttpHeaders rangeError;
                rangeError.append(QHttpHeaders::WellKnownHeader::ContentRange, QString("bytes */%1").arg(size));
                responder.write(rangeError, Status::RequestRangeNotSatisfiable);
                return;
            }
            auto* slice = new FileSlice(file.release(), start, end - start + 1);
            headers.append(QHttpHeaders::WellKnownHeader::ContentRange, QString("bytes %1-%2/%3").arg(start).arg(end).arg(size));
            qInfo().noquote() << QString("Recording download: %1 (%2, bytes %3-%4 of %5)").arg(id, fileName).arg(start).arg(end).arg(size);
            responder.write(slice, headers, Status::PartialContent);   // responder 가 넘겨받아 다 보낸 뒤 지운다
            return;
        }
    }
    qInfo().noquote() << QString("Recording download: %1 (%2, %3 MB)")
                             .arg(id, fileName).arg(size / (1024.0 * 1024.0), 0, 'f', 1);
    responder.write(file.release(), headers, Status::Ok);   // responder 가 파일을 넘겨받아 다 보낸 뒤 닫고 지운다
}

// 파일 이름: <카메라 이름>_<시작 시각(엔진 PC 의 지역 시각)>.mkv. 헤더에 넣으므로 ASCII 만 남긴다.
QString ApiServer::downloadFileName(const QString& cameraId, const QDateTime& startTime) const {
    const QString cameraName = m_registry->contains(cameraId) ? m_registry->getCamera(cameraId).name : QString();
    QString safeName;
    for (const QChar ch : cameraName) {
        safeName += (ch.unicode() < 128 && (ch.isLetterOrNumber() || ch == '-' || ch == '.')) ? ch : QChar('_');
    }
    if (safeName.isEmpty()) {
        safeName = "camera";
    }
    return QString("%1_%2.mkv").arg(safeName, startTime.toLocalTime().toString("yyyyMMdd_HHmmss"));
}

namespace {
// 다 보낸 뒤(또는 받는 쪽이 끊은 뒤) responder 가 이 객체를 지울 때 임시 파일도 지운다.
class TemporaryClipFile : public QFile {
public:
    using QFile::QFile;
    ~TemporaryClipFile() override {
        close();
        remove();
    }
};
} // namespace

// 구간 클립. 만드는 데 몇 초 걸릴 수 있으므로 응답을 붙잡아 두었다가(responder 를 옮겨 둔다)
// 작업 스레드가 임시 파일을 다 만든 뒤에 그 파일을 내려보낸다. 메인 스레드는 그동안 막히지 않는다.
void ApiServer::handleRecordingExport(const QHttpServerRequest& request, QHttpServerResponder& responder) {
    if (auto denied = authorizeDownload(request, UserRole::Operator)) {
        responder.sendResponse(*denied);
        return;
    }
    if (!m_clipExporter) {
        responder.sendResponse(errorResponse(Status::NotFound, "not_available", "Clip export is not available on this engine"));
        return;
    }
    const QUrlQuery query = request.query();
    const QString cameraId = query.queryItemValue("cameraId");
    const QDateTime from = ApiJson::parseTime(query.queryItemValue("from", QUrl::FullyDecoded));
    const QDateTime to = ApiJson::parseTime(query.queryItemValue("to", QUrl::FullyDecoded));
    if (cameraId.isEmpty()) {
        responder.sendResponse(errorResponse(Status::BadRequest, "bad_request", "cameraId is required"));
        return;
    }
    if (!from.isValid() || !to.isValid() || to <= from) {
        responder.sendResponse(errorResponse(Status::BadRequest, "invalid_time_range",
                                             "from and to are required (ISO 8601, UTC), to later than from"));
        return;
    }

    auto pending = std::make_shared<QHttpServerResponder>(std::move(responder));
    const QPointer<ApiServer> self(this);
    m_clipExporter(cameraId, from.toMSecsSinceEpoch(), to.toMSecsSinceEpoch(),
        [self, pending, cameraId](const ClipResult& result) {
            if (!self) {
                QFile::remove(result.filePath);
                return;
            }
            if (!result.ok) {
                pending->sendResponse(self->errorResponse(static_cast<Status>(result.httpStatus), result.errorCode, result.errorMessage));
                return;
            }
            auto file = std::make_unique<TemporaryClipFile>(result.filePath);
            if (!file->open(QIODevice::ReadOnly)) {
                pending->sendResponse(self->errorResponse(Status::InternalServerError, "export_failed", "cannot read the clip that was made"));
                return;
            }
            const QDateTime start = QDateTime::fromMSecsSinceEpoch(result.startMs).toUTC();
            const QDateTime end = QDateTime::fromMSecsSinceEpoch(result.endMs).toUTC();
            QHttpHeaders headers;
            headers.append(QHttpHeaders::WellKnownHeader::ContentType, "video/x-matroska");
            headers.append(QHttpHeaders::WellKnownHeader::ContentDisposition,
                           QString("attachment; filename=\"%1\"").arg(self->downloadFileName(cameraId, start)));
            headers.append("X-Clip-Start", ApiJson::time(start).toString());
            headers.append("X-Clip-End", ApiJson::time(end).toString());
            pending->write(file.release(), headers, Status::Ok);   // 다 보낸 뒤 파일 객체를 지우고, 그때 임시 파일도 지워진다
        });
}

// 카메라별 녹화 구간. 세그먼트 사이가 TIMELINE_MERGE_MS 이하면 이어진 것으로 보고 합친다
// (세그먼트는 키프레임에서 나뉘므로 실제로는 빈틈이 없다). 녹화 중인 세그먼트의 끝은 지금이다.
QHttpServerResponse ApiServer::handleTimeline(const QHttpServerRequest& request) {
    if (auto denied = authorize(request, UserRole::Operator)) {
        return std::move(*denied);
    }
    constexpr qint64 TIMELINE_MERGE_MS = 2000;
    const QUrlQuery query = request.query();
    const QStringList cameraIds = query.queryItemValue("cameraIds").split(',', Qt::SkipEmptyParts);
    const QDateTime from = ApiJson::parseTime(query.queryItemValue("from", QUrl::FullyDecoded));
    const QDateTime to = ApiJson::parseTime(query.queryItemValue("to", QUrl::FullyDecoded));
    if (cameraIds.isEmpty() || cameraIds.size() > 64) {
        return errorResponse(Status::BadRequest, "bad_request", "cameraIds is required (comma separated, at most 64)");
    }
    if (!from.isValid() || !to.isValid() || to <= from) {
        return errorResponse(Status::BadRequest, "invalid_time_range", "from and to are required (ISO 8601, UTC), to later than from");
    }

    const QDateTime now = QDateTime::currentDateTimeUtc();
    QJsonObject body;
    for (const QString& cameraId : cameraIds) {
        QJsonArray ranges;
        QDateTime rangeStart, rangeEnd;
        const auto flush = [&]() {
            if (rangeStart.isValid()) {
                ranges.append(QJsonObject{{"start", ApiJson::time(rangeStart)}, {"end", ApiJson::time(rangeEnd)}});
            }
        };
        const QList<RecordingInfo> recordings = m_registry->database()->recordings()->searchRecordings(cameraId, from, to);
        for (const RecordingInfo& info : recordings) {
            const QDateTime start = info.startTime.toUTC();
            const QDateTime end = info.endTime.isValid() ? info.endTime.toUTC() : now;
            if (rangeStart.isValid() && rangeEnd.msecsTo(start) <= TIMELINE_MERGE_MS) {
                rangeEnd = qMax(rangeEnd, end);
            } else {
                flush();
                rangeStart = start;
                rangeEnd = end;
            }
        }
        flush();
        body.insert(cameraId, ranges);
    }
    return QHttpServerResponse(body);
}

// 주기 캡처 목록. cameraId 를 빼면 모든 카메라. 최근 것부터 준다(검색 화면과 "방금 찍힌 것" 확인용).
QHttpServerResponse ApiServer::handleCaptures(const QHttpServerRequest& request) {
    if (auto denied = authorize(request, UserRole::Operator)) {
        return std::move(*denied);
    }
    const QUrlQuery query = request.query();
    const QString cameraId = query.queryItemValue("cameraId");
    const QDateTime from = ApiJson::parseTime(query.queryItemValue("from", QUrl::FullyDecoded));
    const QDateTime to = ApiJson::parseTime(query.queryItemValue("to", QUrl::FullyDecoded));
    if (!from.isValid() || !to.isValid() || to <= from) {
        return errorResponse(Status::BadRequest, "invalid_time_range",
                             "from and to are required (ISO 8601, UTC), to later than from");
    }
    bool limitOk = true;
    const int limit = query.hasQueryItem("limit") ? query.queryItemValue("limit").toInt(&limitOk) : 200;
    if (!limitOk || limit < 1 || limit > 1000) {
        return errorResponse(Status::BadRequest, "bad_request", "limit must be a number from 1 to 1000");
    }
    QJsonArray items;
    const QList<CaptureInfo> captures = m_registry->database()->captures()->searchCaptures(cameraId, from, to, limit);
    for (const CaptureInfo& capture : captures) {
        items.append(ApiJson::capture(capture));
    }
    return QHttpServerResponse(listBody(items));
}

// 캡처 하나와 그 분석 결과 전체(concept 6.1 의 JSON: 객체, bbox, 태그). 목록에는 summary 만 실린다.
QHttpServerResponse ApiServer::handleCapture(const QString& id, const QHttpServerRequest& request) {
    if (auto denied = authorize(request, UserRole::Operator)) {
        return std::move(*denied);
    }
    CaptureStore* store = m_registry->database()->captures();
    const CaptureInfo capture = store->getCapture(id.toLongLong());
    if (capture.id == 0) {
        return errorResponse(Status::NotFound, "capture_not_found", QString("Capture %1 does not exist").arg(id));
    }
    QJsonObject body = ApiJson::capture(capture);
    const QString json = store->analysisJson(capture.id);
    body.insert("analysis", json.isEmpty() ? QJsonValue(QJsonValue::Null)
                                           : QJsonValue(QJsonDocument::fromJson(json.toUtf8()).object()));
    return QHttpServerResponse(body);
}

// 캡처의 그림. 작은 파일(수십~수백 KB)이지만 다른 내려받기처럼 파일을 responder 에 맡긴다.
void ApiServer::handleCaptureFile(const QString& id, bool thumbnail, const QHttpServerRequest& request,
                                  QHttpServerResponder& responder) {
    if (auto denied = authorizeDownload(request, UserRole::Operator)) {
        responder.sendResponse(*denied);
        return;
    }
    const CaptureInfo capture = m_registry->database()->captures()->getCapture(id.toLongLong());
    if (capture.id == 0) {
        responder.sendResponse(errorResponse(Status::NotFound, "capture_not_found", QString("Capture %1 does not exist").arg(id)));
        return;
    }
    const QString path = thumbnail ? capture.thumbPath : capture.imagePath;
    auto file = std::make_unique<QFile>(path);
    if (path.isEmpty() || !file->open(QIODevice::ReadOnly)) {
        responder.sendResponse(errorResponse(Status::Gone, "file_missing",
                                             thumbnail ? "The thumbnail is no longer on the engine PC"
                                                       : "The analysis image was already removed (only the thumbnail is kept)"));
        return;
    }
    QHttpHeaders headers;
    headers.append(QHttpHeaders::WellKnownHeader::ContentType, "image/jpeg");
    // 캡처의 그림은 바뀌지 않는다.
    headers.append(QHttpHeaders::WellKnownHeader::CacheControl, "private, max-age=86400, immutable");
    responder.write(file.release(), headers, Status::Ok);
}

// POST /events { cameraId, time (ISO 8601), text }: 북마크 하나를 남긴다 (운영자 이상).
// 카메라가 보낸 이벤트나 AI 이벤트는 이 길로 만들 수 없다: topic 은 언제나 "user:Bookmark" 다.
// 오래된 것은 다른 카메라 이벤트와 함께 StorageCleaner 가 지운다 (그 시각의 녹화가 지워진 뒤).
QHttpServerResponse ApiServer::handleEventCreate(const QHttpServerRequest& request) {
    if (auto denied = authorize(request, UserRole::Operator)) {
        return std::move(*denied);
    }
    std::optional<QHttpServerResponse> bodyError;
    const std::optional<QJsonObject> json = readJsonBody(request, &bodyError);
    if (!json) {
        return std::move(*bodyError);
    }
    CameraEvent event;
    event.cameraId = json->value("cameraId").toString();
    event.time = QDateTime::fromString(json->value("time").toString(), Qt::ISODateWithMs).toUTC();
    event.topic = "user:Bookmark";
    event.data = json->value("text").toString().simplified();
    if (!m_registry->contains(event.cameraId)) {
        return errorResponse(Status::NotFound, "camera_not_found", QString("Camera %1 does not exist").arg(event.cameraId));
    }
    if (!event.time.isValid()) {
        return errorResponse(Status::BadRequest, "invalid_request", "time must be an ISO 8601 time");
    }
    if (!json->value("text").isString() || event.data.size() > 200) {
        return errorResponse(Status::BadRequest, "invalid_request", "text must be a string of at most 200 characters");
    }
    if (!m_registry->database()->events()->saveCameraEvent(&event)) {
        return errorResponse(Status::InternalServerError, "database_error", "The bookmark could not be stored");
    }
    qInfo().noquote() << QString("API: bookmark %1 added for %2 at %3").arg(event.id, event.cameraId, event.time.toString(Qt::ISODateWithMs));
    m_events->publish("event.camera", ApiJson::cameraEvent(event), UserRole::Operator);
    return QHttpServerResponse(ApiJson::cameraEvent(event), Status::Created);
}

// DELETE /events/{id}: 북마크만 지울 수 있다 (운영자 이상). 다른 이벤트의 id 면 404.
QHttpServerResponse ApiServer::handleEventDelete(const QString& id, const QHttpServerRequest& request) {
    if (auto denied = authorize(request, UserRole::Operator)) {
        return std::move(*denied);
    }
    bool isNumber = false;
    const qint64 key = id.toLongLong(&isNumber);
    const int removed = isNumber ? m_registry->database()->events()->removeUserEvent(key) : 0;
    if (removed < 0) {
        return errorResponse(Status::InternalServerError, "database_error", "The bookmark could not be removed");
    }
    if (removed == 0) {
        return errorResponse(Status::NotFound, "event_not_found", QString("There is no bookmark %1").arg(id));
    }
    qInfo().noquote() << "API: bookmark removed:" << id;
    m_events->publish("event.removed", QJsonObject{{"id", id}}, UserRole::Operator);
    return QHttpServerResponse(Status::NoContent);
}

QHttpServerResponse ApiServer::handleEvents(const QHttpServerRequest& request) {
    if (auto denied = authorize(request, UserRole::Operator)) {
        return std::move(*denied);
    }
    QString cameraId;
    QDateTime from, to;
    QString problem = readRangeQuery(request, &cameraId, &from, &to);
    // cameraId 가 없으면 모든 카메라의 것을 최근 것부터 limit 개 (기본 100, 최대 1000): 알림 목록용.
    const bool allCameras = cameraId.isEmpty();
    if (allCameras) {
        problem = !from.isValid() || !to.isValid() ? "from and to are required (ISO 8601, UTC)"
                  : to <= from ? "to must be later than from" : "";
    }
    if (!problem.isEmpty()) {
        return errorResponse(Status::BadRequest, "invalid_time_range", problem);
    }
    // topic: 이 글자로 시작하는 종류만 (예: tns1:RuleEngine). 하루 한 카메라 분량이라 읽은 뒤에 거른다.
    const QString topic = request.query().queryItemValue("topic", QUrl::FullyDecoded);
    QJsonArray items;
    if (allCameras) {
        bool ok = false;
        int limit = request.query().queryItemValue("limit").toInt(&ok);
        limit = ok ? qBound(1, limit, 1000) : 100;
        const QList<CameraEvent> recent = m_registry->database()->events()->recentEvents(topic, from, to, limit);
        for (const CameraEvent& event : recent) {
            items.append(ApiJson::cameraEvent(event));
        }
        return QHttpServerResponse(listBody(items));
    }
    const QList<CameraEvent> events = m_registry->database()->events()->searchCameraEvents(cameraId, from, to);
    for (const CameraEvent& event : events) {
        if (topic.isEmpty() || event.topic.startsWith(topic)) {
            items.append(ApiJson::cameraEvent(event));
        }
    }
    return QHttpServerResponse(listBody(items));
}
