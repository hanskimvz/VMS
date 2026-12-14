#include "playback_view.h"
#include "event_kind.h"
#include "snapshot.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDateTimeEdit>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QMenu>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QNetworkReply>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStandardPaths>
#include <QVBoxLayout>

#include "api_json.h"
#include "camera_directory.h"
#include "engine_client.h"
#include "media_stream.h"
#include "stream_receiver.h"
#include "timeline_widget.h"
#include "video_widget.h"

namespace {

constexpr qint64 DAY_MS = 24LL * 60 * 60 * 1000;
// 이벤트로 건너뛸 때 이벤트보다 이만큼 앞에서 재생을 시작한다 (무슨 일이 있었는지 앞부분부터 보이도록).
constexpr qint64 EVENT_LEAD_MS = 3000;
// 함께 보는 화면이 주 화면과 이보다 많이 벌어지면(× 배속) 맞춘다. 키 프레임 간격과 디코드 지연보다 넉넉해야 한다.
constexpr qint64 SYNC_TOLERANCE_MS = 2500;
// 세워 둔 화면은 주 화면이 이만큼 가까이 오면 다시 재생한다.
constexpr qint64 SYNC_RESUME_MS = 300;
// 위치를 옮긴 뒤 이 시간 동안은 다시 맞추지 않는다 (새 위치의 그림이 올 때까지).
constexpr qint64 SYNC_SETTLE_MS = 3000;

// 타임라인에 보여 줄 한 줄: "14:03:21  Motion  IsMotion=true"
QString eventText(const CameraEvent& event) {
    if (event.topic.startsWith("user:Bookmark")) {
        return event.time.toLocalTime().toString("HH:mm:ss") + QStringLiteral("  \u2605 ") + event.data;
    }
    QString text = event.time.toLocalTime().toString("HH:mm:ss") + "  " + EventKind::name(event.topic);
    if (!event.data.isEmpty()) {
        text += "  " + event.data;
    }
    return text;
}

} // namespace

PlaybackView::PlaybackView(QWidget* parent)
    : QWidget(parent)
{
    setupUi();

    // 오늘을 보고 있으면 녹화가 계속 늘어난다. 30초마다 구간을 다시 읽는다.
    m_reloadTimer.setInterval(30 * 1000);
    connect(&m_reloadTimer, &QTimer::timeout, this, [this]() {
        if (isVisible() && m_dateEdit->date() == QDate::currentDate()) {
            loadTimeline();
        }
    });
    m_reloadTimer.start();

    m_syncTimer.setInterval(1000);
    connect(&m_syncTimer, &QTimer::timeout, this, &PlaybackView::syncCompanions);
}

PlaybackView::~PlaybackView() {
    closeStream();
    qDeleteAll(m_companions);   // 위젯과 연결은 이 위젯의 자식이라 따로 지워진다
    m_companions.clear();
}

