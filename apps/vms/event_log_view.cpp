#include "event_log_view.h"

#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QSaveFile>
#include <QStandardPaths>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QPixmap>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

#include "camera_directory.h"
#include "engine_client.h"
#include "event_kind.h"

namespace {

// 이벤트로 갈 때 이만큼 앞에서 재생을 시작한다 (재생 탭의 이벤트 버튼과 같다).
constexpr int LEAD_SECONDS = 3;
// 종류 목록의 값: 엔진에 보내는 topic 접두사. "camera" 는 접두사가 아니라 "user: 도 ai: 도 아닌 것"이다.
const char kKindCamera[] = "camera";
// 오른쪽 내용 칸의 그림 크기 (썸네일은 긴 쪽 320 픽셀).
constexpr int PICTURE_WIDTH = 320;
constexpr int PICTURE_HEIGHT = 180;
// 기억해 두는 썸네일 수. 넘으면 모두 버리고 다시 받는다.
constexpr int MAX_THUMBNAILS = 200;

// AI 분석이 낸 이벤트의 캡처 id (source "capture=<id>"). 아니면 0.
qint64 captureIdOf(const CameraEvent& event) {
    if (!event.topic.startsWith("ai:") || !event.source.startsWith("capture=")) {
        return 0;
    }
    return event.source.mid(8).section(';', 0, 0).toLongLong();
}

} // namespace

