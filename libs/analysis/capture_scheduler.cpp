#include "capture_scheduler.h"
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QThreadPool>
#include "app_settings.h"
#include "capture_store.h"
#include "device_registry.h"
#include "frame_grabber.h"
#include "stream_hub.h"

namespace {

constexpr int kSettingsRereadMs = 10 * 1000;
constexpr int kMaxJobs = 4;          // 스레드 풀에 동시에 넣는 디코드 수
constexpr int kPurgeBatch = 500;

bool writeFile(const QString& path, const QByteArray& data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size();
}

} // namespace

CaptureScheduler::CaptureScheduler(DeviceRegistry* registry, StreamHub* hub, CaptureStore* store, const Options& options,
                                   QObject* parent)
    : QObject(parent), m_registry(registry), m_hub(hub), m_store(store), m_options(options),
      m_alive(std::make_shared<bool>(true)) {
    m_logDecisions = qEnvironmentVariableIntValue("VMS_CAPTURE_LOG") > 0;
    m_tick.setInterval(1000);
    connect(&m_tick, &QTimer::timeout, this, &CaptureScheduler::onTick);
    m_purgeTimer.setInterval(60 * 60 * 1000);
    connect(&m_purgeTimer, &QTimer::timeout, this, &CaptureScheduler::purge);
}

CaptureScheduler::~CaptureScheduler() {
    stop();
    *m_alive = false;
}

void CaptureScheduler::start() {
    m_clock.start();
    readSettings();
    m_tick.start();
    m_purgeTimer.start();
    QTimer::singleShot(5000, this, &CaptureScheduler::purge);
}

void CaptureScheduler::stop() {
    m_tick.stop();
    m_purgeTimer.stop();
    const QStringList pending = m_pending.keys();
    for (const QString& cameraId : pending) {
        finishPending(cameraId);
    }
}

// 설정은 돌고 있는 동안에도 바뀔 수 있다(PUT /settings). 가끔 다시 읽어 따라간다.
void CaptureScheduler::readSettings() {
    const AppSettings settings;
    const bool enabled = m_options.forcedIntervalSeconds > 0 || settings.captureEnabled();
    const int interval = m_options.forcedIntervalSeconds > 0 ? m_options.forcedIntervalSeconds
                                                             : settings.captureIntervalSeconds();
    m_retentionDays = settings.captureRetentionDays();
    m_unchangedKeepSeconds = settings.unchangedKeepSeconds();
    if (settings.skipUnchanged() != m_skipUnchanged || m_settingsReadMs < 0) {
        m_skipUnchanged = settings.skipUnchanged();
        if (enabled) {
            qInfo().noquote() << (m_skipUnchanged
                ? QString("Capture: unchanged scenes are skipped (one is kept every %1 s)").arg(m_unchangedKeepSeconds)
                : QString("Capture: every capture is kept (analysis/skipUnchanged is off)"));
        }
    }
    if (enabled != m_enabled || interval != m_intervalSeconds || m_settingsReadMs < 0) {
        m_enabled = enabled;
        m_intervalSeconds = interval;
        m_cameras.clear();   // 새 간격으로 다시 나눠 잡는다
        if (enabled) {
            qInfo().noquote() << QString("Capture: every %1 s per camera, files in %2")
                                     .arg(interval).arg(QDir::toNativeSeparators(m_options.folder));
        } else {
            qInfo() << "Capture: off (analysis/captureEnabled)";
        }
    }
    m_settingsReadMs = m_clock.elapsed();
}

