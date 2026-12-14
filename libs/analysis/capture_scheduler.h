#ifndef CAPTURE_SCHEDULER_H
#define CAPTURE_SCHEDULER_H

#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QString>
#include <QTimer>
#include <functional>
#include <memory>
#include "capture_info.h"

class CaptureStore;
class DeviceRegistry;
class StreamHub;
class StreamSubscription;

// 채널별로 일정 간격마다 프레임 한 장을 남긴다 (doc/intelligent-vms-concept.md F-01, 분석의 입력).
//
//   - 얻는 곳: 허브에 메인 스트림이 있으면(녹화 중) 그것을 쓴다. 허브가 최근 GOP 를 갖고 있어 구독하면 바로
//     키프레임이 오므로 카메라 접속이 늘지 않고, 그 한 장만 디코드한다. 메인이 없으면(녹화하지 않는 카메라)
//     demand 로 서브 스트림을 열어 달라고 한다(LiveSessionManager: 구독이 끝나면 잠시 뒤 닫힌다).
//   - 디코드, JPEG 만들기, 파일 쓰기는 스레드 풀에서 한다. 구독 관리와 DB 쓰기는 메인 스레드다.
//   - 파일: <folder>/<cameraId>/<yyyy-MM-dd>/<HHmmss_zzz>.jpg (분석용, 긴 변 1280 이하)와 같은 이름의 _t.jpg (썸네일).
//     날짜와 시각은 녹화 폴더처럼 엔진 PC 의 지역 시각이다.
//   - 간격은 카메라별로 따로 줄 수 있다: CameraInfo::captureIntervalSeconds (0 = 설정의 간격). --capture 는 모두를 덮는다.
//   - 카메라별로 끌 수 있다: CameraInfo::analysisEnabled 가 꺼진 카메라는 캡처하지 않는다 (PUT /cameras/{id} 의 analysis).
//   - 변화가 없으면 건너뛴다(설정 analysis/skipUnchanged, 기본 켜짐): 디코드한 프레임을 그 카메라의 마지막으로
//     "남긴" 캡처와 견주어(FrameGrabber 의 장면 비교) 같으면 파일도 행도 만들지 않는다. 그래서 Analyzer 는 장면이
//     바뀐 장만 받는다. 그래도 analysis/unchangedKeepSeconds(기본 600)마다 한 장은 남긴다: 그 시각에 무엇이 있었는지
//     찾을 수 있어야 하고(주차된 차), 아주 느린 변화(해가 짐)도 따라가야 한다. 엔진을 다시 시작한 뒤 첫 장은 남긴다.
//     화면에 박힌 시계 글자는 매 장 바뀌므로 그대로 견주면 모든 장이 "변했다"가 된다. 그래서 카메라마다 바로 앞
//     장과 견주어 "자주 바뀌는 칸"을 익히고(learnVolatility) 비교에서 뺀다:
//       - 익힐 때는 판정(CELL_DELTA)의 절반인 차이로 본다: 글자 칸의 변화가 판정 기준 근처에서 오르내려도 놓치지 않게.
//       - 최근 캡처 열 장쯤의 평균으로 30 % 넘게 바뀐 칸이 "자주 바뀌는 칸"이 되고, 15 % 아래로 내려가야 풀린다.
//         익히는 데 네 장쯤 걸리고 그동안은 남긴다.
//       - 그런 칸이 MAX_BAND_CELLS 이하면 시계 글자로 보고 그 칸의 글자 띠(위아래 1칸, 좌우 12칸)를 통째로 뺀다
//         (분 자리처럼 드물게 바뀌는 옆 글자까지). 한자리에서 계속 움직이는 작은 것(깜박이는 표시등, 앉아서 일하는
//         사람)도 같은 식으로 빠진다: 그 장면은 unchangedKeepSeconds 마다 한 장으로 남는다.
//       - 더 많고 MAX_VOLATILE_CELLS 이하면 그 칸들만 뺀다(바람에 흔들리는 나무).
//       - 그보다 많으면 늘 움직이는 장면(차가 다니는 길, 사람이 많은 곳)이므로 아무것도 빼지 않는다:
//         그런 카메라는 모든 장이 남는다. 찾지 못하는 것보다 분석을 더 하는 쪽이 낫다.
//   - 정리: 보존 기간이 지난 캡처는 행과 파일을 지우고, 분석용 이미지는 IMAGE_KEEP_HOURS 뒤에 지운다
//     (Analyzer 가 가져갈 때까지만 필요하다. 썸네일은 남는다).
//
// 메인 스레드에서만 쓴다. registry, hub, store 는 이 객체보다 오래 살아야 한다.
class CaptureScheduler : public QObject {
    Q_OBJECT

public:
    static constexpr int CAPTURE_TIMEOUT_MS = 15 * 1000;   // 키프레임을 기다리는 한도
    static constexpr int IMAGE_KEEP_HOURS = 24;
    static constexpr int MAX_BAND_CELLS = 24;              // 자주 바뀌는 칸이 이 이하면 시계 글자로 본다
    static constexpr int MAX_VOLATILE_CELLS = 115;         // 전체 칸의 5 %. 이보다 많으면 늘 움직이는 장면이다