EventLogView::EventLogView(QWidget* parent)
    : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);

    auto* row = new QHBoxLayout();
    row->setSpacing(8);
    row->addWidget(new QLabel(tr("event_log_view.period_label"), this));
    m_periodCombo = new QComboBox(this);
    m_periodCombo->addItem(tr("event_log_view.period_hour"), 3600);
    m_periodCombo->addItem(tr("event_log_view.period_day"), 24 * 3600);
    m_periodCombo->addItem(tr("event_log_view.period_week"), 7 * 24 * 3600);
    m_periodCombo->addItem(tr("event_log_view.period_month"), 30 * 24 * 3600);
    m_periodCombo->setCurrentIndex(1);
    row->addWidget(m_periodCombo);
    row->addSpacing(8);
    row->addWidget(new QLabel(tr("event_log_view.kind_label"), this));
    m_kindCombo = new QComboBox(this);
    m_kindCombo->addItem(tr("event_log_view.kind_all"), QString());
    m_kindCombo->addItem(tr("event_log_view.kind_bookmark"), QString("user:"));
    m_kindCombo->addItem(tr("event_log_view.kind_anomaly"), QString("ai:Analysis/Anomaly"));
    m_kindCombo->addItem(tr("event_log_view.kind_ai_event"), QString("ai:Analysis/Event"));
    m_kindCombo->addItem(tr("event_log_view.kind_system"), QString("sys:"));
    m_kindCombo->addItem(tr("event_log_view.kind_camera"), QString(kKindCamera));
    row->addWidget(m_kindCombo);
    row->addSpacing(8);
    row->addWidget(new QLabel(tr("event_log_view.camera_label"), this));
    m_cameraCombo = new QComboBox(this);
    m_cameraCombo->setMinimumWidth(180);
    row->addWidget(m_cameraCombo);
    m_filterEdit = new QLineEdit(this);
    m_filterEdit->setPlaceholderText(tr("event_log_view.filter_placeholder"));
    m_filterEdit->setClearButtonEnabled(true);
    m_filterEdit->setMaximumWidth(260);
    row->addWidget(m_filterEdit);
    auto* refresh = new QPushButton(tr("common.refresh"), this);
    row->addWidget(refresh);
    m_csvButton = new QPushButton(tr("event_log_view.save_csv"), this);
    m_csvButton->setToolTip(tr("event_log_view.save_csv_tooltip"));
    m_csvButton->setEnabled(false);
    row->addWidget(m_csvButton);
    m_statusLabel = new QLabel(this);
    row->addWidget(m_statusLabel, 1);
    layout->addLayout(row);

    m_table = new QTableWidget(0, 4, this);
    m_table->setHorizontalHeaderLabels({tr("event_log_view.col_time"), tr("event_log_view.col_camera"),
                                        tr("event_log_view.col_kind"), tr("event_log_view.col_text")});
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->verticalHeader()->hide();
    m_table->setAlternatingRowColors(true);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setColumnWidth(0, 170);
    m_table->setColumnWidth(1, 200);
    m_table->setColumnWidth(2, 200);
    m_table->setToolTip(tr("event_log_view.table_tooltip"));
    auto* body = new QHBoxLayout();
    body->setSpacing(8);
    body->addWidget(m_table, 1);

    auto* detail = new QVBoxLayout();
    detail->setSpacing(6);
    m_detailPicture = new QLabel(this);
    m_detailPicture->setFixedSize(PICTURE_WIDTH, PICTURE_HEIGHT);
    m_detailPicture->setAlignment(Qt::AlignCenter);
    m_detailPicture->setWordWrap(true);
    m_detailPicture->setStyleSheet("background: #101010; color: #808080; border: 1px solid #333333;");
    detail->addWidget(m_detailPicture);
    m_detailTitle = new QLabel(this);
    m_detailTitle->setWordWrap(true);
    m_detailTitle->setFixedWidth(PICTURE_WIDTH);
    m_detailTitle->setTextFormat(Qt::PlainText);
    detail->addWidget(m_detailTitle);
    m_detailText = new QLabel(this);
    m_detailText->setWordWrap(true);
    m_detailText->setFixedWidth(PICTURE_WIDTH);
    m_detailText->setTextFormat(Qt::PlainText);
    m_detailText->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_detailText->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    detail->addWidget(m_detailText);
    m_detailPlay = new QPushButton(tr("event_log_view.detail_play"), this);
    detail->addWidget(m_detailPlay);
    detail->addStretch(1);
    body->addLayout(detail);
    layout->addLayout(body, 1);

    connect(m_periodCombo, &QComboBox::activated, this, [this]() { reload(); });
    connect(m_kindCombo, &QComboBox::activated, this, [this]() { reload(); });
    connect(m_cameraCombo, &QComboBox::activated, this, [this]() { fillTable(); });
    connect(m_filterEdit, &QLineEdit::textChanged, this, [this]() { fillTable(); });
    connect(refresh, &QPushButton::clicked, this, [this]() { reload(); });
    connect(m_csvButton, &QPushButton::clicked, this, &EventLogView::onSaveCsv);
    connect(m_table, &QTableWidget::cellActivated, this, [this](int tableRow) { activateRow(tableRow); });
    connect(m_table, &QTableWidget::itemSelectionChanged, this, [this]() {
        const int tableRow = m_table->currentRow();
        if (tableRow >= 0 && tableRow < m_shown.size()) {
            m_selectedId = m_shown.at(tableRow).id;
        }
        showDetail();
    });
    connect(m_detailPlay, &QPushButton::clicked, this, [this]() { activateRow(m_table->currentRow()); });
    showDetail();

    m_reloadTimer.setSingleShot(true);
    m_reloadTimer.setInterval(2000);
    connect(&m_reloadTimer, &QTimer::timeout, this, [this]() {
        if (isVisible()) {
            reload();
        }
    });
}

void EventLogView::setEngine(EngineClient* client, CameraDirectory* cameras) {
    m_client = client;
    m_cameras = cameras;
    connect(m_cameras, &CameraDirectory::cameraAdded, this, &EventLogView::refreshCameraList);
    connect(m_cameras, &CameraDirectory::cameraRemoved, this, &EventLogView::refreshCameraList);
    connect(m_cameras, &CameraDirectory::cameraUpdated, this, &EventLogView::refreshCameraList);
    connect(m_client, &EngineClient::connected, this, [this]() {
        if (isVisible()) {
            reload();
        }
    });
    // 보고 있는 동안 이벤트가 생기거나 북마크가 지워지면 다시 읽는다 (여러 건이 몰려 와도 한 번만).
    connect(m_client, &EngineClient::eventReceived, this, [this](const QString& type, const QJsonObject&) {
        if ((type == "event.camera" || type == "event.removed") && isVisible() && !m_reloadTimer.isActive()) {
            m_reloadTimer.start();
        }
    });
    refreshCameraList();
}