void CaptureScheduler::onTick() {
    const qint64 now = m_clock.elapsed();
    if (now - m_settingsReadMs >= kSettingsRereadMs) {
        readSettings();
    }

    // 너무 오래 기다린 캡처는 접는다 (카메라가 끊겨 있다).
    const QStringList pending = m_pending.keys();
    for (const QString& cameraId : pending) {
        if (m_pending[cameraId].started.elapsed() > CAPTURE_TIMEOUT_MS) {
            fail(cameraId, "no keyframe arrived (camera not connected?)");
        }
    }
    if (!m_enabled) {
        return;
    }

    // 분석 대상에서 뺀 카메라(CameraInfo::analysisEnabled)는 없는 것으로 본다: 상태도 아래에서 지워지므로
    // 다시 켜면 처음부터 시작한다(첫 장은 남긴다).
    QList<CameraInfo> cameras = m_registry->getAllCameras();
    cameras.removeIf([](const CameraInfo& camera) { return !camera.analysisEnabled; });
    int index = 0;
    for (const CameraInfo& camera : cameras) {
        // 카메라에 따로 준 간격이 있으면 그것을 쓴다. 실행 옵션 --capture 는 시험용이라 모든 카메라를 덮는다.
        const int seconds = (camera.captureIntervalSeconds > 0 && m_options.forcedIntervalSeconds <= 0)
                                ? camera.captureIntervalSeconds : m_intervalSeconds;
        const qint64 intervalMs = qint64(seconds) * 1000;
        auto it = m_cameras.find(camera.id);
        if (it == m_cameras.end()) {
            // 처음 보는 카메라: 한꺼번에 몰리지 않게 간격 안에서 고르게 나눠 첫 시각을 잡는다.
            CameraState state;
            state.nextDueMs = now + 1000 + intervalMs * index / qMax(1, int(cameras.size()));
            state.intervalMs = intervalMs;
            it = m_cameras.insert(camera.id, state);
        } else if (it->intervalMs != intervalMs) {
            // 이 카메라의 간격이 바뀌었다 (PUT /cameras/{id}): 새 간격으로 바로 시작한다. 장면 서명은 그대로 둔다.
            qInfo().noquote() << QString("Capture: camera %1 every %2 s").arg(camera.id.left(8)).arg(seconds);
            it->intervalMs = intervalMs;
            it->nextDueMs = now + 1000;
        }
        ++index;
        if (now < it->nextDueMs || m_pending.contains(camera.id) || m_jobs >= kMaxJobs) {
            continue;
        }
        it->nextDueMs += intervalMs;
        if (it->nextDueMs <= now) {
            it->nextDueMs = now + intervalMs;   // 밀렸으면 건너뛴다 (몰아서 찍지 않는다)
        }
        beginCapture(camera.id);
    }
    // 없어진 카메라의 상태를 지운다.
    if (m_cameras.size() > cameras.size()) {
        QSet<QString> known;
        for (const CameraInfo& camera : cameras) {
            known.insert(camera.id);
        }
        for (auto it = m_cameras.begin(); it != m_cameras.end();) {
            it = known.contains(it.key()) ? std::next(it) : m_cameras.erase(it);
        }
    }
}

void CaptureScheduler::beginCapture(const QString& cameraId) {
    Pending pending;
    pending.key = StreamHub::key(cameraId, false);
    if (!m_hub->hasStream(pending.key)) {
        // 녹화하지 않는 카메라: 서브 스트림을 열어 달라고 한다.
        pending.subStream = true;
        pending.key = StreamHub::key(cameraId, true);
        if (!m_hub->hasStream(pending.key) && !(m_demand && m_demand(cameraId, true))) {
            fail(cameraId, "no stream is open for this camera");
            return;
        }
    }
    // wake 는 패킷을 넣는 스레드에서 불린다. 메인 스레드로 넘기기만 한다.
    pending.subscription = m_hub->subscribe(pending.key, [this, cameraId, alive = m_alive]() {
        QMetaObject::invokeMethod(this, [this, cameraId, alive]() {
            if (*alive) {
                drain(cameraId);
            }
        }, Qt::QueuedConnection);
    });
    if (!pending.subscription) {
        fail(cameraId, "the stream is not in the hub");
        return;
    }
    pending.started.start();
    m_pending.insert(cameraId, pending);
    drain(cameraId);   // 보관된 GOP 가 이미 대기열에 들어 있을 수 있다
}

