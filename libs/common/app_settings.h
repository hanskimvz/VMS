#ifndef APP_SETTINGS_H
#define APP_SETTINGS_H

#include <QSettings>
#include <QString>

// 모든 실행 파일(VMS.exe, vms_engine.exe, device_manager.exe, system_settings.exe)이 함께 읽는 시스템 설정.
// %APPDATA%/VMS/VMS/settings.ini 에 저장한다. 레지스트리가 아니라 파일이라 열어 보고 고치기 쉽다.
// (창 위치 같은 화면 상태는 여기가 아니라 MainWindow 의 QSettings("VMS","VMS") 에 있다.)
//
// 값 객체처럼 쓴다: 필요한 곳에서 AppSettings 를 하나 만들어 읽고 버린다. 만들 때마다 파일을 다시 보므로
// 다른 프로세스가 바꾼 값도 다음 읽기에 반영된다. QSettings 는 재진입 가능하므로 워커 스레드에서 만들어도 된다.
// QCoreApplication 의 조직/앱 이름을 설정한 뒤에 쓴다.
class AppSettings {
public:
    AppSettings();

    static QString filePath();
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

    void sync();                           // 파일에 즉시 쓴다

private:
    QSettings m_settings;
};

#endif // APP_SETTINGS_H
