#ifndef APP_SETTINGS_H
#define APP_SETTINGS_H

#include <QHash>
#include <QJsonObject>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QVariant>

// 모든 실행 파일(VMS.exe, vms_engine.exe, device_manager.exe, system_settings.exe)이 함께 읽는 시스템 설정.
// %APPDATA%/VMS/VMS/settings.ini 에 저장한다. 레지스트리가 아니라 파일이라 열어 보고 고치기 쉽다.
// (창 위치 같은 화면 상태는 여기가 아니라 MainWindow 의 QSettings("VMS","VMS") 에 있다.)
//
// 값 객체처럼 쓴다: 필요한 곳에서 AppSettings 를 하나 만들어 읽고 버린다. 만들 때마다 파일을 다시 보므로
// 다른 프로세스가 바꾼 값도 다음 읽기에 반영된다. QSettings 는 재진입 가능하므로 워커 스레드에서 만들어도 된다.
// QCoreApplication 의 조직/앱 이름을 설정한 뒤에 쓴다.
class AppSettings {
public:
    // File: settings.ini 를 바로 읽고 쓴다 (기본).
    // Detached: 만들 때 파일의 값을 한 번 복사해 메모리에서만 읽고 쓴다. 파일은 건드리지 않는다.
    //   설정 화면이 엔진에서 받은 값을 담아 페이지에 보여 주고, 고친 값을 다시 모으는 데 쓴다.
    enum Mode { File, Detached };
    explicit AppSettings(Mode mode = File);

    static QString filePath();
    // 다른 파일을 쓰게 한다 (시험용: vms_engine.exe --settings <file>). 어떤 AppSettings 도 만들기 전에 부른다.
    static void setFilePath(const QString& path);
    static QString defaultStorageRoot();   // <동영상 폴더>/VMS

    // --- General ---
    QString systemName() const;            // 창 제목에 붙는 이 시스템(현장)의 이름
    void setSystemName(const QString& name);
    QString language() const;              // "system", "en", "ko", "zh"
    void setLanguage(const QString& code);
    bool startMaximized() const;
    void setStartMaximized(bool on);
    bool requireLogin() const;             // 시작할 때 사용자 로그인을 요구한다
    void setRequireLogin(bool on);

    // --- Storage (vms_engine.exe 가 쓴다) ---
    QString storageRoot() const;
    void setStorageRoot(const QString& dir);
    int segmentSeconds() const;
    void setSegmentSeconds(int seconds);
    int quotaGb() const;                   // 녹화가 쓸 수 있는 최대 용량. 0 = 제한 없음
    void setQuotaGb(int gb);
    int minFreeGb() const;                 // 녹화 드라이브에 남겨 둘 여유 공간. 0 = 검사 안 함
    void setMinFreeGb(int gb);
    int retentionDays() const;             // 이보다 오래된 녹화는 지운다. 0 = 계속 보관
    void setRetentionDays(int days);
    bool overwriteOldest() const;          // 용량 한도에 닿으면 가장 오래된 녹화부터 지운다
    void setOverwriteOldest(bool on);

    // --- Analysis (vms_engine.exe 가 쓴다. doc/intelligent-vms-concept.md) ---
    bool captureEnabled() const;           // 채널별로 주기적으로 프레임을 남긴다. 기본은 꺼짐
    void setCaptureEnabled(bool on);
    int captureIntervalSeconds() const;    // 채널당 캡처 간격. 기본 30
    void setCaptureIntervalSeconds(int seconds);
    // 장면이 직전에 남긴 캡처와 같으면 남기지 않는다(분석할 장 수를 줄인다). 기본 켜짐
    bool skipUnchanged() const;
    void setSkipUnchanged(bool on);
    // 그래도 이 간격마다 한 장은 남긴다. 기본 600
    int unchangedKeepSeconds() const;
    void setUnchangedKeepSeconds(int seconds);
    // 같은 카메라의 같은 AI 이벤트가 이 시간 안에 다시 나오면 이어지는 한 상황으로 보고 새로 남기지 않는다. 0 = 모두 남긴다.
    int eventRepeatSeconds() const;
    void setEventRepeatSeconds(int seconds);
    int captureRetentionDays() const;      // 이보다 오래된 캡처(썸네일과 기록)는 지운다. 기본 90
    void setCaptureRetentionDays(int days);
    // Analyzer 서비스의 주소 (예: http://127.0.0.1:8700). 비어 있으면 분석하지 않고 캡처만 쌓는다.
    QString analyzerUrl() const;
    void setAnalyzerUrl(const QString& url);