void EventLogView::showPeriod(int index) {
    if (index >= 0 && index < m_periodCombo->count()) {
        m_periodCombo->setCurrentIndex(index);
    }
    reload();
}

void EventLogView::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    reload();
}

void EventLogView::refreshCameraList() {
    if (!m_cameras) {
        return;
    }
    const QString previous = m_cameraCombo->currentData().toString();
    const QSignalBlocker blocker(m_cameraCombo);
    m_cameraCombo->clear();
    m_cameraCombo->addItem(tr("event_log_view.camera_all"), QString());
    const QList<CameraInfo> cameras = m_cameras->getAllCameras();
    for (const CameraInfo& camera : cameras) {
        m_cameraCombo->addItem(camera.name.isEmpty() ? camera.ip : camera.name, camera.id);
    }
    m_cameraCombo->setCurrentIndex(qMax(0, m_cameraCombo->findData(previous)));
    fillTable();   // 이름이 바뀌었을 수 있다
}

void EventLogView::reload() {
    if (!m_client) {
        return;
    }
    if (!m_client->isConnected()) {
        m_statusLabel->setText(tr("event_log_view.not_connected"));
        return;
    }
    const QString kind = m_kindCombo->currentData().toString();
    const bool cameraOnly = (kind == kKindCamera);
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const int serial = ++m_serial;
    m_statusLabel->setText(tr("event_log_view.loading"));
    // to 는 조금 뒤로: 엔진 PC 의 시계가 조금 앞서 있어도 방금 것이 빠지지 않는다.
    m_client->fetchRecentEvents(cameraOnly ? QString() : kind, now.addSecs(-m_periodCombo->currentData().toInt()), now.addSecs(300),
                                MAX_EVENTS, this, [this, serial, cameraOnly](const ApiResult& result, const QList<CameraEvent>& events) {
        if (serial != m_serial) {
            return;   // 그사이 조건을 바꿨다
        }
        if (!result.ok) {
            qWarning().noquote() << "Event list: cannot read the events:" << result.errorCode << result.errorMessage;
            m_statusLabel->setText(tr("event_log_view.failed").arg(result.errorCode, result.errorMessage));
            return;
        }
        m_events = events;
        const bool full = events.size() >= MAX_EVENTS;
        if (cameraOnly) {
            // 엔진은 접두사로만 고른다. 카메라가 보낸 것(ONVIF 이벤트)은 받은 것에서 나머지를 뺀다.
            m_events.removeIf([](const CameraEvent& event) { return event.topic.startsWith("ai:") || event.topic.startsWith("user:")
                                                                   || event.topic.startsWith("sys:"); });
        }
        qInfo() << "Event list:" << m_events.size() << "event(s) loaded";
        fillTable();
        if (full) {
            m_statusLabel->setText(tr("event_log_view.count_limited").arg(m_shown.size()).arg(MAX_EVENTS));
        }
        if (!m_pendingCsv.isEmpty()) {
            const QString path = m_pendingCsv;
            m_pendingCsv.clear();
            QString error;
            const int rows = saveCsv(path, &error);
            if (rows < 0) {
                qWarning().noquote() << "Event list: cannot write" << path << ":" << error;
            }
        }
    });
}

QString EventLogView::kindText(const CameraEvent& event) const {
    return EventKind::name(event.topic);
}

