#ifndef API_SERVER_H
#define API_SERVER_H

#include <QElapsedTimer>
#include <QFuture>
#include <QHttpServer>
#include <QHttpServerRequest>
#include <QHttpServerResponse>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <functional>
#include <optional>
#include "clip_export.h"
#include "query_parse.h"
#include "user_account.h"

class AuthManager;
class DiscoveryService;
class OnvifService;
class PtzService;
class WebhookNotifier;
class DeviceRegistry;
class EventChannel;
class LiveChannel;
class PlaybackChannel;
class PlaybackFeed;
class StreamHub;
class QTcpServer;
class QHostAddress;

// 엔진의 API 서버. 포트 하나에서 HTTP(REST, JSON)와 WebSocket 을 함께 받는다.
// 스펙은 doc/engine-architecture.md 6절. 지금 있는 것:
//
//   GET  /api/v1/system/info            (인증 없음)
//   GET  /api/v1/system/status          관리자
//   POST /api/v1/auth/login             (인증 없음)
//   POST /api/v1/auth/logout
//   GET  /api/v1/auth/me
//   GET  /api/v1/cameras
//   GET  /api/v1/cameras/{id}
//   POST   /api/v1/cameras                          관리자. 추가
//   PUT    /api/v1/cameras/{id}                     관리자. 보낸 필드만 수정
//   DELETE /api/v1/cameras/{id}                     관리자
//   GET  /api/v1/system/interfaces                  관리자. 엔진 PC 의 검색용 네트워크 인터페이스
//   POST /api/v1/onvif/call                         관리자. 카메라에 ONVIF 요청 하나 (onvif_service.h)
//   POST /api/v1/discovery                          관리자. 장치 검색 시작 (discovery_service.h)
//   GET  /api/v1/discovery/{jobId}                  관리자. 지금까지 찾은 장치
//   DELETE /api/v1/discovery/{jobId}                관리자. 검색 중지
//   GET  /api/v1/recordings?cameraId=&from=&to=     운영자
//   GET  /api/v1/recordings/timeline?cameraIds=a,b&from=&to=   운영자. 카메라별 녹화 구간(이어진 세그먼트는 합침)
//   GET  /api/v1/recordings/{id}/file                운영자. 닫힌 세그먼트 하나를 MKV 로 내려받는다. Range(범위 하나) 지원.
//                                                    이 줄과 아래 export 는 헤더 대신 ?token= 으로도 인증한다
//   GET  /api/v1/recordings/export?cameraId=&from=&to=   운영자. 구간을 MKV 하나로 만들어 내려받는다(여러 세그먼트를 이어 붙임,
//                                                    최대 1시간). 실제 구간은 X-Clip-Start / X-Clip-End 헤더. setClipExporter 를 불렀을 때만
//   POST /api/v1/search                              운영자. 분석된 캡처를 조건(시간, 카메라, 객체 속성, 키워드)으로 찾아
//                                                    이벤트로 묶어 준다. 본문은 api_server_search.cpp 의 주석
//   GET  /api/v1/captures?from=&to=[&cameraId=][&limit=]   운영자. 주기 캡처 목록, 최근 것부터 (기본 200, 최대 1000)
//   GET  /api/v1/captures/{id}                       운영자. 캡처 하나 + analysis(분석 결과 전체, 분석 전이면 null)
//   GET  /api/v1/captures/{id}/thumbnail             운영자. 썸네일 JPEG. ?token= 으로도 인증 (<img src> 용)
//   GET  /api/v1/captures/{id}/image                 운영자. 분석용 JPEG. 지워졌으면 410
//   GET  /api/v1/events?cameraId=&from=&to=[&topic=] 운영자. topic 을 주면 그 글자로 시작하는 종류만
//   GET  /api/v1/settings                           관리자. 엔진 설정 (AppSettings::engineJson)
//   PUT  /api/v1/settings                           관리자. 보낸 항목만 변경, 이벤트 settings.changed
//   GET  /api/v1/system/storage                     관리자. 엔진 PC 의 드라이브와 녹화 합계
//   GET  /api/v1/users                              관리자
//   POST /api/v1/users                              관리자
//   PUT  /api/v1/users/{id}                         관리자. 보낸 필드만 수정
//   DELETE /api/v1/users/{id}                       관리자
//   PUT  /api/v1/auth/password                      로그인한 계정의 비밀번호 변경
//   WS   /api/v1/ws/events?token=                   이벤트 채널
//   WS   /api/v1/ws/live/{cameraId}?stream=main|sub&token=   라이브 영상 (live_channel.h). setStreamHub 를 불렀을 때만
//
//   WS   /api/v1/ws/playback/{cameraId}?start=&speed=&token=   운영자. 녹화 재생 (playback_channel.h). setPlaybackFactory 를 불렀을 때만
//
// 모든 핸들러는 이 객체의 스레드(메인)에서 돈다. 핸들러 안에서 오래 걸리는 일을 하지 말 것.
class ApiServer : public QObject {
    Q_OBJECT

public:
    struct Options {
        quint16 port = 8600;
        bool allowRemote = false;   // false 면 127.0.0.1 에만 연다
        // 웹 화면의 정적 파일 폴더(index.html 이 있는 곳). 비어 있으면 웹 화면을 내려주지 않는다.
        // /api/ 밖의 GET 은 이 폴더의 파일로 답하고, 파일이 없는 화면 경로(/playback 등)는 index.html 로 답한다.
        QString webRoot;
        // false(지금의 기본값): 본문 없는 POST /auth/login 을 어디서 오든 받아 관리자 세션을 준다.
        //   계정과 권한은 나중에 붙이기로 했다. 그때까지 클라이언트는 주소만 알면 바로 붙는다.
        // true: 계정 없는 로그인은 같은 PC 에서 왔고 "로그인 요구" 설정이 꺼져 있을 때만 된다.
        bool requireAuth = false;
        // HTTPS: 인증서 파일을 주면 tlsPort 에 같은 API 와 웹 화면을 HTTPS/WSS 로도 연다(HTTP 포트는 그대로 둔다).
        // 브라우저의 영상 디코드(WebCodecs)가 다른 PC 에서는 HTTPS 에서만 켜지기 때문에 있다.
        // tlsCertFile: PEM(인증서, 중간 인증서를 이어 붙여도 된다) 또는 PKCS#12(.pfx/.p12, 키 포함).
        // tlsKeyFile: PEM 개인 키(PKCS#12 일 때는 쓰지 않는다). tlsKeyPassword: 키 또는 .pfx 의 암호.
        quint16 tlsPort = 8643;
        QString tlsCertFile;
        QString tlsKeyFile;
        QString tlsKeyPassword;
    };

