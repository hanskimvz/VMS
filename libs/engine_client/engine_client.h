#ifndef ENGINE_CLIENT_H
#define ENGINE_CLIENT_H

#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QWebSocket>
#include <functional>
#include "camera.h"
#include "camera_event.h"
#include "onvif_types.h"
#include "recording_info.h"
#include "user_account.h"

// 엔진에 보낸 요청 하나의 결과.
struct ApiResult {
    bool ok = false;
    int httpStatus = 0;       // 0 이면 엔진에 닿지 못했다
    // ok 가 아닐 때: 엔진이 준 오류 코드(doc/engine-architecture.md 6.1절),
    // 또는 클라이언트가 붙인 "network_error" / "invalid_response" / "version_mismatch".
    // 화면에는 이 코드로 번역 키(api_error.<code>)를 찾아 표시한다. errorMessage 는 로그용 영어 문장이다.
    QString errorCode;
    QString errorMessage;
    QJsonObject body;         // ok 일 때의 응답 본문
};

// GET /system/info 의 내용
struct EngineInfo {
    QString name;
    QString version;
    int apiVersion = 0;
    bool requireLogin = false;
};

// 엔진(vms_engine.exe)과의 연결 하나: 로그인, REST 요청, 이벤트 채널(WebSocket), 재접속.
//
//   EngineClient client;
//   client.setServerUrl(QUrl("http://127.0.0.1:8600"));
//   connect(&client, &EngineClient::connected, ...);        // 준비됨. 재접속 때마다 다시 온다
//   connect(&client, &EngineClient::eventReceived, ...);    // 엔진이 보내는 알림
//   client.connectToEngine();                               // 또는 connectToEngine(user, password)
//
// 접속 순서는 GET /system/info → POST /auth/login → WS /ws/events 이고, 셋이 다 되어야 Connected 다.
// 한 번 붙은 뒤에 끊기면 1, 2, 5, 10초 간격으로 같은 순서를 되풀이한다(Reconnecting). 엔진은 놓친
// 이벤트를 다시 보내 주지 않으므로, connected() 를 받은 쪽은 필요한 상태를 REST 로 새로 읽어야 한다.
// 첫 접속이 실패하면 다시 시도하지 않고 connectFailed() 로 알린다(주소나 계정을 고칠 기회).
// setRetryFirstConnect(true) 로 바꾸면 엔진이 뜰 때까지 계속 시도한다.
//
// 모든 함수와 콜백은 이 객체의 스레드(보통 메인)에서 돈다.
class EngineClient : public QObject {
    Q_OBJECT

public:
    enum class State {
        Disconnected,
        Connecting,     // 첫 접속 중
        Connected,
        Reconnecting    // 붙어 있다가 끊겨서 다시 붙는 중
    };
    Q_ENUM(State)

    static constexpr int API_VERSION = 1;
    static constexpr int REQUEST_TIMEOUT_MS = 10 * 1000;
    static constexpr int QUERY_TIMEOUT_MS = 40 * 1000;   // 엔진이 Analyzer 의 해석(최대 30초)을 기다렸다가 답한다
    static constexpr int CLIP_TIMEOUT_MS = 120 * 1000;   // 엔진이 클립을 만드는 동안에는 아무것도 오지 않는다
    static constexpr int PING_INTERVAL_MS = 15 * 1000;
    static constexpr int PONG_TIMEOUT_MS = 45 * 1000;

    using Callback = std::function<void(const ApiResult&)>;

    explicit EngineClient(QObject* parent = nullptr);
    ~EngineClient();

    static QUrl defaultServerUrl();   // http://127.0.0.1:8600

    // "http://host:port". 경로는 붙이지 않는다. 접속 중에 바꾸면 다음 접속부터 쓰인다.
    void setServerUrl(const QUrl& url);
    QUrl serverUrl() const { return m_serverUrl; }

    // true 면 첫 접속에서 엔진에 닿지 못해도 포기하지 않고 계속 다시 시도한다 (상태는 Connecting 그대로).
    // 엔진보다 화면을 먼저 켜도 되게 하려는 것이다. 계정 거절이나 버전 불일치는 여전히 connectFailed 로 끝난다.
    void setRetryFirstConnect(bool on) { m_retryFirstConnect = on; }

    // username 이 비어 있으면 계정 없이 로그인한다. 엔진이 같은 PC 에 있고 "로그인 요구"가 꺼져 있을 때만 된다.
    void connectToEngine(const QString& username = QString(), const QString& password = QString());
    // 로그아웃하고 연결을 닫는다. 재접속하지 않는다.
    void disconnectFromEngine();

    State state() const { return m_state; }
    bool isConnected() const { return m_state == State::Connected; }
    EngineInfo engineInfo() const { return m_info; }
    UserAccount currentUser() const { return m_user; }

    // 미디어 채널처럼 따로 여는 WebSocket 의 주소: ws://host:port/api/v1<path>?<query>&token=...
    // path 는 "/ws/live/<cameraId>" 처럼 /api/v1 뒤의 부분. 붙어 있지 않으면 빈 QUrl.
    QUrl webSocketUrl(const QString& path, const QUrlQuery& query = QUrlQuery()) const;