void EventLogView::fillTable() {
    const QString cameraId = m_cameraCombo->currentData().toString();
    const QString needle = m_filterEdit->text().trimmed();
    const QDate today = QDate::currentDate();
    const QString selected = m_selectedId;   // 표를 비우면 고른 줄이 바뀐다
    int selectRow = 0;
    m_shown.clear();
    const QSignalBlocker blocker(m_table);   // 채우는 동안에는 showDetail 을 부르지 않는다
    m_table->setRowCount(0);
    for (const CameraEvent& event : std::as_const(m_events)) {
        if (!cameraId.isEmpty() && event.cameraId != cameraId) {
            continue;
        }
        const CameraInfo camera = m_cameras ? m_cameras->getCamera(event.cameraId) : CameraInfo();
        const QString name = event.cameraId.isEmpty() ? tr("event_log_view.no_camera")
                             : camera.id.isEmpty() ? tr("event_log_view.camera_gone").arg(event.cameraId.left(8))
                                                 : (camera.name.isEmpty() ? camera.ip : camera.name);
        const QString kind = kindText(event);
        const QString text = event.data.simplified();
        if (!needle.isEmpty() && !name.contains(needle, Qt::CaseInsensitive) && !kind.contains(needle, Qt::CaseInsensitive)
                && !text.contains(needle, Qt::CaseInsensitive)) {
            continue;
        }
        const int tableRow = m_table->rowCount();
        m_table->insertRow(tableRow);
        const QDateTime local = event.time.toLocalTime();
        m_table->setItem(tableRow, 0, new QTableWidgetItem(local.toString(local.date() == today ? "HH:mm:ss" : "yyyy-MM-dd HH:mm:ss")));
        m_table->setItem(tableRow, 1, new QTableWidgetItem(name));
        auto* kindItem = new QTableWidgetItem(kind);
        kindItem->setForeground(EventKind::color(event.topic));
        m_table->setItem(tableRow, 2, kindItem);
        auto* textItem = new QTableWidgetItem(text);
        textItem->setToolTip(event.data);
        m_table->setItem(tableRow, 3, textItem);
        if (event.id == selected) {
            selectRow = tableRow;
        }
        m_shown.append(event);
    }
    // 고른 줄을 지킨다. 없어졌으면 맨 위(가장 최근) 줄.
    if (!m_shown.isEmpty()) {
        m_table->setCurrentCell(selectRow, 0);
        m_selectedId = m_shown.at(selectRow).id;
    }
    m_csvButton->setEnabled(!m_shown.isEmpty());
    showDetail();
    m_statusLabel->setText(m_shown.size() == m_events.size() ? tr("event_log_view.count").arg(m_shown.size())
                                                              : tr("event_log_view.count_filtered").arg(m_shown.size()).arg(m_events.size()));
}

void EventLogView::activateRow(int tableRow) {
    if (tableRow < 0 || tableRow >= m_shown.size()) {
        return;
    }
    const CameraEvent& event = m_shown.at(tableRow);
    if (m_cameras && m_cameras->getCamera(event.cameraId).id.isEmpty()) {
        return;   // 지워진 카메라: 재생할 수 없다
    }
    emit playbackRequested(event.cameraId, event.time.toLocalTime().addSecs(-LEAD_SECONDS));
}

void EventLogView::showDetail() {
    const int tableRow = m_table->currentRow();
    if (tableRow < 0 || tableRow >= m_shown.size()) {
        m_detailCapture = 0;
        m_detailPicture->setPixmap(QPixmap());
        m_detailPicture->setText(tr("event_log_view.detail_none"));
        m_detailTitle->clear();
        m_detailText->clear();
        m_detailPlay->setEnabled(false);
        return;
    }
    const CameraEvent& event = m_shown.at(tableRow);
    const CameraInfo camera = m_cameras ? m_cameras->getCamera(event.cameraId) : CameraInfo();
    m_detailTitle->setText(QString("%1\n%2  %3").arg(kindText(event), m_table->item(tableRow, 1)->text(),
                                                     event.time.toLocalTime().toString("yyyy-MM-dd HH:mm:ss")));
    m_detailText->setText(event.data.simplified());
    m_detailPlay->setEnabled(!camera.id.isEmpty());

    const qint64 captureId = captureIdOf(event);
    if (captureId == m_detailCapture && captureId != 0) {
        return;   // 같은 그림이 이미 보이거나 오는 중이다 (다시 읽었을 때 깜박이지 않게)
    }
    m_detailCapture = captureId;
    m_detailPicture->setPixmap(QPixmap());
    if (captureId == 0 || !m_client) {
        m_detailPicture->setText(tr("event_log_view.detail_no_picture"));
        return;
    }
    const auto cached = m_thumbnails.constFind(captureId);
    if (cached != m_thumbnails.constEnd()) {
        showPicture(cached.value());
        return;
    }
    m_detailPicture->setText(tr("event_log_view.loading"));
    m_client->fetchCaptureThumbnail(captureId, this, [this, captureId](const ApiResult& result, const QByteArray& jpeg) {
        if (result.ok && !jpeg.isEmpty()) {
            if (m_thumbnails.size() >= MAX_THUMBNAILS) {
                m_thumbnails.clear();
            }
            m_thumbnails.insert(captureId, jpeg);
        }
        if (captureId != m_detailCapture) {
            return;   // 그사이 다른 줄을 골랐다
        }
        if (!result.ok || jpeg.isEmpty()) {
            // 보관 기간이 지나 캡처가 지워졌거나(404/410) 엔진이 답하지 않는다.
            m_detailPicture->setText(tr("event_log_view.detail_picture_gone"));
            return;
        }
        showPicture(jpeg);
    });
}