    // --- 이벤트 알림 (웹훅) ---
    // 이벤트를 HTTP POST 로 보낼 주소. 비어 있으면 보내지 않는다 (기본).
    QString webhookUrl() const;
    void setWebhookUrl(const QString& url);
    // "alerts" (기본): AI 이상 상황과 시스템 이벤트만. "all": 엔진이 저장하는 모든 이벤트.
    // 웹훅 본문의 서명 키 (비어 있으면 서명하지 않는다). GET /settings 는 관리자만 읽는다.
    QString webhookSecret() const;
    void setWebhookSecret(const QString& secret);

    QString webhookLevel() const;
    void setWebhookLevel(const QString& level);

    // --- Network / ONVIF ---
    bool onvifDiscoveryEnabled() const;
    void setOnvifDiscoveryEnabled(bool on);
    bool mdnsDiscoveryEnabled() const;
    void setMdnsDiscoveryEnabled(bool on);
    bool ssdpDiscoveryEnabled() const;
    void setSsdpDiscoveryEnabled(bool on);
    int discoveryTimeoutMs() const;
    void setDiscoveryTimeoutMs(int ms);
    QString defaultCameraUsername() const; // 장치 추가 화면에 미리 채워 두는 계정 이름
    void setDefaultCameraUsername(const QString& name);
    int defaultOnvifPort() const;
    void setDefaultOnvifPort(int port);
    QString rtspTransport() const;         // "tcp" 또는 "udp". FFmpeg 의 rtsp_transport 옵션에 그대로 넣는다
    void setRtspTransport(const QString& transport);
    int rtspTimeoutMs() const;             // RTSP 소켓 I/O 타임아웃
    void setRtspTimeoutMs(int ms);

    // --- Engine API (vms_engine.exe 가 여는 HTTP + WebSocket 서버) ---
    int apiPort() const;                   // HTTP 와 WebSocket 이 함께 쓰는 포트
    void setApiPort(int port);
    bool apiAllowRemote() const;           // false 면 같은 PC(127.0.0.1)에서만 접속할 수 있다
    void setApiAllowRemote(bool on);
    int firewallRulePort() const;          // 엔진이 Windows 방화벽에 규칙을 넣어 둔 포트. 0 이면 없다 (엔진만 쓴다, API 로 나가지 않는다)
    void setFirewallRulePort(int port);

    // --- Client (VMS.exe 가 접속할 엔진) ---
    QString engineUrl() const;             // "http://host:port". 기본은 같은 PC 의 엔진
    void setEngineUrl(const QString& url);   // 빈 값이면 기본 주소로 돌아간다
    QString defaultEngineUrl() const;      // 주소를 정하지 않았을 때 쓰는 값: 이 PC 의 엔진

    void sync();                           // 파일에 즉시 쓴다

    // --- 엔진 API 의 Settings 형식 (doc/engine-architecture.md 6.4절) ---
    // 엔진이 주인인 항목 전부: system / storage / network / api. 언어, 시작 시 최대화, 엔진 주소는 들어가지 않는다.
    QJsonObject engineJson() const;
    // 들어 있는 항목만 바꾼다. 모르는 항목, 틀린 형식, 범위를 벗어난 값이 하나라도 있으면 아무것도 바꾸지 않고
    // false 를 돌려주며 error 에 영어 문장을 넣는다. changed 에는 실제로 값이 달라진 항목이 "storage.root" 꼴로 들어간다.
    bool applyEngineJson(const QJsonObject& json, QStringList* changed, QString* error);
    // 화면(클라이언트)마다 따로 두는 항목 중 설정 화면이 고치는 것(언어, 시작 시 최대화)을 other 에 옮겨 쓴다.
    void copyClientValuesTo(AppSettings& other) const;

    // 클라이언트 프로세스용: 엔진에서 받은 설정(engineJson 형식)을 넣어 두면, 그 뒤로 이 프로세스의 File 모드
    // AppSettings 는 엔진이 주인인 항목(system / storage / network)을 파일이 아니라 이 값으로 돌려준다.
    // 엔진이 다른 PC 에 있어도 화면이 엔진의 값을 쓰게 하려는 것이다. 파일은 건드리지 않는다.
    // api 항목(포트)은 넣지 않는다: 이 PC 의 기본 엔진 주소가 그 값으로 정해지기 때문이다.
    // 빈 객체를 주면 지운다. 어느 스레드에서 읽어도 된다. 엔진 프로세스는 쓰지 않는다.
    static void setEngineValues(const QJsonObject& engineSettings);

private:
    QVariant read(const char* key, const QVariant& fallback = QVariant()) const;
    void write(const char* key, const QVariant& value);

    QSettings m_settings;
    bool m_detached = false;
    QHash<QString, QVariant> m_values;   // Detached 일 때의 값
};

#endif // APP_SETTINGS_H