    struct Options {
        QString folder;              // 캡처 파일을 두는 폴더
        int forcedIntervalSeconds = 0;   // 0 이 아니면 설정과 상관없이 이 간격으로 켠다 (실행 옵션 --capture)
    };

    CaptureScheduler(DeviceRegistry* registry, StreamHub* hub, CaptureStore* store, const Options& options,
                     QObject* parent = nullptr);
    ~CaptureScheduler() override;

    // 그 스트림을 허브에 있게 해 달라는 요청 (LiveSessionManager::ensureStream). 없으면 녹화 중인 카메라만 캡처한다.
    void setStreamDemand(std::function<bool(const QString& cameraId, bool subStream)> demand) { m_demand = std::move(demand); }

    void start();
    // 진행 중인 캡처의 구독을 놓는다. 스레드 풀의 일은 끝나도 결과를 버린다.
    void stop();

    bool isEnabled() const { return m_enabled; }
    int intervalSeconds() const { return m_intervalSeconds; }
    quint64 capturedCount() const { return m_captured; }
    quint64 failedCount() const { return m_failed; }
    bool skipsUnchanged() const { return m_skipUnchanged; }
    quint64 unchangedCount() const { return m_unchanged; }     // 장면이 그대로라 남기지 않은 횟수
    QDateTime lastCaptureTime() const { return m_lastCapture; }
    QString folder() const { return m_options.folder; }

signals:
    void captured(const CaptureInfo& capture);

private:
    struct Pending {
        std::shared_ptr<StreamSubscription> subscription;
        QString key;
        QString codec;
        bool subStream = false;
        QElapsedTimer started;
    };
    struct CameraState {
        qint64 nextDueMs = 0;       // 다음 캡처 시각 (엔진 시작부터의 ms)
        qint64 intervalMs = 0;      // 이 카메라에 쓰고 있는 간격. 바뀌면 다음 시각을 다시 잡는다
        qint64 lastFrameMs = 0;     // 마지막으로 캡처한 프레임의 수신 시각. 같은 프레임을 두 번 남기지 않기 위함
        bool failing = false;       // 직전 시도가 실패했다 (같은 경고를 되풀이하지 않기 위함)
        QByteArray signature;       // 마지막으로 남긴 캡처의 장면 서명 (FrameGrabber). 비어 있으면 다음 장은 남긴다
        qint64 lastStoredMs = 0;    // 그 캡처를 남긴 시각 (엔진 시작부터의 ms)
        QByteArray lastSignature;   // 바로 앞 캡처(남겼든 건너뛰었든)의 서명: 매번 바뀌는 칸을 익히는 데 쓴다
        QList<float> volatility;    // 칸마다 "바로 앞 장과 달랐던" 비율 (최근 것에 무게를 둔 평균, 0~1)
        QByteArray hot;             // 자주 바뀌는 칸 (1). volatility 에 켜짐·꺼짐 기준을 따로 적용한 것
        QByteArray mask;            // 비교에서 빼는 칸 (1). 비어 있으면 빼는 칸이 없다
    };

    void readSettings();
    void onTick();
    void beginCapture(const QString& cameraId);
    void drain(const QString& cameraId);
    void finishPending(const QString& cameraId);
    void fail(const QString& cameraId, const QString& reason);
    void onGrabbed(const CaptureInfo& capture, const QString& error, const QByteArray& signature, int changedCells);
    void onUnchanged(const QString& cameraId, int changedCells, const QByteArray& signature);
    void learnVolatility(const QString& cameraId, const QByteArray& signature);
    void purge();

    DeviceRegistry* m_registry;
    StreamHub* m_hub;
    CaptureStore* m_store;
    Options m_options;
    std::function<bool(const QString&, bool)> m_demand;

    QTimer m_tick;
    QTimer m_purgeTimer;
    QElapsedTimer m_clock;
    qint64 m_settingsReadMs = -1;
    bool m_enabled = false;
    int m_intervalSeconds = 30;
    int m_retentionDays = 90;
    bool m_skipUnchanged = true;
    int m_unchangedKeepSeconds = 600;
    bool m_logDecisions = false;     // 환경 변수 VMS_CAPTURE_LOG=1: 캡처마다 달라진 칸 수를 로그에 남긴다 (임계값 조정용)
    QHash<QString, CameraState> m_cameras;
    QHash<QString, Pending> m_pending;
    int m_jobs = 0;                  // 스레드 풀에서 도는 일의 수
    quint64 m_captured = 0;
    quint64 m_failed = 0;
    quint64 m_unchanged = 0;
    QDateTime m_lastCapture;
    std::shared_ptr<bool> m_alive;   // 스레드 풀의 일이 끝났을 때 이 객체가 아직 있는지
};

#endif // CAPTURE_SCHEDULER_H