    static constexpr int API_VERSION = 1;

    ApiServer(DeviceRegistry* registry, const Options& options, QObject* parent = nullptr);
    ~ApiServer();

    bool start();
    void stop();
    // HTTPS 가 열려 있으면 그 포트, 아니면 0 (인증서를 주지 않았거나 읽지 못했다).
    quint16 tlsPort() const { return m_tls ? m_options.tlsPort : 0; }

    // 엔진의 다른 부분(녹화 등)이 클라이언트에 알릴 일을 여기로 보낸다.
    EventChannel* events() const { return m_events; }

    // 라이브 중계에 쓸 허브. 주지 않으면 /ws/live 는 stream_unavailable 로 거절한다.
    // 허브는 이 객체보다 오래 살아야 한다. API 서버는 허브에 패킷을 넣는 쪽(녹화 모듈)을 모른다.
    void setStreamHub(StreamHub* hub);
    // 라이브 요청이 왔을 때 그 스트림을 허브에 있게 해 달라고 부른다(서브 스트림처럼 필요할 때만 여는 세션).
    // false 를 돌려주면 stream_unavailable 로 거절한다. 주지 않으면 허브에 이미 있는 스트림만 중계한다.
    void setStreamDemand(std::function<bool(const QString& cameraId, bool subStream)> demand) { m_streamDemand = std::move(demand); }