void EventLogView::showPicture(const QByteArray& jpeg) {
    const QImage image = QImage::fromData(jpeg, "JPG");
    if (image.isNull()) {
        m_detailPicture->setText(tr("event_log_view.detail_picture_gone"));
        return;
    }
    m_detailPicture->setPixmap(QPixmap::fromImage(image.scaled(m_detailPicture->size() - QSize(2, 2), Qt::KeepAspectRatio,
                                                               Qt::SmoothTransformation)));
}

int EventLogView::saveCsv(const QString& filePath, QString* error) const {
    // 칸에 쉼표, 따옴표, 줄바꿈이 있으면 따옴표로 싼다. =, +, -, @ 로 시작하는 칸은 표 계산 프로그램이
    // 수식으로 읽지 않게 앞에 작은따옴표를 붙인다 (내용은 카메라나 분석기가 보낸 글자다).
    const auto field = [](QString text) {
        if (!text.isEmpty() && QString("=+-@").contains(text.at(0))) {
            text.prepend('\'');
        }
        if (text.contains(',') || text.contains('"') || text.contains('\n') || text.contains('\r')) {
            text.replace('"', "\"\"");
            text = '"' + text + '"';
        }
        return text;
    };
    QSaveFile file(filePath);   // 다 쓴 뒤에 바꿔 놓는다: 실패해도 반쯤 쓴 파일이 남지 않는다
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) {
            *error = file.errorString();
        }
        return -1;
    }
    QByteArray out("\xEF\xBB\xBF");
    QStringList header;
    for (int column = 0; column < m_table->columnCount(); ++column) {
        header.append(field(m_table->horizontalHeaderItem(column)->text()));
    }
    out += header.join(',').toUtf8() + "\r\n";
    for (int tableRow = 0; tableRow < m_shown.size(); ++tableRow) {
        const CameraEvent& event = m_shown.at(tableRow);
        const QStringList cells{event.time.toLocalTime().toString("yyyy-MM-dd HH:mm:ss"), field(m_table->item(tableRow, 1)->text()),
                                field(m_table->item(tableRow, 2)->text()), field(event.data.simplified())};
        out += cells.join(',').toUtf8() + "\r\n";
    }
    if (file.write(out) != out.size() || !file.commit()) {
        if (error) {
            *error = file.errorString();
        }
        return -1;
    }
    qInfo().noquote() << QString("Event list: %1 row(s) written to %2").arg(m_shown.size()).arg(filePath);
    return m_shown.size();
}

void EventLogView::onSaveCsv() {
    if (m_shown.isEmpty()) {
        return;
    }
    const QString suggested = QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
        .filePath(QString("events_%1.csv").arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss")));
    const QString path = QFileDialog::getSaveFileName(this, tr("event_log_view.save_csv"), suggested, tr("event_log_view.save_csv_filter"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    const int rows = saveCsv(path, &error);
    if (rows < 0) {
        qWarning().noquote() << "Event list: cannot write" << path << ":" << error;
        m_statusLabel->setText(tr("event_log_view.save_csv_failed").arg(error));
    } else {
        m_statusLabel->setText(tr("event_log_view.save_csv_done").arg(rows).arg(QDir::toNativeSeparators(path)));
    }
}