    // --- REST. path 는 "/cameras" 처럼 /api/v1 뒤의 부분이다. ---
    // context 가 사라지면 콜백을 부르지 않는다 (화면이 닫힌 뒤 응답이 와도 안전하다).
    void get(const QString& path, const QUrlQuery& query, const QObject* context, Callback callback);
    // timeoutMs: 응답을 기다릴 시간. 엔진이 카메라의 답을 기다렸다가 응답하는 요청(ONVIF)은 길게 준다.
    void post(const QString& path, const QJsonObject& body, const QObject* context, Callback callback,
              int timeoutMs = REQUEST_TIMEOUT_MS);
    void put(const QString& path, const QJsonObject& body, const QObject* context, Callback callback);
    void del(const QString& path, const QObject* context, Callback callback);

    void fetchCameras(const QObject* context,
                      std::function<void(const ApiResult&, const QList<CameraInfo>&)> callback);
    // 카메라 추가·수정·삭제 (관리자). 콜백의 CameraInfo 는 엔진이 돌려준 결과다(비밀번호는 비어 있다).
    // 바뀐 목록은 이벤트 채널의 camera.* 로도 오므로, 목록 화면은 콜백이 아니라 RemoteDeviceRegistry 를 따르면 된다.
    void addCamera(const CameraInfo& info, const QObject* context,
                   std::function<void(const ApiResult&, const CameraInfo&)> callback);
    // info 의 비밀번호까지 그대로 보낸다. 비밀번호를 건드리지 않으려면 put() 으로 필요한 필드만 보낸다.
    void updateCamera(const CameraInfo& info, const QObject* context,
                      std::function<void(const ApiResult&, const CameraInfo&)> callback);
    void removeCamera(const QString& id, const QObject* context, Callback callback);

    // 구간과 겹치는 세그먼트. 운영자 이상.
    void fetchRecordings(const QString& cameraId, const QDateTime& from, const QDateTime& to, const QObject* context,
                         std::function<void(const ApiResult&, const QList<RecordingInfo>&)> callback);
    // 구간 안의 카메라 이벤트(시각 순). 운영자 이상.
    void fetchEvents(const QString& cameraId, const QDateTime& from, const QDateTime& to, const QObject* context,
                     std::function<void(const ApiResult&, const QList<CameraEvent>&)> callback);
    // 북마크: 녹화의 한 시각에 메모를 남긴다 (POST /events, 운영자 이상). 만들어진 것은 event.camera 로도 온다.
    void addBookmark(const QString& cameraId, const QDateTime& time, const QString& text, const QObject* context, Callback callback);
    // 북마크 하나를 지운다 (DELETE /events/{id}). 지워지면 event.removed { id } 가 온다.
    void removeBookmark(const QString& eventId, const QObject* context, Callback callback);
    // 모든 카메라에서 topic 이 topicPrefix 로 시작하는 이벤트를 최근 것부터 많아야 limit 개. 운영자 이상.
    void fetchRecentEvents(const QString& topicPrefix, const QDateTime& from, const QDateTime& to, int limit,
                           const QObject* context,
                           std::function<void(const ApiResult&, const QList<CameraEvent>&)> callback);
    // 카메라별 녹화 구간(이어진 세그먼트는 합쳐져 온다). 타임라인을 그리는 데 쓴다. 운영자 이상.
    void fetchTimeline(const QStringList& cameraIds, const QDateTime& from, const QDateTime& to, const QObject* context,
                       std::function<void(const ApiResult&, const QHash<QString, QList<RecordedRange>>&)> callback);
    // 닫힌 세그먼트 하나를 파일로 내려받는다 (GET /recordings/{id}/file, 운영자 이상). 받는 대로 filePath 에 쓰고,
    // 실패하거나 취소하면 쓰다 만 파일을 지운다. progress(받은 바이트, 전체 바이트. 모르면 -1) 는 없어도 된다.
    // 돌려준 객체의 abort() 로 취소한다(콜백은 errorCode "cancelled" 로 불린다). 시작하지 못했으면 nullptr 이고
    // 콜백이 바로 불린다.
    class QNetworkReply* downloadRecording(const QString& recordingId, const QString& filePath, const QObject* context,
                                           std::function<void(qint64, qint64)> progress, Callback callback);
    // 분석된 캡처를 조건으로 찾는다 (POST /search, 운영자 이상). conditions 의 모양과 응답(result.body 의 items,
    // matchedCaptures, truncated)은 엔진의 api_server_search.cpp 주석에 있다.
    void searchCaptures(const QJsonObject& conditions, const QObject* context, Callback callback);
    // 문장으로 찾는다 (POST /search/query). 엔진이 Analyzer 로 문장을 조건으로 바꾼 뒤 찾으며, 응답에는 검색 결과와
    // 함께 실제로 쓴 조건(interpreted)이 온다. Analyzer 가 없으면 errorCode 가 analyzer_off 다.
    void searchByQuery(const QString& query, const QString& sort, const QObject* context, Callback callback);
    // 캡처 하나와 저장된 분석 결과 (GET /captures/{id}). body 의 "analysis" 가 분석 문서(concept 6.1절)이거나 null 이다.
    void fetchCapture(qint64 captureId, const QObject* context, Callback callback);
    // 등록된 카메라의 PTZ. 상태의 본문은 { supported, reason } 이다 (엔진이 처음에는 카메라에 물어보므로 몇 초 걸릴 수 있다).
    // 움직임은 Stop 을 보낼 때까지 계속되고, 엔진은 8초 동안 다음 명령이 없으면 스스로 멈춘다:
    // 누르고 있는 동안에는 같은 명령을 그보다 짧은 간격으로 다시 보내야 한다.
    void fetchPtzStatus(const QString& cameraId, const QObject* context, Callback callback);
    void sendPtz(const QString& cameraId, PtzAction action, float speed, const QObject* context, Callback callback);
    // 캡처의 썸네일 JPEG (GET /captures/{id}/thumbnail).
    void fetchCaptureThumbnail(qint64 captureId, const QObject* context,
                               std::function<void(const ApiResult&, const QByteArray&)> callback);
    // 녹화의 한 구간을 파일 하나로 내려받는다 (GET /recordings/export, 운영자 이상, 최대 1시간). 엔진이 구간에 걸친
    // 세그먼트를 이어 붙여 만든 뒤에 보내므로 첫 바이트까지 몇 초 걸릴 수 있다. 시작은 from 바로 앞의 키프레임이고,
    // 아직 녹화 중인 부분은 들어가지 않는다. 나머지는 downloadRecording 과 같다.
    class QNetworkReply* downloadClip(const QString& cameraId, const QDateTime& from, const QDateTime& to,
                                      const QString& filePath, const QObject* context,
                                      std::function<void(qint64, qint64)> progress, Callback callback);
    void fetchCameraEvents(const QString& cameraId, const QDateTime& from, const QDateTime& to, const QObject* context,
                           std::function<void(const ApiResult&, const QList<CameraEvent>&)> callback);