    // 재생 세션을 만들어 주는 곳. 주지 않으면 /ws/playback 은 거절한다. API 서버는 녹화 파일을 읽는 쪽을 모른다.
    // 만들 수 없으면(동시 재생 한도) nullptr 을 돌려준다. 돌려준 객체는 API 서버가 소유한다.
    void setPlaybackFactory(std::function<PlaybackFeed*(const QString& cameraId, qint64 startMs, double speed)> factory);
    // 구간 클립을 만들어 주는 함수(vms_playback 의 ClipExporter). 없으면 /recordings/export 는 404 다.
    void setClipExporter(ClipExportFunction exporter) { m_clipExporter = std::move(exporter); }
    // 자연어 질의를 검색 조건으로 바꿔 주는 함수(vms_analysis 의 QueryParser). 없으면 /search/query 는 404 다.
    void setQueryParser(QueryParseFunction parser) { m_queryParser = std::move(parser); }
    // 이벤트 웹훅을 보내는 객체. 없으면 POST /notify/test 는 404 다. 엔진(main)이 소유한다.
    void setWebhook(WebhookNotifier* webhook) { m_webhook = webhook; }

    // /system/status 에 덧붙일 내용을 엔진이 채운다 (녹화 세션 수 등). API 서버는 녹화 모듈을 모른다.
    void setStatusProvider(std::function<QJsonObject()> provider) { m_statusProvider = std::move(provider); }

private:
    void registerRoutes();
    void registerWebSocket();
    void connectRegistry();
    void onNewWebSocketConnection();

    // 요청의 토큰을 확인하고 권한을 검사한다. 통과하면 nullopt 를 돌려주고 user 를 채운다.
    // 실패하면 그대로 돌려보낼 오류 응답(401/403)을 준다.
    std::optional<QHttpServerResponse> authorize(const QHttpServerRequest& request, UserRole minimumRole,
                                                 UserAccount* user = nullptr, QString* token = nullptr);
    static QString bearerToken(const QHttpServerRequest& request);
    // 내려받기용: Authorization 헤더가 없으면 주소의 ?token= 을 받는다(브라우저의 링크는 헤더를 붙이지 못한다).
    // 미디어 WebSocket 과 같은 방식이다. 토큰이 주소에 남으므로 파일 내려받기에만 쓴다.
    std::optional<QHttpServerResponse> authorizeDownload(const QHttpServerRequest& request, UserRole minimumRole);
    std::optional<QHttpServerResponse> authorizeToken(const QString& value, UserRole minimumRole,
                                                      UserAccount* user, QString* token);
    static QHttpServerResponse errorResponse(QHttpServerResponse::StatusCode status,
                                             const QString& code, const QString& message);