void PlaybackView::setupUi() {
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(4);
    mainLayout->setContentsMargins(4, 4, 4, 4);

    // 위: 무엇을 볼지
    QHBoxLayout* selectLayout = new QHBoxLayout();
    selectLayout->setSpacing(8);
    selectLayout->addWidget(new QLabel(tr("playback_view.camera_label"), this));
    m_cameraCombo = new QComboBox(this);
    m_cameraCombo->setMinimumWidth(220);
    selectLayout->addWidget(m_cameraCombo);
    selectLayout->addSpacing(12);
    selectLayout->addWidget(new QLabel(tr("playback_view.date_label"), this));
    m_dateEdit = new QDateEdit(QDate::currentDate(), this);
    m_dateEdit->setCalendarPopup(true);
    m_dateEdit->setDisplayFormat("yyyy-MM-dd");
    selectLayout->addWidget(m_dateEdit);
    QPushButton* refreshButton = new QPushButton(tr("common.refresh"), this);
    selectLayout->addWidget(refreshButton);
    m_companionButton = new QPushButton(tr("playback_view.companions"), this);
    m_companionButton->setToolTip(tr("playback_view.companions_tooltip"));
    selectLayout->addWidget(m_companionButton);
    connect(m_companionButton, &QPushButton::clicked, this, &PlaybackView::showCompanionMenu);
    selectLayout->addSpacing(12);
    m_statusLabel = new QLabel(this);
    selectLayout->addWidget(m_statusLabel, 1);
    mainLayout->addLayout(selectLayout);

    QSplitter* splitter = new QSplitter(Qt::Vertical, this);

    m_videoArea = new QWidget(splitter);
    m_videoLayout = new QGridLayout(m_videoArea);
    m_videoLayout->setContentsMargins(0, 0, 0, 0);
    m_videoLayout->setSpacing(2);
    m_videoWidget = new VideoWidget(m_videoArea);
    splitter->addWidget(m_videoArea);
    arrangeVideos();

    QWidget* controlsContainer = new QWidget(splitter);
    QVBoxLayout* controlsLayout = new QVBoxLayout(controlsContainer);
    controlsLayout->setSpacing(4);
    controlsLayout->setContentsMargins(0, 0, 0, 0);

    m_timeline = new TimelineWidget(controlsContainer);
    m_timeline->setMinimumHeight(80);
    m_timeline->setDuration(DAY_MS);
    m_timeline->setToolTip(tr("playback_view.timeline_tooltip"));
    controlsLayout->addWidget(m_timeline);

    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->setSpacing(8);

    m_playButton = new QPushButton(tr("common.play"), controlsContainer);
    m_playButton->setFixedWidth(80);
    buttonLayout->addWidget(m_playButton);

    m_stopButton = new QPushButton(tr("common.stop"), controlsContainer);
    m_stopButton->setFixedWidth(80);
    buttonLayout->addWidget(m_stopButton);

    m_stepButton = new QPushButton(tr("playback_view.step"), controlsContainer);
    m_stepButton->setFixedWidth(80);
    m_stepButton->setToolTip(tr("playback_view.step_tooltip"));
    buttonLayout->addWidget(m_stepButton);

    m_exportButton = new QPushButton(tr("playback_view.save_clip"), controlsContainer);
    m_exportButton->setToolTip(tr("playback_view.save_clip_tooltip"));
    buttonLayout->addWidget(m_exportButton);

    m_snapshotButton = new QPushButton(tr("playback_view.snapshot"), controlsContainer);
    m_snapshotButton->setToolTip(tr("playback_view.snapshot_tooltip"));
    buttonLayout->addWidget(m_snapshotButton);

    m_bookmarkButton = new QPushButton(tr("playback_view.bookmark"), controlsContainer);
    m_bookmarkButton->setToolTip(tr("playback_view.bookmark_tooltip"));
    buttonLayout->addWidget(m_bookmarkButton);
    connect(m_bookmarkButton, &QPushButton::clicked, this, &PlaybackView::showBookmarkMenu);

    m_prevEventButton = new QPushButton(tr("playback_view.prev_event"), controlsContainer);
    m_prevEventButton->setToolTip(tr("playback_view.event_step_tooltip"));
    buttonLayout->addWidget(m_prevEventButton);
    m_nextEventButton = new QPushButton(tr("playback_view.next_event"), controlsContainer);
    m_nextEventButton->setToolTip(tr("playback_view.event_step_tooltip"));
    buttonLayout->addWidget(m_nextEventButton);
    m_prevEventButton->setEnabled(false);
    m_nextEventButton->setEnabled(false);
    m_eventFilterCombo = new QComboBox(controlsContainer);
    m_eventFilterCombo->setToolTip(tr("playback_view.event_filter_tooltip"));
    m_eventFilterCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_eventFilterCombo->addItem(tr("playback_view.event_filter_all"), QString());
    m_eventFilterCombo->setEnabled(false);
    buttonLayout->addWidget(m_eventFilterCombo);
    connect(m_eventFilterCombo, &QComboBox::currentIndexChanged, this, [this]() { showEventMarkers(); });

    buttonLayout->addSpacing(20);

    m_timeLabel = new QLabel("--:--:--", controlsContainer);
    m_timeLabel->setStyleSheet("font-family: monospace; font-size: 13px;");
    buttonLayout->addWidget(m_timeLabel);

    buttonLayout->addStretch();

    // 타임라인에 보이는 범위. 하루 눈금에서는 1픽셀이 1분쯤이라 몰려 있는 이벤트는 좁혀야 구별된다.
    buttonLayout->addWidget(new QLabel(tr("playback_view.span_label"), controlsContainer));
    m_spanCombo = new QComboBox(controlsContainer);
    m_spanCombo->addItem(tr("playback_view.span_day"), qint64(DAY_MS));
    for (int hours : {6, 1}) {
        m_spanCombo->addItem(tr("playback_view.span_hours").arg(hours), qint64(hours) * 3600 * 1000);
    }
    for (int minutes : {10, 2}) {
        m_spanCombo->addItem(tr("playback_view.span_minutes").arg(minutes), qint64(minutes) * 60 * 1000);
    }
    m_spanCombo->setToolTip(tr("playback_view.span_tooltip"));
    buttonLayout->addWidget(m_spanCombo);
    buttonLayout->addSpacing(12);
    connect(m_spanCombo, &QComboBox::activated, this, [this](int index) {
        m_timeline->showSpanAround(m_spanCombo->itemData(index).toLongLong(), m_timeline->currentPosition());
    });
    // 휠로 바꾼 범위는 목록에 없는 길이일 수 있다: 그때는 고른 항목을 비우고 길이를 글로 보여 준다.
    connect(m_timeline, &TimelineWidget::viewSpanChanged, this, [this](int64_t span) {
        const int index = m_spanCombo->findData(qint64(span));
        const qint64 minutes = qMax<qint64>(1, (span + 30000) / 60000);
        m_spanCombo->setPlaceholderText(minutes >= 120 ? tr("playback_view.span_hours").arg(QString::number(minutes / 60.0, 'f', 1))
                                                       : tr("playback_view.span_minutes").arg(minutes));
        m_spanCombo->setCurrentIndex(index);
    });

    buttonLayout->addWidget(new QLabel(tr("playback_view.speed_label"), controlsContainer));
    m_speedCombo = new QComboBox(controlsContainer);
    for (double speed : {0.25, 0.5, 1.0, 2.0, 4.0, 8.0, 16.0}) {
        m_speedCombo->addItem(QString("%1x").arg(speed), speed);
    }
    m_speedCombo->setCurrentIndex(2);
    m_speedCombo->setToolTip(tr("playback_view.speed_tooltip"));
    buttonLayout->addWidget(m_speedCombo);

    controlsLayout->addLayout(buttonLayout);

    splitter->addWidget(controlsContainer);
    splitter->setSizes({700, 150});
    mainLayout->addWidget(splitter, 1);

    connect(m_playButton, &QPushButton::clicked, this, &PlaybackView::onPlayPause);
    connect(m_stopButton, &QPushButton::clicked, this, &PlaybackView::onStop);
    connect(m_stepButton, &QPushButton::clicked, this, &PlaybackView::onStep);
    connect(m_exportButton, &QPushButton::clicked, this, &PlaybackView::onExport);
    connect(m_snapshotButton, &QPushButton::clicked, this, &PlaybackView::saveSnapshot);
    connect(m_prevEventButton, &QPushButton::clicked, this, [this]() { onEventStep(-1); });
    connect(m_nextEventButton, &QPushButton::clicked, this, [this]() { onEventStep(+1); });
    connect(m_speedCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &PlaybackView::onSpeedChanged);
    connect(m_timeline, &TimelineWidget::positionClicked, this, &PlaybackView::onTimelineClicked);
    connect(refreshButton, &QPushButton::clicked, this, &PlaybackView::loadTimeline);
    connect(m_dateEdit, &QDateEdit::dateChanged, this, [this]() {
        onStop();
        loadTimeline();
    });
    connect(m_cameraCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
        onStop();
        // 주 화면으로 고른 카메라는 함께 보는 쪽에서 뺀다.
        for (Companion* companion : std::as_const(m_companions)) {
            if (companion->cameraId == selectedCameraId()) {
                removeCompanion(companion);
                break;
            }
        }
        loadTimeline();
    });

    setState(State::Stopped);
}

void PlaybackView::setEngine(EngineClient* client, CameraDirectory* cameras) {
    m_client = client;
    m_cameras = cameras;

    m_media = new MediaStream(m_client, this);
    connect(m_media, &MediaStream::infoReceived, this, [this](const QList<MediaTrackInfo>& tracks) {
        if (m_receiver) {
            m_receiver->setRelayTracks(tracks);
        }
    });
    connect(m_media, &MediaStream::frameReceived, this, [this](const MediaFrameHeader& header, const QByteArray& payload) {
        if (m_receiver) {
            m_receiver->pushRelayFrame(header, payload);
        }
    });
    connect(m_media, &MediaStream::gapReceived, this, [this](const QDateTime& from, const QDateTime& to) {
        qInfo() << "Playback: gap" << from.toString(Qt::ISODateWithMs) << "->" << to.toString(Qt::ISODateWithMs);
        showStatus(tr("playback_view.gap_skipped").arg(from.toLocalTime().toString("HH:mm:ss"),
                                                       to.toLocalTime().toString("HH:mm:ss")));
    });
    connect(m_media, &MediaStream::endReceived, this, [this]() {
        qInfo() << "Playback: end of recordings, last picture at"
                << QDateTime::fromMSecsSinceEpoch(m_positionMs).toUTC().toString(Qt::ISODateWithMs);
        showStatus(tr("playback_view.end_of_recordings"));
        setState(State::Ended);
    });
    connect(m_media, &MediaStream::failed, this, [this](const QString& code, const QString& message) {
        qWarning() << "Playback: failed" << code << message;
        showStatus(tr("playback_view.playback_failed").arg(code, message));
    });
    connect(m_media, &MediaStream::closed, this, [this]() {
        // 엔진이 끊었다(엔진 종료, 오류). 화면은 마지막 그림을 둔 채 멈춘다.
        closeStream();
        setState(State::Stopped);
    });

    connect(m_cameras, &CameraDirectory::cameraAdded, this, &PlaybackView::refreshCameraList);
    connect(m_cameras, &CameraDirectory::cameraRemoved, this, &PlaybackView::refreshCameraList);
    connect(m_cameras, &CameraDirectory::cameraRemoved, this, [this](const QString& id) {
        for (Companion* companion : std::as_const(m_companions)) {
            if (companion->cameraId == id) {
                removeCompanion(companion);
                break;
            }
        }
    });
    connect(m_cameras, &CameraDirectory::cameraUpdated, this, &PlaybackView::refreshCameraList);
    // 엔진에 (다시) 붙으면 구간을 새로 읽는다.
    connect(m_client, &EngineClient::connected, this, &PlaybackView::loadTimeline);
    // 보고 있는 카메라·날짜에 새 이벤트가 생기면 바로 표시한다.
    connect(m_client, &EngineClient::eventReceived, this, [this](const QString& type, const QJsonObject& data) {
        if (type == "event.removed") {
            // 북마크가 지워졌다 (이 화면에서든 다른 클라이언트에서든).
            const QString id = data.value("id").toString();
            if (m_events.removeIf([&id](const CameraEvent& event) { return event.id == id; }) > 0) {
                refreshEventFilter();
                showEventMarkers();
            }
            return;
        }
        if (type != "event.camera") {
            return;
        }
        const CameraEvent event = ApiJson::cameraEventFromJson(data);
        if (event.cameraId != selectedCameraId() || !event.time.isValid()
                || event.time < dayStart() || event.time >= dayStart().addDays(1)) {
            return;
        }
        auto place = std::upper_bound(m_events.begin(), m_events.end(), event,
            [](const CameraEvent& a, const CameraEvent& b) { return a.time < b.time; });
        m_events.insert(place, event);
        refreshEventFilter();
        showEventMarkers();
    });
    refreshCameraList();
}