void CaptureScheduler::drain(const QString& cameraId) {
    auto it = m_pending.find(cameraId);
    if (it == m_pending.end()) {
        return;
    }
    it->subscription->beginDrain();
    const QList<StreamItem> items = it->subscription->take(64);
    for (const StreamItem& item : items) {
        if (item.type == StreamItem::Type::Tracks) {
            for (const MediaTrackInfo& track : item.tracks) {
                if (track.kind == "video") {
                    it->codec = track.codec;
                    break;
                }
            }
        } else if (item.type == StreamItem::Type::Closed) {
            fail(cameraId, "the stream was closed");
            return;
        } else if (item.type == StreamItem::Type::Packet && item.packet && item.packet->video
                   && item.packet->keyframe && !it->codec.isEmpty()) {
            // 허브가 보관한 GOP 의 키프레임이 지난번에 캡처한 그 장일 수 있다(키프레임 간격이 캡처 간격보다 길거나
            // 카메라가 멈춰 있을 때). 그러면 다음 키프레임을 기다린다. 끝내 안 오면 시간 초과로 접는다.
            CameraState& state = m_cameras[cameraId];
            if (item.packet->wallClockMs <= state.lastFrameMs) {
                continue;
            }
            state.lastFrameMs = item.packet->wallClockMs;
            // 키프레임 한 장을 얻었다. 구독은 여기서 끝내고 나머지는 스레드 풀에서 한다.
            const MediaPacketPtr packet = item.packet;
            const QString codec = it->codec;
            const bool subStream = it->subStream;
            finishPending(cameraId);

            const QDateTime time = QDateTime::fromMSecsSinceEpoch(packet->wallClockMs).toUTC();
            const QDateTime local = time.toLocalTime();
            const QString folder = QDir(m_options.folder).filePath(cameraId + '/' + local.toString("yyyy-MM-dd"));
            const QString base = QDir(folder).filePath(local.toString("HHmmss_zzz"));
            // 견줄 서명: 건너뛰기가 켜져 있고, 마지막으로 남긴 지 unchangedKeepSeconds 가 안 됐을 때만 준다.
            QByteArray previous;
            if (m_skipUnchanged && !state.signature.isEmpty()
                && m_clock.elapsed() - state.lastStoredMs < qint64(m_unchangedKeepSeconds) * 1000) {
                previous = state.signature;
            }
            const QByteArray mask = state.mask;
            ++m_jobs;
            QThreadPool::globalInstance()->start([this, alive = m_alive, cameraId, codec, packet, time, subStream, folder, base, previous, mask]() {
                CaptureInfo capture;
                capture.cameraId = cameraId;
                capture.time = time;
                capture.source = subStream ? "sub" : "main";
                capture.status = "queued";
                QString error;
                const FrameGrabber::Result grabbed = FrameGrabber::grab(codec, packet->payload, previous, mask);
                if (grabbed.ok && grabbed.unchanged) {
                    const int cells = grabbed.changedCells;
                    const QByteArray signature = grabbed.signature;
                    QMetaObject::invokeMethod(this, [this, alive, cameraId, cells, signature]() {
                        if (*alive) {
                            onUnchanged(cameraId, cells, signature);
                        }
                    }, Qt::QueuedConnection);
                    return;
                }
                if (!grabbed.ok) {
                    error = grabbed.error;
                } else if (!QDir().mkpath(folder)) {
                    error = "cannot create " + folder;
                } else {
                    capture.width = grabbed.width;
                    capture.height = grabbed.height;
                    capture.imagePath = base + ".jpg";
                    capture.thumbPath = base + "_t.jpg";
                    if (!writeFile(capture.imagePath, grabbed.image) || !writeFile(capture.thumbPath, grabbed.thumbnail)) {
                        error = "cannot write " + capture.imagePath + " (disk full?)";
                        QFile::remove(capture.imagePath);
                        QFile::remove(capture.thumbPath);
                    }
                }
                const QByteArray signature = grabbed.signature;
                const int cells = grabbed.changedCells;
                QMetaObject::invokeMethod(this, [this, alive, capture, error, signature, cells]() {
                    if (*alive) {
                        onGrabbed(capture, error, signature, cells);
                    } else if (error.isEmpty()) {
                        QFile::remove(capture.imagePath);
                        QFile::remove(capture.thumbPath);
                    }
                }, Qt::QueuedConnection);
            });
            return;
        }
    }
}