    QHttpServerResponse handleSystemInfo();
    QHttpServerResponse handleSystemStatus(const QHttpServerRequest& request);
    QHttpServerResponse handleLogin(const QHttpServerRequest& request);
    QHttpServerResponse handleLogout(const QHttpServerRequest& request);
    QHttpServerResponse handleMe(const QHttpServerRequest& request);
    QHttpServerResponse handleCameraList(const QHttpServerRequest& request);
    QHttpServerResponse handleCamera(const QString& id, const QHttpServerRequest& request);
    QHttpServerResponse handleCameraCreate(const QHttpServerRequest& request);
    QHttpServerResponse handleCameraUpdate(const QString& id, const QHttpServerRequest& request);
    QHttpServerResponse handleCameraDelete(const QString& id, const QHttpServerRequest& request);
    // 요청 본문을 JSON 객체로 읽는다. 아니면 nullopt 를 주고 error 에 400 응답을 채운다.
    static std::optional<QJsonObject> readJsonBody(const QHttpServerRequest& request,
                                                   std::optional<QHttpServerResponse>* error);
    QHttpServerResponse handleInterfaces(const QHttpServerRequest& request);
    // 카메라의 답을 기다렸다가 응답하므로 QFuture 로 돌려준다 (핸들러는 바로 돌아가고 메인 스레드를 막지 않는다).
    QFuture<QHttpServerResponse> handleOnvifCall(const QHttpServerRequest& request);
    // 등록된 카메라의 PTZ (ptz_service.h). 처음에는 카메라에 물어봐야 해서 QFuture 다.
    QFuture<QHttpServerResponse> handlePtzStatus(const QString& id, const QHttpServerRequest& request);
    QFuture<QHttpServerResponse> handlePtzMove(const QString& id, const QHttpServerRequest& request);
    QHttpServerResponse handleDiscoveryStart(const QHttpServerRequest& request);
    QHttpServerResponse handleDiscoveryStatus(const QString& jobId, const QHttpServerRequest& request);
    QHttpServerResponse handleDiscoveryStop(const QString& jobId, const QHttpServerRequest& request);
    QHttpServerResponse handleRecordings(const QHttpServerRequest& request);
    QHttpServerResponse handleEvents(const QHttpServerRequest& request);
    // 북마크: 사용자가 녹화의 한 시각에 남기는 메모. camera_events 에 topic "user:Bookmark" 로 들어가
    // 타임라인 표시와 이벤트 버튼에 다른 이벤트처럼 나온다.
    QHttpServerResponse handleEventCreate(const QHttpServerRequest& request);
    QHttpServerResponse handleEventDelete(const QString& id, const QHttpServerRequest& request);
    QHttpServerResponse handleCaptures(const QHttpServerRequest& request);
    QHttpServerResponse handleSearch(const QHttpServerRequest& request);   // api_server_search.cpp
    // Analyzer 의 해석을 기다렸다가 응답하므로 QFuture 다.
    QFuture<QHttpServerResponse> handleSearchQuery(const QHttpServerRequest& request);
    QFuture<QHttpServerResponse> handleNotifyTest(const QHttpServerRequest& request);
    // 조건(POST /search 의 본문)으로 찾아 응답을 만든다. extra 의 항목은 응답에 덧붙인다.
    QHttpServerResponse searchResponse(const QJsonObject& conditions, const QJsonObject& extra = QJsonObject());
    QHttpServerResponse handleCapture(const QString& id, const QHttpServerRequest& request);
    void handleCaptureFile(const QString& id, bool thumbnail, const QHttpServerRequest& request, QHttpServerResponder& responder);
    QHttpServerResponse handleTimeline(const QHttpServerRequest& request);
    // 파일을 조각내어 보내므로 응답 객체를 돌려주지 않고 responder 에 쓴다.
    void handleRecordingFile(const QString& id, const QHttpServerRequest& request, QHttpServerResponder& responder);
    void handleRecordingExport(const QHttpServerRequest& request, QHttpServerResponder& responder);
    QString downloadFileName(const QString& cameraId, const QDateTime& startTime) const;
    // 등록된 경로가 아닌 요청: 웹 화면의 파일이거나 404.
    void handleOther(const QHttpServerRequest& request, QHttpServerResponder& responder);
    // 아래는 api_server_admin.cpp
    QHttpServerResponse handleSettingsGet(const QHttpServerRequest& request);
    QHttpServerResponse handleSettingsPut(const QHttpServerRequest& request);
    QHttpServerResponse handleStorage(const QHttpServerRequest& request);
    QHttpServerResponse handleUserList(const QHttpServerRequest& request);
    QHttpServerResponse handleUserCreate(const QHttpServerRequest& request);
    QHttpServerResponse handleUserUpdate(const QString& id, const QHttpServerRequest& request);
    QHttpServerResponse handleUserDelete(const QString& id, const QHttpServerRequest& request);
    QHttpServerResponse handlePasswordChange(const QHttpServerRequest& request);

    DeviceRegistry* m_registry;
    Options m_options;
    QHttpServer m_http;
    QTcpServer* m_tcp = nullptr;
    QTcpServer* m_tls = nullptr;   // QSslServer. HTTPS 를 열었을 때만
    bool startTls(const QHostAddress& address);
    int m_tlsErrorsLogged = 0;
    AuthManager* m_auth = nullptr;
    EventChannel* m_events = nullptr;
    StreamHub* m_hub = nullptr;
    LiveChannel* m_live = nullptr;
    PlaybackChannel* m_playback = nullptr;
    std::function<PlaybackFeed*(const QString&, qint64, double)> m_playbackFactory;
    ClipExportFunction m_clipExporter;
    QueryParseFunction m_queryParser;
    WebhookNotifier* m_webhook = nullptr;
    OnvifService* m_onvif = nullptr;
    PtzService* m_ptz = nullptr;
    DiscoveryService* m_discovery = nullptr;
    std::function<QJsonObject()> m_statusProvider;
    std::function<bool(const QString&, bool)> m_streamDemand;
    QElapsedTimer m_uptime;
};

#endif // API_SERVER_H