void PlaybackView::refreshCameraList() {
    if (!m_cameras) {
        return;
    }
    const QString previous = selectedCameraId();
    {
        // 목록을 다시 채우는 동안에는 "카메라를 바꿨다"로 처리하지 않는다 (재생이 멈추면 안 된다).
        const QSignalBlocker blocker(m_cameraCombo);
        m_cameraCombo->clear();
        const QList<CameraInfo> cameras = m_cameras->getAllCameras();
        for (const CameraInfo& camera : cameras) {
            m_cameraCombo->addItem(camera.name.isEmpty() ? camera.ip : camera.name, camera.id);
        }
        const int index = m_cameraCombo->findData(previous);
        m_cameraCombo->setCurrentIndex(index >= 0 ? index : (m_cameraCombo->count() > 0 ? 0 : -1));
    }
    if (selectedCameraId() != previous) {
        onStop();
        loadTimeline();
    }
}

void PlaybackView::setCameraId(const QString& cameraId) {
    const int index = m_cameraCombo->findData(cameraId);
    if (index < 0) {
        return;
    }
    if (m_dateEdit->date() != QDate::currentDate()) {
        const QSignalBlocker blocker(m_dateEdit);
        m_dateEdit->setDate(QDate::currentDate());
    }
    if (index != m_cameraCombo->currentIndex()) {
        m_cameraCombo->setCurrentIndex(index);   // currentIndexChanged 가 구간을 불러온다
    } else {
        loadTimeline();
    }
}

void PlaybackView::setTimelineSpanMinutes(int minutes) {
    if (minutes > 0) {
        m_timeline->showSpanAround(qint64(minutes) * 60 * 1000, m_timeline->currentPosition());
    }
}

void PlaybackView::startAt(const QString& cameraId, const QDateTime& time) {
    const int index = m_cameraCombo->findData(cameraId);
    if (index < 0 || !time.isValid()) {
        return;
    }
    {
        const QSignalBlocker blockDate(m_dateEdit);
        const QSignalBlocker blockCamera(m_cameraCombo);
        m_dateEdit->setDate(time.toLocalTime().date());
        m_cameraCombo->setCurrentIndex(index);
    }
    loadTimeline();
    playFrom(time);
}