void CaptureScheduler::finishPending(const QString& cameraId) {
    auto it = m_pending.find(cameraId);
    if (it == m_pending.end()) {
        return;
    }
    m_hub->unsubscribe(it->subscription);
    m_pending.erase(it);
}

void CaptureScheduler::fail(const QString& cameraId, const QString& reason) {
    finishPending(cameraId);
    ++m_failed;
    CameraState& state = m_cameras[cameraId];
    if (!state.failing) {
        state.failing = true;
        qWarning().noquote() << QString("Capture: no frame from camera %1: %2").arg(cameraId, reason);
    }
}

// 바로 앞 장과 견주어 칸마다 "자주 바뀌는 정도"를 고치고, 그것으로 비교에서 뺄 칸(mask)을 다시 만든다.
void CaptureScheduler::learnVolatility(const QString& cameraId, const QByteArray& signature) {
    CameraState& state = m_cameras[cameraId];
    const QByteArray map = FrameGrabber::changeMap(state.lastSignature, signature, FrameGrabber::CELL_DELTA / 2);
    state.lastSignature = signature;
    if (map.isEmpty()) {
        state.volatility.clear();   // 첫 장이거나 크기가 바뀌었다: 처음부터 다시 익힌다
        state.hot.clear();
        state.mask.clear();
        return;
    }
    const int width = FrameGrabber::SIGNATURE_WIDTH;
    const int height = int(map.size()) / width;
    if (state.volatility.size() != map.size()) {
        state.volatility = QList<float>(map.size(), 0.0f);
        state.hot = QByteArray(map.size(), 0);
    }
    // 최근 것에 무게를 둔 평균(열 장쯤). 0 에서 시작해 네 번 내리 바뀌면 0.34 로 켜진다.
    constexpr float kOn = 0.30f;
    constexpr float kOff = 0.15f;
    QList<int> hot;
    for (int i = 0; i < map.size(); ++i) {
        const float value = state.volatility[i] * 0.9f + (map[i] ? 0.1f : 0.0f);
        state.volatility[i] = value;
        if (value >= kOn) {
            state.hot[i] = 1;
        } else if (value < kOff) {
            state.hot[i] = 0;
        }
        if (state.hot[i]) {
            hot.append(i);
        }
    }
    QByteArray mask;
    const bool bands = hot.size() <= MAX_BAND_CELLS;
    if (!hot.isEmpty() && hot.size() <= MAX_VOLATILE_CELLS) {
        mask = QByteArray(map.size(), 0);
        for (int index : std::as_const(hot)) {
            const int x = index % width;
            const int y = index / width;
            if (!bands) {
                mask[index] = 1;
                continue;
            }
            for (int row = qMax(0, y - 1); row <= qMin(height - 1, y + 1); ++row) {
                for (int column = qMax(0, x - 12); column <= qMin(width - 1, x + 12); ++column) {
                    mask[row * width + column] = 1;
                }
            }
        }
    }
    // 로그: 빼는 칸이 생기거나 없어질 때만.
    if (mask.isEmpty() != state.mask.isEmpty()) {
        if (!mask.isEmpty()) {
            qInfo().noquote() << QString("Capture: camera %1: %2 cell(s) change in most frames (on-screen clock?); "
                                         "ignoring %3 of %4 cells when comparing scenes")
                                     .arg(cameraId).arg(hot.size()).arg(mask.count(char(1))).arg(mask.size());
        } else if (hot.isEmpty()) {
            qInfo().noquote() << QString("Capture: camera %1: comparing the whole picture again").arg(cameraId);
        } else {
            qInfo().noquote() << QString("Capture: camera %1: %2 cells change in most frames (a busy scene); "
                                         "every capture is kept").arg(cameraId).arg(hot.size());
        }
    }
    state.mask = mask;
}