    // 받을 이벤트 종류를 줄인다 ("camera.*" 처럼). 비우면 권한이 허용하는 전부. 재접속해도 유지된다.
    void setEventTopics(const QStringList& topics);

signals:
    void stateChanged(EngineClient::State state);
    // 로그인과 이벤트 채널까지 준비되었다. 재접속에 성공했을 때도 다시 난다.
    void connected();
    // 붙어 있던 연결을 잃었다. 자동으로 다시 붙는 중이다.
    void connectionLost(const QString& reason);
    // 접속을 포기했다: 첫 접속 실패, 계정 거절, API 버전 불일치. 상태는 Disconnected.
    void connectFailed(const ApiResult& error);
    // 엔진이 이벤트 채널로 보낸 알림 (doc/engine-architecture.md 6.5절).
    void eventReceived(const QString& type, const QJsonObject& data, const QDateTime& time);

private slots:
    void onSocketConnected();
    void onSocketDisconnected();
    void onSocketError();
    void onSocketTextMessage(const QString& message);
    void onPingTimer();

private:
    class QNetworkReply* downloadTo(const QUrl& url, int idleTimeoutMs, const QString& filePath, const QObject* context,
                                    std::function<void(qint64, qint64)> progress, Callback callback);
    enum class Verb { Get, Post, Put, Delete };

    void send(Verb verb, const QString& path, const QUrlQuery& query, const QJsonObject* body,
              const QObject* context, Callback callback, int timeoutMs = REQUEST_TIMEOUT_MS);
    static ApiResult readReply(class QNetworkReply* reply);
    static QList<QJsonObject> items(const ApiResult& result);

    void setState(State state);
    void beginConnect();            // info → login → socket
    void requestInfo();
    void requestLogin();
    void openSocket();
    void closeSocket();
    // 접속 도중이나 접속 뒤에 문제가 생겼다. 다시 시도할지, 포기할지 정한다.
    void handleFailure(const ApiResult& error, bool retryable);
    void scheduleRetry();
    void sendSubscription();

    QUrl m_serverUrl;
    QString m_username;
    QString m_password;

    State m_state = State::Disconnected;
    bool m_retryFirstConnect = false;
    bool m_everConnected = false;   // 이번 connectToEngine() 이후로 한 번이라도 붙었는지
    int m_attempt = 0;              // beginConnect() 마다 올린다. 늦게 온 옛 응답을 가려내는 데 쓴다
    int m_retryIndex = 0;

    EngineInfo m_info;
    UserAccount m_user;
    QString m_token;
    QStringList m_topics;

    QNetworkAccessManager m_network;
    QWebSocket* m_socket = nullptr;
    QTimer m_retryTimer;
    QTimer m_pingTimer;
    QElapsedTimer m_lastPong;
};

#endif // ENGINE_CLIENT_H
