#ifndef CAMERA_H
#define CAMERA_H

#include <QString>
#include <QUuid>
#include <QDateTime>

enum class CameraType {
    ONVIF,
    RTSP,
    MJPEG,
    File
};

enum class CameraStatus {
    Offline,      // 메인·서브 스트림 모두 접속 실패
    Online,       // 둘 중 하나라도 접속 가능
    Connecting,   // 아직 확인 전
    Error
};

// 스트림 하나(메인 또는 서브)의 마지막 확인 결과
enum class StreamState {
    Unknown,
    Ok,
    Failed
};

struct CameraInfo {
    QString id;
    QString name;
    QString model;
    QString serialNumber;
    QString manufacturer;
    QString firmwareVersion;
    QString ip;
    int port = 80;
    QString username;
    QString password;
    bool hasPassword = false;   // 엔진에서 받은 정보: 비밀번호가 저장되어 있다 (password 자체는 오지 않는다)
    QString rtspUrl;
    QString rtspUrlSub;
    QString onvifPath = "/onvif/device_service";
    CameraType type = CameraType::ONVIF;
    // status 는 아래 두 스트림 상태에서 deriveStatus() 로 계산된다. DeviceRegistry 가 보관하고 StreamManager 가 갱신한다.
    CameraStatus status = CameraStatus::Connecting;
    StreamState mainStreamState = StreamState::Unknown;
    StreamState subStreamState = StreamState::Unknown;
    QString mainStreamError;
    QString subStreamError;
    // 지금 엔진이 이 카메라를 녹화하고 있는가 (녹화 세션이 있다). 실행 중의 상태이고 저장하지 않는다:
    // RecordManager 가 DeviceRegistry::setRecording 으로 써 넣고, camera.status 로 클라이언트에 간다.
    bool recording = false;
    // 녹화 세션은 있는데 녹화 파일을 쓰지 못하고 있을 때의 사유 (그동안 recording 은 false 다). 실행 중의 상태, 저장하지 않는다.
    QString recordError;
    // 이 카메라를 녹화하는가. 끄면 엔진이 녹화 세션을 만들지 않는다(라이브와 AI 분석은 그대로:
    // 필요할 때만 스트림을 연다). DB 에 저장된다 (cameras.record). 위의 recording 은 "지금 녹화 중"이고 이것은 설정이다.
    bool recordEnabled = true;
    // 주간 녹화 일정 (record_schedule.h: 글자 168개, 빈 글자 = 항상). recordEnabled 가 켜져 있을 때만 뜻이 있다.
    // DB 에 저장된다 (cameras.record_schedule).
    QString recordSchedule;
    // AI 분석(주기 캡처)의 대상인가. 끄면 이 카메라는 캡처하지 않는다(녹화와 라이브는 그대로). DB 에 저장된다
    bool analysisEnabled = true;
    // 이 카메라의 캡처 간격(초). 0 이면 시스템 설정(analysis/captureIntervalSeconds)을 따른다. 5~3600. DB 에 저장된다
    int captureIntervalSeconds = 0;
    // 카메라 트리에서 이 카메라가 들어가는 그룹의 이름. 빈 글자 = 기본 그룹. 그룹은 따로 저장하지 않는다:
    // 같은 이름을 가진 카메라가 있는 동안만 있다. 최대 kMaxGroupLength 자. DB 에 저장된다 (cameras.group_name)
    QString group;
    static constexpr int kMaxGroupLength = 64;
    QDateTime lastSeen;
    
    static CameraInfo create(const QString& name, const QString& ip, const QString& model = QString()) {
        CameraInfo info;
        info.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        info.name = name;
        info.model = model;
        info.ip = ip;
        return info;
    }
    
    CameraStatus deriveStatus() const {
        if (mainStreamState == StreamState::Ok || subStreamState == StreamState::Ok) {
            return CameraStatus::Online;
        }
        if (mainStreamState == StreamState::Failed && subStreamState == StreamState::Failed) {
            return CameraStatus::Offline;
        }
        return CameraStatus::Connecting;
    }

    QString getOnvifUrl() const {
        return QString("http://%1:%2%3").arg(ip).arg(port).arg(onvifPath);
    }
    
    QString getDefaultRtspUrl() const {
        return QString("rtsp://%1:554/stream1").arg(ip);
    }
    
    QString getDefaultRtspUrlSub() const {
        return QString("rtsp://%1:554/stream2").arg(ip);
    }
    
    QString getRtspUrl(bool useSubStream) const {
        if (useSubStream) {
            return rtspUrlSub.isEmpty() ? getDefaultRtspUrlSub() : rtspUrlSub;
        }
        return rtspUrl.isEmpty() ? getDefaultRtspUrl() : rtspUrl;
    }
};

#endif // CAMERA_H