void PlaybackView::onExport() {
    if (m_download) {
        m_download->abort();   // 받는 중이면 같은 단추가 취소다
        return;
    }
    if (m_exportLookup) {
        return;
    }
    // 보고 있는 위치부터. 아직 재생한 적이 없으면 그날의 첫 녹화부터.
    const QString cameraId = m_playingCameraId.isEmpty() ? selectedCameraId() : m_playingCameraId;
    const QDateTime time = m_positionMs > 0 ? QDateTime::fromMSecsSinceEpoch(m_positionMs) : firstRecordedTime();
    if (cameraId.isEmpty() || !time.isValid()) {
        showStatus(tr("playback_view.no_recordings"));
        return;
    }

    // 시작 시각과 길이를 묻는다.
    QDialog dialog(this);
    dialog.setWindowTitle(tr("playback_view.clip_title"));
    auto* form = new QFormLayout(&dialog);
    auto* startEdit = new QDateTimeEdit(time.toLocalTime(), &dialog);
    startEdit->setDisplayFormat("yyyy-MM-dd HH:mm:ss");
    auto* lengthCombo = new QComboBox(&dialog);
    for (const int seconds : {10, 30, 60, 120, 300, 600, 1800, 3600}) {
        lengthCombo->addItem(seconds < 60 ? tr("playback_view.clip_length_seconds").arg(seconds)
                                          : tr("playback_view.clip_length_minutes").arg(seconds / 60), seconds);
    }
    lengthCombo->setCurrentIndex(lengthCombo->findData(m_clipSeconds));
    auto* note = new QLabel(tr("playback_view.clip_note"), &dialog);
    note->setWordWrap(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(tr("playback_view.clip_start"), startEdit);
    form->addRow(tr("playback_view.clip_length"), lengthCombo);
    // 함께 재생 중인 카메라가 있으면 같은 구간을 그 카메라들 것도 받을지 묻는다.
    QCheckBox* companionsCheck = nullptr;
    if (!m_companions.isEmpty() && cameraId == m_playingCameraId) {
        companionsCheck = new QCheckBox(tr("playback_view.clip_with_companions").arg(m_companions.size()), &dialog);
        companionsCheck->setChecked(m_clipWithCompanions);
        form->addRow(companionsCheck);
    }
    form->addRow(note);
    form->addRow(buttons);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    m_clipSeconds = lengthCombo->currentData().toInt();
    const QDateTime from = startEdit->dateTime();
    QStringList also;
    if (companionsCheck) {
        m_clipWithCompanions = companionsCheck->isChecked();
        if (m_clipWithCompanions) {
            for (const Companion* companion : std::as_const(m_companions)) {
                also.append(companion->cameraId);
            }
        }
    }
    exportRange(cameraId, from, from.addSecs(m_clipSeconds), QString(), also);
}

void PlaybackView::exportRange(const QString& cameraId, const QDateTime& from, const QDateTime& to, const QString& filePath,
                               const QStringList& alsoCameras) {
    if (!m_client || !m_client->isConnected()) {
        showStatus(tr("playback_view.engine_not_connected"));
        return;
    }
    if (m_download || m_exportLookup || !from.isValid() || to <= from) {
        return;
    }
    QString target = filePath;
    if (target.isEmpty()) {
        QString name = m_cameras ? m_cameras->getCamera(cameraId).name : QString();
        name.replace(QRegularExpression(R"([\\/:*?"<>|])"), "_");
        const QString suggested = QDir(QStandardPaths::writableLocation(QStandardPaths::MoviesLocation))
            .filePath(QString("%1_%2.mkv").arg(name.isEmpty() ? QString("camera") : name,
                                               from.toLocalTime().toString("yyyyMMdd_HHmmss")));
        target = QFileDialog::getSaveFileName(this, tr("playback_view.save_clip"), suggested,
                                              tr("playback_view.save_clip_filter"));
        if (target.isEmpty() || m_download || !m_client) {
            return;
        }
    }
    // 함께 저장할 카메라들: 첫 파일 옆에 "<첫 파일 이름>_<카메라 이름>.mkv". 같은 이름의 카메라나 이미 있는
    // 파일과 겹치면 _2, _3 ... 을 붙인다 (첫 파일만 사용자가 덮어쓰기를 확인했다).
    m_clipQueue.clear();
    const QFileInfo first(target);
    QStringList used{first.fileName().toLower()};
    for (const QString& other : alsoCameras) {
        if (other == cameraId || other.isEmpty()) {
            continue;
        }
        QString name = m_cameras ? m_cameras->getCamera(other).name : QString();
        name.replace(QRegularExpression(R"([\\/:*?"<>|])"), "_");
        if (name.isEmpty()) {
            name = other.left(8);
        }
        const QString suffix = first.suffix().isEmpty() ? QString("mkv") : first.suffix();
        QString fileName;
        for (int n = 1; ; ++n) {
            fileName = QString("%1_%2%3.%4").arg(first.completeBaseName(), name, n > 1 ? QString("_%1").arg(n) : QString(), suffix);
            if (!used.contains(fileName.toLower()) && !QFileInfo::exists(first.dir().filePath(fileName))) {
                break;
            }
        }
        used.append(fileName.toLower());
        m_clipQueue.append({other, from, to, first.dir().filePath(fileName)});
    }
    m_clipTotal = 1 + m_clipQueue.size();
    m_clipIndex = 0;
    m_clipSaved = 0;
    m_clipFolder = first.absolutePath();
    startClipJob({cameraId, from, to, target});
}

void PlaybackView::startClipJob(const ClipJob& job) {
    ++m_clipIndex;
    QString range = QString("%1 - %2").arg(job.from.toLocalTime().toString("HH:mm:ss"), job.to.toLocalTime().toString("HH:mm:ss"));
    if (m_clipTotal > 1) {
        range = QString("(%1/%2) %3").arg(m_clipIndex).arg(m_clipTotal).arg(range);
    }
    qInfo().noquote() << QString("Playback: saving clip %1 - %2 UTC of %3 to %4")
                             .arg(job.from.toUTC().toString(Qt::ISODateWithMs), job.to.toUTC().toString(Qt::ISODateWithMs),
                                  job.cameraId, job.target);
    beginDownload(range, job.target, tr("playback_view.save_clip_preparing").arg(range),
        [this, job](std::function<void(qint64, qint64)> progress, std::function<void(const ApiResult&)> done) {
            return m_client->downloadClip(job.cameraId, job.from, job.to, job.target, this, std::move(progress), std::move(done));
        });
}

void PlaybackView::beginDownload(const QString& range, const QString& target, const QString& firstStatus,
                                 const std::function<QNetworkReply*(std::function<void(qint64, qint64)>,
                                                                    std::function<void(const ApiResult&)>)>& start) {
    m_exportButton->setText(tr("common.cancel"));
    showStatus(firstStatus);
    m_download = start(
        [this, range](qint64 received, qint64 total) {
            if (total > 0) {
                showStatus(tr("playback_view.save_clip_progress")
                               .arg(range).arg(received / (1024 * 1024)).arg(total / (1024 * 1024)));
            }
        },
        [this, target](const ApiResult& done) {
            m_download.clear();
            m_exportButton->setText(tr("playback_view.save_clip"));
            if (m_clipTotal > 1) {
                // 여러 카메라: 하나가 안 되어도(녹화가 없는 카메라) 나머지는 받는다. 취소는 전부를 그만둔다.
                if (done.ok) {
                    ++m_clipSaved;
                    qInfo().noquote() << "Playback: clip saved to" << target;
                } else {
                    qWarning().noquote() << "Playback: cannot save the clip" << target << ":" << done.errorCode << done.errorMessage;
                }
                const bool cancelled = (done.errorCode == "cancelled");
                if (!cancelled && !m_clipQueue.isEmpty() && m_client && m_client->isConnected()) {
                    startClipJob(m_clipQueue.takeFirst());
                    return;
                }
                const int total = m_clipTotal;
                m_clipQueue.clear();
                m_clipTotal = 0;
                qInfo().noquote() << QString("Playback: %1 of %2 clip(s) saved%3").arg(m_clipSaved).arg(total)
                                         .arg(cancelled ? " (cancelled)" : "");
                showStatus(cancelled ? tr("playback_view.save_clip_cancelled")
                                     : tr("playback_view.save_clips_done").arg(m_clipSaved).arg(total)
                                           .arg(QDir::toNativeSeparators(m_clipFolder)));
                return;
            }
            if (done.ok) {
                qInfo().noquote() << "Playback: clip saved to" << target;
                showStatus(tr("playback_view.save_clip_done").arg(QDir::toNativeSeparators(target)));
            } else if (done.errorCode == "cancelled") {
                qInfo() << "Playback: saving the clip was cancelled";
                showStatus(tr("playback_view.save_clip_cancelled"));
            } else {
                qWarning() << "Playback: cannot save the clip:" << done.errorCode << done.errorMessage;
                if (done.errorCode == "recording_in_progress") {
                    showStatus(tr("playback_view.save_clip_in_progress"));
                } else if (done.errorCode == "no_recording") {
                    showStatus(tr("playback_view.save_clip_no_recording"));
                } else {
                    showStatus(tr("playback_view.save_clip_failed").arg(done.errorCode, done.errorMessage));
                }
            }
        });
}

void PlaybackView::exportAt(const QString& cameraId, const QDateTime& time, const QString& filePath) {
    if (!m_client || !m_client->isConnected()) {
        showStatus(tr("playback_view.engine_not_connected"));
        return;
    }
    if (m_download || m_exportLookup || !time.isValid()) {
        return;
    }
    m_exportLookup = true;
    m_client->fetchRecordings(cameraId, time, time.addMSecs(1), this,
        [this, cameraId, time, filePath](const ApiResult& result, const QList<RecordingInfo>& recordings) {
            m_exportLookup = false;
            if (!result.ok) {
                showStatus(tr("playback_view.save_clip_failed").arg(result.errorCode, result.errorMessage));
                return;
            }
            RecordingInfo found;
            bool recordingNow = false;
            for (const RecordingInfo& recording : recordings) {
                if (recording.startTime > time) {
                    continue;
                }
                if (!recording.endTime.isValid()) {
                    recordingNow = true;   // 지금 쓰고 있는 세그먼트
                } else if (recording.endTime > time) {
                    found = recording;
                    break;
                }
            }
            if (found.id.isEmpty()) {
                qInfo() << "Playback: no closed segment to save at" << time.toUTC().toString(Qt::ISODateWithMs)
                        << "still recording:" << recordingNow;
                showStatus(recordingNow ? tr("playback_view.save_clip_in_progress") : tr("playback_view.no_recordings"));
                return;
            }

            QString target = filePath;
            if (target.isEmpty()) {
                QString name = m_cameras ? m_cameras->getCamera(cameraId).name : QString();
                name.replace(QRegularExpression(R"([\\/:*?"<>|])"), "_");
                const QString suggested = QDir(QStandardPaths::writableLocation(QStandardPaths::MoviesLocation))
                    .filePath(QString("%1_%2.mkv").arg(name.isEmpty() ? QString("camera") : name,
                                                       found.startTime.toLocalTime().toString("yyyyMMdd_HHmmss")));
                target = QFileDialog::getSaveFileName(this, tr("playback_view.save_clip"), suggested,
                                                      tr("playback_view.save_clip_filter"));
                if (target.isEmpty() || m_download || !m_client) {
                    return;
                }
            }

            const QString range = QString("%1 - %2").arg(found.startTime.toLocalTime().toString("HH:mm:ss"),
                                                         found.endTime.toLocalTime().toString("HH:mm:ss"));
            qInfo().noquote() << QString("Playback: saving segment %1 (%2, %3 bytes) to %4")
                                     .arg(found.id, range).arg(found.fileSize).arg(target);
            const QString recordingId = found.id;
            beginDownload(range, target,
                tr("playback_view.save_clip_progress").arg(range).arg(0).arg(found.fileSize / (1024 * 1024)),
                [this, recordingId, target](std::function<void(qint64, qint64)> progress,
                                            std::function<void(const ApiResult&)> done) {
                    return m_client->downloadRecording(recordingId, target, this, std::move(progress), std::move(done));
                });
        });
}

QString PlaybackView::selectedCameraId() const {
    return m_cameraCombo ? m_cameraCombo->currentData().toString() : QString();
}

QDateTime PlaybackView::dayStart() const {
    return QDateTime(m_dateEdit->date(), QTime(0, 0));
}

QDateTime PlaybackView::firstRecordedTime() const {
    return m_ranges.isEmpty() ? QDateTime() : qMax(m_ranges.first().start, dayStart().toUTC());
}

double PlaybackView::currentSpeed() const {
    return m_speedCombo->currentData().toDouble();
}

void PlaybackView::saveSnapshot() {
    qint64 timeMs = 0;
    const QImage image = m_videoWidget->currentFrame(&timeMs);
    if (image.isNull()) {
        showStatus(tr("common.snapshot_no_picture"));
        return;
    }
    QString path, error;
    const QDateTime time = timeMs > 0 ? QDateTime::fromMSecsSinceEpoch(timeMs) : QDateTime();
    if (Snapshot::save(image, m_videoWidget->cameraName(), time, &path, &error)) {
        showStatus(tr("common.snapshot_saved").arg(path));
    } else {
        qWarning().noquote() << "Snapshot failed:" << error;
        showStatus(tr("common.snapshot_failed").arg(error));
    }
}

void PlaybackView::showStatus(const QString& text) {
    m_statusLabel->setText(text);
}

void PlaybackView::loadTimeline() {
    loadEvents();
    const QString cameraId = selectedCameraId();
    if (!m_client || cameraId.isEmpty()) {
        m_ranges.clear();
        m_timeline->setRecordingSegments({});
        m_timeline->setExtraRows({});
        return;
    }
    if (!m_client->isConnected()) {
        showStatus(tr("playback_view.engine_not_connected"));
        return;
    }
    const QDateTime from = dayStart();
    const QDateTime to = from.addDays(1);
    const int serial = ++m_timelineSerial;
    // 함께 보는 카메라들의 구간도 같이 읽어 주 구간 아래에 그린다.
    QStringList cameraIds{cameraId};
    QStringList companionIds;
    for (Companion* companion : std::as_const(m_companions)) {
        companionIds.append(companion->cameraId);
    }
    cameraIds += companionIds;
    m_client->fetchTimeline(cameraIds, from, to, this,
        [this, serial, cameraId, companionIds, from](const ApiResult& result, const QHash<QString, QList<RecordedRange>>& timeline) {
            if (serial != m_timelineSerial) {
                return;   // 그사이 카메라나 날짜를 바꿨다
            }
            if (!result.ok) {
                showStatus(tr("playback_view.timeline_failed").arg(result.errorCode, result.errorMessage));
                return;
            }
            m_ranges = timeline.value(cameraId);
            auto toSegments = [&from](const QList<RecordedRange>& ranges) {
                QVector<RecordingSegment> segments;
                for (const RecordedRange& range : ranges) {
                    RecordingSegment segment;
                    segment.startTime = qBound<qint64>(0, from.msecsTo(range.start), DAY_MS);
                    segment.endTime = qBound<qint64>(0, from.msecsTo(range.end), DAY_MS);
                    if (segment.endTime > segment.startTime) {
                        segments.append(segment);
                    }
                }
                return segments;
            };
            const QVector<RecordingSegment> segments = toSegments(m_ranges);
            m_timeline->setRecordingSegments(segments);
            QVector<QVector<RecordingSegment>> extraRows;
            for (const QString& id : companionIds) {
                extraRows.append(toSegments(timeline.value(id)));
            }
            m_timeline->setExtraRows(extraRows);
            m_timeline->setMinimumHeight(80 + 14 * int(extraRows.size()));   // 줄이 늘면 띠가 너무 얇아지지 않게
            qInfo() << "Playback: timeline of" << cameraId << from.date().toString(Qt::ISODate)
                    << "has" << segments.size() << "recorded range(s)";
            if (m_state == State::Stopped) {
                showStatus(segments.isEmpty() ? tr("playback_view.no_recordings")
                                              : tr("playback_view.click_timeline"));
            }
        });
}

void PlaybackView::loadEvents() {
    const QString cameraId = selectedCameraId();
    const int serial = ++m_eventSerial;
    if (!m_client || cameraId.isEmpty() || !m_client->isConnected()) {
        m_events.clear();
        refreshEventFilter();
        showEventMarkers();
        return;
    }
    const QDateTime from = dayStart();
    m_client->fetchEvents(cameraId, from, from.addDays(1), this,
        [this, serial, cameraId, from](const ApiResult& result, const QList<CameraEvent>& events) {
            if (serial != m_eventSerial) {
                return;   // 그사이 카메라나 날짜를 바꿨다
            }
            if (!result.ok) {
                // 이벤트가 없어도 재생은 된다. 화면에는 알리지 않고 로그만 남긴다.
                qWarning() << "Playback: cannot load events:" << result.errorCode << result.errorMessage;
                return;
            }
            m_events = events;
            std::stable_sort(m_events.begin(), m_events.end(),
                [](const CameraEvent& a, const CameraEvent& b) { return a.time < b.time; });
            refreshEventFilter();
            showEventMarkers();
            qInfo() << "Playback: timeline of" << cameraId << from.date().toString(Qt::ISODate)
                    << "has" << m_events.size() << "event(s)";
        });
}

QList<CameraEvent> PlaybackView::visibleEvents() const {
    const QString topic = m_eventFilterCombo ? m_eventFilterCombo->currentData().toString() : QString();
    if (topic.isEmpty()) {
        return m_events;
    }
    QList<CameraEvent> events;
    for (const CameraEvent& event : m_events) {
        if (event.topic == topic) {
            events.append(event);
        }
    }
    return events;
}

// 종류 목록을 지금 가진 이벤트에 맞춘다. 고른 종류가 아직 있으면 그대로 둔다.
void PlaybackView::refreshEventFilter() {
    QStringList topics;
    for (const CameraEvent& event : std::as_const(m_events)) {
        if (!topics.contains(event.topic)) {
            topics.append(event.topic);
        }
    }
    topics.sort();
    QStringList shown;
    for (int i = 1; i < m_eventFilterCombo->count(); ++i) {
        shown.append(m_eventFilterCombo->itemData(i).toString());
    }
    if (shown != topics) {
        const QString selected = m_eventFilterCombo->currentData().toString();
        const QSignalBlocker blocker(m_eventFilterCombo);
        while (m_eventFilterCombo->count() > 1) {
            m_eventFilterCombo->removeItem(1);
        }
        for (const QString& topic : std::as_const(topics)) {
            // 보이는 글은 종류 이름(EventKind), 값은 전체 topic.
            m_eventFilterCombo->addItem(EventKind::name(topic), topic);
        }
        m_eventFilterCombo->setCurrentIndex(qMax(0, m_eventFilterCombo->findData(selected)));
    }
    m_eventFilterCombo->setEnabled(!topics.isEmpty());
}

void PlaybackView::showEventMarkers() {
    const QDateTime from = dayStart();
    const QList<CameraEvent> events = visibleEvents();
    QVector<TimelineMarker> markers;
    markers.reserve(events.size());
    for (const CameraEvent& event : events) {
        TimelineMarker marker;
        marker.time = qBound<qint64>(0, from.msecsTo(event.time), DAY_MS);
        marker.text = eventText(event);
        marker.color = EventKind::color(event.topic);
        markers.append(marker);
    }
    m_timeline->setEventMarkers(markers);
    m_prevEventButton->setEnabled(!events.isEmpty());
    m_nextEventButton->setEnabled(!events.isEmpty());
}

void PlaybackView::onEventStep(int direction) {
    const QList<CameraEvent> events = visibleEvents();
    if (events.isEmpty()) {
        return;
    }
    // 기준: 지금 보이는 그림의 시각. 아직 재생한 적이 없으면 하루의 시작(다음) 또는 끝(이전).
    const qint64 dayStartMs = dayStart().toMSecsSinceEpoch();
    const bool hasPosition = m_positionMs >= dayStartMs && m_positionMs < dayStartMs + DAY_MS;
    const qint64 now = hasPosition ? m_positionMs : (direction > 0 ? dayStartMs - 1 : dayStartMs + DAY_MS);
    const CameraEvent* target = nullptr;
    if (direction > 0) {
        // 방금 건너뛴 이벤트(재생은 그보다 EVENT_LEAD_MS 앞에서 시작했다)를 다시 고르지 않도록 그만큼 더 뒤에서 찾는다.
        const qint64 after = hasPosition ? now + EVENT_LEAD_MS + 500 : now;
        for (const CameraEvent& event : events) {
            if (event.time.toMSecsSinceEpoch() > after) {
                target = &event;
                break;
            }
        }
    } else {
        for (auto it = events.crbegin(); it != events.crend(); ++it) {
            if (it->time.toMSecsSinceEpoch() < now - 500) {
                target = &*it;
                break;
            }
        }
    }
    if (!target) {
        showStatus(tr("playback_view.no_more_events"));
        return;
    }
    qInfo().noquote() << "Playback: jump to event" << eventText(*target);
    const QString text = eventText(*target);
    playFrom(qMax(dayStart(), target->time.addMSecs(-EVENT_LEAD_MS)));
    showStatus(text);
}

void PlaybackView::playFrom(const QDateTime& time) {
    const QString cameraId = selectedCameraId();
    if (!m_client || cameraId.isEmpty() || !time.isValid()) {
        return;
    }
    if (!m_client->isConnected()) {
        showStatus(tr("playback_view.engine_not_connected"));
        return;
    }
    showStatus(QString());

    if (m_media->isOpen() && m_receiver && m_playingCameraId == cameraId) {
        // 같은 연결에서 위치만 옮긴다. 아직 디코드하지 않은 옛 위치의 그림은 버린다.
        m_receiver->clearRelayQueue();
        m_media->seek(time);
        m_media->resume();
    } else {
        closeStream();
        m_receiver = new StreamReceiver();
        m_receiver->openRelay();
        m_receiver->setShowCatchUpFrames(false);
        connect(m_receiver, &StreamReceiver::frameReady, this, &PlaybackView::onFrame);
        m_videoWidget->setCameraId(cameraId);
        m_videoWidget->setCameraName(m_cameraCombo->currentText());
        m_videoWidget->setStreamReceiver(m_receiver);
        m_receiver->start();
        m_playingCameraId = cameraId;
        m_media->openPlayback(cameraId, time, currentSpeed());
    }
    for (Companion* companion : std::as_const(m_companions)) {
        companionPlayFrom(companion, time);
    }
    qInfo() << "Playback:" << cameraId << "from" << time.toUTC().toString(Qt::ISODateWithMs) << "speed" << currentSpeed();
    m_firstPictureLogged = false;
    m_positionMs = time.toMSecsSinceEpoch();
    m_timeline->setCurrentPosition(dayStart().msecsTo(time));
    m_timeLabel->setText(time.toLocalTime().toString("HH:mm:ss"));
    setState(State::Playing);
}

void PlaybackView::closeStream() {
    if (m_media) {
        m_media->close();
    }
    if (m_receiver) {
        m_videoWidget->removeStreamReceiver();
        m_receiver->disconnect(this);
        m_receiver->stop();
        m_receiver->deleteLater();
        m_receiver = nullptr;
    }
    m_playingCameraId.clear();
    for (Companion* companion : std::as_const(m_companions)) {
        closeCompanion(companion);
    }
}

void PlaybackView::setState(State state) {
    m_state = state;
    m_playButton->setText(state == State::Playing ? tr("playback_view.pause") : tr("common.play"));
    m_stopButton->setEnabled(state != State::Stopped);
    m_stepButton->setEnabled(state == State::Paused);
    if (state == State::Playing && !m_companions.isEmpty()) {
        m_syncTimer.start();
    } else {
        m_syncTimer.stop();
    }
}

void PlaybackView::onPlayPause() {
    switch (m_state) {
    case State::Playing:
        m_media->pause();
        for (Companion* companion : std::as_const(m_companions)) {
            if (companion->media->isOpen()) {
                companion->media->pause();
            }
        }
        setState(State::Paused);
        break;
    case State::Paused:
        m_media->resume();
        for (Companion* companion : std::as_const(m_companions)) {
            if (companion->media->isOpen() && !companion->held) {
                companion->media->resume();
            }
        }
        setState(State::Playing);
        break;
    case State::Ended:
    case State::Stopped: {
        // 본 적이 있으면 그 자리부터, 아니면 그날의 첫 녹화부터.
        const QDateTime resumeAt = QDateTime::fromMSecsSinceEpoch(m_positionMs);
        const bool inDay = m_positionMs > 0 && resumeAt >= dayStart() && resumeAt < dayStart().addDays(1);
        const QDateTime start = (m_state == State::Stopped && inDay) ? resumeAt : firstRecordedTime();
        if (start.isValid()) {
            playFrom(start);
        } else {
            showStatus(tr("playback_view.no_recordings"));
        }
        break;
    }
    }
}

void PlaybackView::onStop() {
    if (m_state == State::Stopped && !m_receiver) {
        return;
    }
    closeStream();
    setState(State::Stopped);
}

void PlaybackView::onStep() {
    if (m_state == State::Paused) {
        m_media->step();
        for (Companion* companion : std::as_const(m_companions)) {
            if (companion->media->isOpen() && !companion->held) {
                companion->media->step();
            }
        }
    }
}

void PlaybackView::onSpeedChanged(int index) {
    Q_UNUSED(index);
    if (m_media && m_media->isOpen()) {
        m_media->setSpeed(currentSpeed());
    }
    for (Companion* companion : std::as_const(m_companions)) {
        if (companion->media->isOpen()) {
            companion->media->setSpeed(currentSpeed());
        }
    }
}

void PlaybackView::onTimelineClicked(int64_t position) {
    playFrom(dayStart().addMSecs(position));
}

void PlaybackView::onFrame(const VideoFrame& frame) {
    if (frame.wallClockMs <= 0) {
        return;
    }
    if (!m_firstPictureLogged) {
        m_firstPictureLogged = true;
        qInfo() << "Playback: first picture at"
                << QDateTime::fromMSecsSinceEpoch(frame.wallClockMs).toUTC().toString(Qt::ISODateWithMs);
    }
    m_positionMs = frame.wallClockMs;
    const QDateTime time = QDateTime::fromMSecsSinceEpoch(frame.wallClockMs);
    m_timeLabel->setText(time.toString("HH:mm:ss"));
    m_timeline->setCurrentPosition(qBound<qint64>(0, dayStart().msecsTo(time), DAY_MS));
    if (m_state == State::Ended) {
        setState(State::Playing);   // 끝 알림 뒤에 탐색해 다시 그림이 온다
    }
}

// ---------------------------------------------------------------------------
// 함께 보기 (여러 카메라 동시 재생)
// ---------------------------------------------------------------------------

void PlaybackView::arrangeVideos() {
    QList<VideoWidget*> widgets{m_videoWidget};
    for (Companion* companion : std::as_const(m_companions)) {
        widgets.append(companion->widget);
    }
    for (VideoWidget* widget : std::as_const(widgets)) {
        m_videoLayout->removeWidget(widget);
    }
    // 1대: 한 칸, 2대: 좌우, 3~4대: 2×2
    const int columns = widgets.size() <= 1 ? 1 : 2;
    for (int i = 0; i < widgets.size(); ++i) {
        m_videoLayout->addWidget(widgets[i], i / columns, i % columns);
        widgets[i]->show();
    }
    for (int i = 0; i < 2; ++i) {
        m_videoLayout->setRowStretch(i, i < (widgets.size() + columns - 1) / columns ? 1 : 0);
        m_videoLayout->setColumnStretch(i, i < columns ? 1 : 0);
    }
}

void PlaybackView::setCompanions(const QStringList& cameraIds) {
    if (!m_client || !m_cameras) {
        return;
    }
    QStringList wanted;
    for (const QString& id : cameraIds) {
        if (id != selectedCameraId() && !wanted.contains(id) && !m_cameras->getCamera(id).id.isEmpty()
                && wanted.size() < MAX_COMPANIONS) {
            wanted.append(id);
        }
    }
    const QList<Companion*> old = m_companions;
    for (Companion* companion : old) {
        if (!wanted.contains(companion->cameraId)) {
            removeCompanion(companion);
        }
    }
    for (const QString& id : std::as_const(wanted)) {
        bool have = false;
        for (Companion* companion : std::as_const(m_companions)) {
            have = have || companion->cameraId == id;
        }
        if (have) {
            continue;
        }
        auto* companion = new Companion;
        companion->cameraId = id;
        companion->widget = new VideoWidget(m_videoArea);
        companion->widget->setCameraId(id);
        const CameraInfo camera = m_cameras->getCamera(id);
        companion->widget->setCameraName(camera.name.isEmpty() ? camera.ip : camera.name);
        companion->media = new MediaStream(m_client, this);
        connect(companion->media, &MediaStream::infoReceived, this, [companion](const QList<MediaTrackInfo>& tracks) {
            if (companion->receiver) {
                companion->receiver->setRelayTracks(tracks);
            }
        });
        connect(companion->media, &MediaStream::frameReceived, this,
                [companion](const MediaFrameHeader& header, const QByteArray& payload) {
            if (companion->receiver) {
                companion->receiver->pushRelayFrame(header, payload);
            }
        });
        connect(companion->media, &MediaStream::endReceived, this, [this, companion]() {
            companion->ended = true;
            companion->widget->setStatusText(tr("playback_view.end_of_recordings"));
            qInfo().noquote() << "Playback: companion" << companion->cameraId << "has no later recording";
        });
        connect(companion->media, &MediaStream::failed, this, [this, companion](const QString& code, const QString& message) {
            qWarning() << "Playback: companion" << companion->cameraId << "failed" << code << message;
            companion->widget->setStatusText(tr("playback_view.playback_failed").arg(code, message));
        });
        connect(companion->media, &MediaStream::closed, this, [this, companion]() {
            closeCompanion(companion);
        });
        m_companions.append(companion);
        qInfo().noquote() << "Playback: companion added" << id;
        // 재생 중이면 지금 위치에서 바로 따라 붙는다 (멈춰 있으면 멈춘 채로).
        if (m_receiver && m_positionMs > 0 && (m_state == State::Playing || m_state == State::Paused)) {
            companionPlayFrom(companion, QDateTime::fromMSecsSinceEpoch(m_positionMs));
            if (m_state == State::Paused) {
                companion->media->pause();
            }
        }
    }
    arrangeVideos();
    setState(m_state);   // 맞춤 타이머를 켜거나 끈다
    loadTimeline();      // 함께 보는 카메라의 녹화 구간을 타임라인에
    m_companionButton->setText(m_companions.isEmpty() ? tr("playback_view.companions")
                                                      : tr("playback_view.companions_count").arg(m_companions.size()));
}

void PlaybackView::companionPlayFrom(Companion* companion, const QDateTime& time) {
    companion->held = false;
    companion->ended = false;
    companion->positionMs = time.toMSecsSinceEpoch();
    companion->lastSeekMs = QDateTime::currentMSecsSinceEpoch();
    companion->widget->setStatusText(QString());
    if (companion->media->isOpen() && companion->receiver) {
        companion->receiver->clearRelayQueue();
        companion->media->seek(time);
        companion->media->resume();
        return;
    }
    closeCompanion(companion);
    companion->receiver = new StreamReceiver();
    companion->receiver->openRelay();
    companion->receiver->setShowCatchUpFrames(false);
    connect(companion->receiver, &StreamReceiver::frameReady, this, [companion](const VideoFrame& frame) {
        if (frame.wallClockMs > 0) {
            companion->positionMs = frame.wallClockMs;
        }
    });
    companion->widget->setStreamReceiver(companion->receiver);
    companion->receiver->start();
    companion->media->openPlayback(companion->cameraId, time, currentSpeed());
}

void PlaybackView::closeCompanion(Companion* companion) {
    companion->media->close();
    if (companion->receiver) {
        companion->widget->removeStreamReceiver();
        companion->receiver->disconnect(this);
        companion->receiver->stop();
        companion->receiver->deleteLater();
        companion->receiver = nullptr;
    }
    companion->held = false;
}

void PlaybackView::removeCompanion(Companion* companion) {
    closeCompanion(companion);
    m_companions.removeOne(companion);
    m_videoLayout->removeWidget(companion->widget);
    companion->widget->deleteLater();
    companion->media->disconnect(this);
    companion->media->deleteLater();
    qInfo().noquote() << "Playback: companion removed" << companion->cameraId;
    // 디코더 스레드가 이미 보낸 그림 알림이 아직 대기열에 있을 수 있다. 그것들이 처리된 뒤에 지운다.
    QMetaObject::invokeMethod(this, [companion]() { delete companion; }, Qt::QueuedConnection);
    arrangeVideos();
    setState(m_state);
    loadTimeline();
    m_companionButton->setText(m_companions.isEmpty() ? tr("playback_view.companions")
                                                      : tr("playback_view.companions_count").arg(m_companions.size()));
}

void PlaybackView::syncCompanions() {
    if (m_state != State::Playing || m_positionMs <= 0 || !m_receiver) {
        return;
    }
    const double speed = qMax(1.0, currentSpeed());
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (Companion* companion : std::as_const(m_companions)) {
        if (!companion->media->isOpen() || !companion->receiver || companion->positionMs <= 0) {
            continue;
        }
        const qint64 ahead = companion->positionMs - m_positionMs;   // 양수: 주 화면보다 앞서 있다
        if (companion->held) {
            if (ahead <= qint64(SYNC_RESUME_MS * speed)) {
                companion->held = false;
                companion->widget->setStatusText(QString());
                companion->media->resume();
                qInfo().noquote() << "Playback: companion" << companion->cameraId << "resumes";
            }
            continue;
        }
        if (now - companion->lastSeekMs < SYNC_SETTLE_MS) {
            continue;
        }
        if (ahead > qint64(SYNC_TOLERANCE_MS * speed)) {
            // 녹화가 빈 구간을 건너뛰었다. 주 화면이 그 시각에 올 때까지 세워 둔다.
            companion->held = true;
            companion->media->pause();
            companion->widget->setStatusText(tr("playback_view.companion_waiting")
                .arg(QDateTime::fromMSecsSinceEpoch(companion->positionMs).toString("HH:mm:ss")));
            qInfo().noquote() << "Playback: companion" << companion->cameraId << "is" << ahead << "ms ahead, waiting";
        } else if (ahead < -qint64(SYNC_TOLERANCE_MS * speed) && !companion->ended) {
            // 뒤처졌다 (주 화면이 빈 구간을 건너뛰었거나 이쪽이 늦게 붙었다). 주 화면의 위치로 옮긴다.
            qInfo().noquote() << "Playback: companion" << companion->cameraId << "is" << -ahead << "ms behind, seeking";
            companion->receiver->clearRelayQueue();
            companion->media->seek(QDateTime::fromMSecsSinceEpoch(m_positionMs));
            companion->positionMs = m_positionMs;
            companion->lastSeekMs = now;
        }
    }
}

void PlaybackView::showCompanionMenu() {
    if (!m_cameras) {
        return;
    }
    QMenu menu(this);
    QStringList current;
    for (Companion* companion : std::as_const(m_companions)) {
        current.append(companion->cameraId);
    }
    const QList<CameraInfo> cameras = m_cameras->getAllCameras();
    for (const CameraInfo& camera : cameras) {
        if (camera.id == selectedCameraId()) {
            continue;
        }
        QAction* action = menu.addAction(camera.name.isEmpty() ? camera.ip : camera.name);
        action->setCheckable(true);
        action->setChecked(current.contains(camera.id));
        action->setEnabled(action->isChecked() || current.size() < MAX_COMPANIONS);
        action->setData(camera.id);
    }
    if (menu.isEmpty()) {
        return;
    }
    QAction* chosen = menu.exec(m_companionButton->mapToGlobal(QPoint(0, m_companionButton->height())));
    if (!chosen) {
        return;
    }
    const QString id = chosen->data().toString();
    if (current.contains(id)) {
        current.removeAll(id);
    } else {
        current.append(id);
    }
    setCompanions(current);
}

// ---------------------------------------------------------------------------
// 북마크
// ---------------------------------------------------------------------------

void PlaybackView::addBookmark(const QString& text) {
    const QString cameraId = m_playingCameraId.isEmpty() ? selectedCameraId() : m_playingCameraId;
    if (!m_client || cameraId.isEmpty() || m_positionMs <= 0) {
        showStatus(tr("playback_view.bookmark_no_position"));
        return;
    }
    const QDateTime time = QDateTime::fromMSecsSinceEpoch(m_positionMs);
    // 표시는 엔진이 보내는 event.camera 로 생긴다 (다른 클라이언트에도 같이 생긴다).
    m_client->addBookmark(cameraId, time, text, this, [this, time](const ApiResult& result) {
        if (result.ok) {
            qInfo().noquote() << "Playback: bookmark added at" << time.toUTC().toString(Qt::ISODateWithMs);
            showStatus(tr("playback_view.bookmark_added").arg(time.toLocalTime().toString("HH:mm:ss")));
        } else {
            qWarning() << "Playback: cannot add the bookmark:" << result.errorCode << result.errorMessage;
            showStatus(tr("playback_view.bookmark_failed").arg(result.errorCode, result.errorMessage));
        }
    });
}

void PlaybackView::showBookmarkMenu() {
    QMenu menu(this);
    QAction* add = menu.addAction(tr("playback_view.bookmark_add"));
    add->setEnabled(m_positionMs > 0);
    menu.addSeparator();
    // 그날의 북마크: 가기 / 지우기
    bool any = false;
    for (const CameraEvent& event : std::as_const(m_events)) {
        if (!event.topic.startsWith("user:Bookmark")) {
            continue;
        }
        any = true;
        QMenu* item = menu.addMenu(eventText(event));
        const QDateTime time = event.time;
        const QString id = event.id;
        connect(item->addAction(tr("playback_view.bookmark_go")), &QAction::triggered, this, [this, time]() {
            playFrom(qMax(dayStart(), time.addMSecs(-EVENT_LEAD_MS)));
        });
        connect(item->addAction(tr("playback_view.bookmark_delete")), &QAction::triggered, this, [this, id]() {
            m_client->removeBookmark(id, this, [this](const ApiResult& result) {
                if (!result.ok) {
                    showStatus(tr("playback_view.bookmark_failed").arg(result.errorCode, result.errorMessage));
                }
            });
        });
    }
    if (!any) {
        menu.addAction(tr("playback_view.bookmark_none"))->setEnabled(false);
    }
    if (menu.exec(m_bookmarkButton->mapToGlobal(QPoint(0, -menu.sizeHint().height()))) != add) {
        return;
    }
    // 묻는 동안에도 재생은 계속되므로 누른 순간의 시각을 잡아 둔다.
    const qint64 at = m_positionMs;
    bool ok = false;
    const QString text = QInputDialog::getText(this, tr("playback_view.bookmark"),
        tr("playback_view.bookmark_prompt").arg(QDateTime::fromMSecsSinceEpoch(at).toString("HH:mm:ss")),
        QLineEdit::Normal, QString(), &ok);
    if (!ok) {
        return;
    }
    const qint64 now = m_positionMs;
    m_positionMs = at;
    addBookmark(text.left(200));
    m_positionMs = now;
}