// 장면이 마지막으로 남긴 캡처와 같다: 아무것도 남기지 않는다.
void CaptureScheduler::onUnchanged(const QString& cameraId, int changedCells, const QByteArray& signature) {
    --m_jobs;
    ++m_unchanged;
    learnVolatility(cameraId, signature);
    CameraState& state = m_cameras[cameraId];
    if (state.failing) {
        state.failing = false;
        qInfo().noquote() << QString("Capture: camera %1 is giving frames again").arg(cameraId);
    }
    if (m_logDecisions) {
        qInfo().noquote() << QString("Capture: %1 unchanged (%2 cell(s) differ), skipped").arg(cameraId).arg(changedCells);
    }
}

void CaptureScheduler::onGrabbed(const CaptureInfo& grabbed, const QString& error, const QByteArray& signature, int changedCells) {
    --m_jobs;
    if (!error.isEmpty()) {
        fail(grabbed.cameraId, error);
        return;
    }
    CaptureInfo capture = grabbed;
    if (!m_store->addCapture(&capture)) {
        QFile::remove(capture.imagePath);
        QFile::remove(capture.thumbPath);
        fail(capture.cameraId, "cannot write to analysis.db");
        return;
    }
    ++m_captured;
    m_lastCapture = capture.time;
    learnVolatility(capture.cameraId, signature);
    CameraState& state = m_cameras[capture.cameraId];
    state.signature = signature;
    state.lastStoredMs = m_clock.elapsed();
    if (state.failing) {
        state.failing = false;
        qInfo().noquote() << QString("Capture: camera %1 is giving frames again").arg(capture.cameraId);
    }
    if (m_logDecisions) {
        qInfo().noquote() << QString("Capture: %1 kept (%2)").arg(capture.cameraId,
            changedCells < 0 ? QString("nothing to compare with") : QString("%1 cell(s) differ").arg(changedCells));
    }
    emit captured(capture);
}

// 보존 기간이 지난 캡처를 지우고, 오래된 분석용 이미지를 지운다. 한 번에 kPurgeBatch 개씩(메인 스레드를 오래 잡지 않게).
void CaptureScheduler::purge() {
    const QDateTime now = QDateTime::currentDateTimeUtc();
    int removed = 0;
    const QList<CaptureInfo> expired = m_store->capturesBefore(now.addDays(-m_retentionDays), kPurgeBatch);
    for (const CaptureInfo& capture : expired) {
        if (!capture.imagePath.isEmpty()) {
            QFile::remove(capture.imagePath);
        }
        QFile::remove(capture.thumbPath);
        QDir().rmdir(QFileInfo(capture.thumbPath).absolutePath());   // 비었을 때만 지워진다
        m_store->removeCapture(capture.id);
        ++removed;
    }
    int images = 0;
    const QList<CaptureInfo> old = m_store->capturesWithImageBefore(now.addSecs(-IMAGE_KEEP_HOURS * 3600), kPurgeBatch);
    for (const CaptureInfo& capture : old) {
        QFile::remove(capture.imagePath);
        m_store->clearImagePath(capture.id);
        ++images;
    }
    if (removed > 0 || images > 0) {
        qInfo().noquote() << QString("Capture: removed %1 expired capture(s) and %2 old analysis image(s)").arg(removed).arg(images);
    }
    if (removed == kPurgeBatch || images == kPurgeBatch) {
        QTimer::singleShot(2000, this, &CaptureScheduler::purge);   // 더 남았다
    }
}
