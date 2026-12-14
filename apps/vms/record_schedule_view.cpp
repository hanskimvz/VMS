#include "record_schedule_view.h"

#include <QDebug>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>

#include "camera_directory.h"
#include "camera_editor.h"
#include "record_schedule.h"

namespace {
enum Column { NameColumn, AddressColumn, RecordColumn, ScheduleColumn, StateColumn, ColumnCount };
}

// 요일 7줄 x 시간 24칸. 칸을 누르면 그 칸의 반대 값으로 칠하기 시작하고, 끄는 동안 지나는 칸을 같은 값으로 칠한다.
class ScheduleGrid : public QWidget {
    Q_OBJECT

public:
    explicit ScheduleGrid(QWidget* parent = nullptr) : QWidget(parent) {
        setMinimumHeight(kTop + RecordSchedule::kDays * 22 + 4);
        setMouseTracking(false);
        m_cells.fill(true, RecordSchedule::kCells);
        const char* const keys[] = {"day_mon", "day_tue", "day_wed", "day_thu", "day_fri", "day_sat", "day_sun"};
        for (const char* key : keys) {
            m_dayNames << QObject::tr(qPrintable(QString("record_schedule_view.%1").arg(QLatin1String(key))));
        }
    }

    // "" = 항상 (모든 칸이 켜짐)
    void setSchedule(const QString& schedule) {
        for (int i = 0; i < RecordSchedule::kCells; ++i) {
            m_cells[i] = RecordSchedule::allows(schedule, i / RecordSchedule::kHours, i % RecordSchedule::kHours);
        }
        update();
    }
    QString schedule() const {
        QString text(RecordSchedule::kCells, QLatin1Char('0'));
        for (int i = 0; i < RecordSchedule::kCells; ++i) {
            if (m_cells.at(i)) {
                text[i] = QLatin1Char('1');
            }
        }
        return RecordSchedule::normalized(text);
    }
    void fill(bool on) {
        m_cells.fill(on);
        update();
        emit edited();
    }
    // 평일(월~금) fromHour 시부터 toHour 시 전까지만.
    void fillWeekdays(int fromHour, int toHour) {
        for (int i = 0; i < RecordSchedule::kCells; ++i) {
            const int day = i / RecordSchedule::kHours;
            const int hour = i % RecordSchedule::kHours;
            m_cells[i] = day < 5 && hour >= fromHour && hour < toHour;
        }
        update();
        emit edited();
    }
    void setEditable(bool editable) { m_editable = editable; }

signals:
    void edited();

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        const double cellWidth = double(width() - kLeft - 2) / RecordSchedule::kHours;
        const double cellHeight = double(height() - kTop - 2) / RecordSchedule::kDays;
        painter.setPen(QColor("#aaaaaa"));
        for (int hour = 0; hour < RecordSchedule::kHours; ++hour) {
            painter.drawText(QRectF(kLeft + hour * cellWidth, 0, cellWidth, kTop), Qt::AlignCenter, QString::number(hour));
        }
        for (int day = 0; day < RecordSchedule::kDays; ++day) {
            painter.setPen(QColor("#aaaaaa"));
            painter.drawText(QRectF(0, kTop + day * cellHeight, kLeft - 6, cellHeight), Qt::AlignVCenter | Qt::AlignRight, m_dayNames.at(day));
            for (int hour = 0; hour < RecordSchedule::kHours; ++hour) {
                const QRectF cell(kLeft + hour * cellWidth + 1, kTop + day * cellHeight + 1, cellWidth - 2, cellHeight - 2);
                const bool on = m_cells.at(day * RecordSchedule::kHours + hour);
                painter.fillRect(cell, !isEnabled() ? QColor(on ? "#35503a" : "#2a2a2a") : QColor(on ? "#2e9e4f" : "#333333"));
            }
        }
    }
    void mousePressEvent(QMouseEvent* event) override {
        const int cell = cellAt(event->position());
        if (!m_editable || event->button() != Qt::LeftButton || cell < 0) {
            return;
        }
        m_painting = true;
        m_paintValue = !m_cells.at(cell);
        paintCell(cell);
    }
    void mouseMoveEvent(QMouseEvent* event) override {
        if (m_painting) {
            paintCell(cellAt(event->position()));
        }
    }
    void mouseReleaseEvent(QMouseEvent*) override { m_painting = false; }

private:
    static constexpr int kLeft = 56;   // 요일 이름
    static constexpr int kTop = 20;    // 시간 숫자

    int cellAt(const QPointF& point) const {
        const double cellWidth = double(width() - kLeft - 2) / RecordSchedule::kHours;
        const double cellHeight = double(height() - kTop - 2) / RecordSchedule::kDays;
        const int hour = int((point.x() - kLeft) / cellWidth);
        const int day = int((point.y() - kTop) / cellHeight);
        if (point.x() < kLeft || point.y() < kTop || hour < 0 || hour >= RecordSchedule::kHours || day < 0 || day >= RecordSchedule::kDays) {
            return -1;
        }
        return day * RecordSchedule::kHours + hour;
    }
    void paintCell(int cell) {
        if (cell < 0 || m_cells.at(cell) == m_paintValue) {
            return;
        }
        m_cells[cell] = m_paintValue;
        update();
        emit edited();
    }

    QList<bool> m_cells;
    QStringList m_dayNames;
    bool m_editable = true;
    bool m_painting = false;
    bool m_paintValue = true;
};

RecordScheduleView::RecordScheduleView(QWidget* parent)
    : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 12, 16, 12);
    layout->setSpacing(8);

    auto* hint = new QLabel(tr("record_schedule_view.hint"), this);
    hint->setWordWrap(true);
    hint->setStyleSheet("color: #aaaaaa;");
    layout->addWidget(hint);

    m_table = new QTableWidget(0, ColumnCount, this);
    m_table->setHorizontalHeaderLabels({tr("record_schedule_view.column_camera"), tr("record_schedule_view.column_address"),
                                        tr("record_schedule_view.column_record"), tr("record_schedule_view.column_schedule"),
                                        tr("record_schedule_view.column_state")});
    m_table->verticalHeader()->hide();
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->horizontalHeader()->setSectionResizeMode(NameColumn, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(AddressColumn, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(RecordColumn, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(ScheduleColumn, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(StateColumn, QHeaderView::Stretch);
    layout->addWidget(m_table, 1);
    connect(m_table, &QTableWidget::itemChanged, this, &RecordScheduleView::onItemChanged);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &RecordScheduleView::onSelectionChanged);

    m_summary = new QLabel(this);
    m_summary->setStyleSheet("color: #aaaaaa;");
    layout->addWidget(m_summary);

    // 고른 카메라의 주간 일정
    m_scheduleTitle = new QLabel(this);
    m_scheduleTitle->setStyleSheet("font-weight: bold; padding-top: 8px;");
    layout->addWidget(m_scheduleTitle);
    m_grid = new ScheduleGrid(this);
    layout->addWidget(m_grid);
    connect(m_grid, &ScheduleGrid::edited, this, [this]() {
        m_dirty = true;
        updateEditButtons();
    });

    auto* buttons = new QHBoxLayout();
    m_alwaysButton = new QPushButton(tr("record_schedule_view.fill_always"), this);
    m_weekdaysButton = new QPushButton(tr("record_schedule_view.fill_weekdays"), this);
    m_clearButton = new QPushButton(tr("record_schedule_view.fill_clear"), this);
    m_revertButton = new QPushButton(tr("record_schedule_view.revert"), this);
    m_applyAllButton = new QPushButton(tr("record_schedule_view.apply_all"), this);
    m_applyButton = new QPushButton(tr("record_schedule_view.apply"), this);
    buttons->addWidget(m_alwaysButton);
    buttons->addWidget(m_weekdaysButton);
    buttons->addWidget(m_clearButton);
    buttons->addStretch(1);
    buttons->addWidget(m_revertButton);
    buttons->addWidget(m_applyAllButton);
    buttons->addWidget(m_applyButton);
    layout->addLayout(buttons);
    connect(m_alwaysButton, &QPushButton::clicked, this, [this]() { m_grid->fill(true); });
    connect(m_weekdaysButton, &QPushButton::clicked, this, [this]() { m_grid->fillWeekdays(9, 18); });
    connect(m_clearButton, &QPushButton::clicked, this, [this]() { m_grid->fill(false); });
    connect(m_revertButton, &QPushButton::clicked, this, [this]() { loadGrid(m_editCameraId); });
    connect(m_applyButton, &QPushButton::clicked, this, [this]() { onApply(false); });
    connect(m_applyAllButton, &QPushButton::clicked, this, [this]() { onApply(true); });
    loadGrid(QString());
}

void RecordScheduleView::setManagers(CameraDirectory* cameras, CameraEditor* editor) {
    m_cameras = cameras;
    m_editor = editor;
    if (cameras) {
        connect(cameras, &CameraDirectory::cameraAdded, this, &RecordScheduleView::refresh);
        connect(cameras, &CameraDirectory::cameraRemoved, this, &RecordScheduleView::refresh);
        connect(cameras, &CameraDirectory::cameraUpdated, this, &RecordScheduleView::refresh);
        connect(cameras, &CameraDirectory::cameraStatusChanged, this, &RecordScheduleView::refresh);
    }
    if (editor) {
        // 실패하면 등록부는 그대로다: 다시 그려서 체크를 되돌린다.
        connect(editor, &CameraEditor::failed, this, &RecordScheduleView::refresh);
    }
    refresh();
}

void RecordScheduleView::setEditingAllowed(bool allowed) {
    m_editingAllowed = allowed;
    refresh();
}

void RecordScheduleView::refresh() {
    QList<CameraInfo> cameras = m_cameras ? m_cameras->getAllCameras() : QList<CameraInfo>();
    std::sort(cameras.begin(), cameras.end(), [](const CameraInfo& a, const CameraInfo& b) {
        return a.name == b.name ? a.id < b.id : a.name.localeAwareCompare(b.name) < 0;
    });
    const QString selected = m_table->currentRow() >= 0 ? m_table->item(m_table->currentRow(), NameColumn)->data(Qt::UserRole).toString()
                                                        : QString();
    const QScopedValueRollback<bool> filling(m_filling, true);
    m_table->setRowCount(cameras.size());
    int recorded = 0;
    for (int row = 0; row < cameras.size(); ++row) {
        const CameraInfo& camera = cameras.at(row);
        auto* name = new QTableWidgetItem(camera.name);
        name->setData(Qt::UserRole, camera.id);
        m_table->setItem(row, NameColumn, name);
        m_table->setItem(row, AddressColumn, new QTableWidgetItem(camera.ip));

        auto* record = new QTableWidgetItem(tr(camera.recordEnabled ? "record_schedule_view.record_always" : "record_schedule_view.record_off"));
        record->setFlags(m_editingAllowed ? Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable
                                          : Qt::ItemIsSelectable);
        record->setCheckState(camera.recordEnabled ? Qt::Checked : Qt::Unchecked);
        m_table->setItem(row, RecordColumn, record);

        const int hours = RecordSchedule::hoursPerWeek(camera.recordSchedule);
        m_table->setItem(row, ScheduleColumn, new QTableWidgetItem(
            !camera.recordEnabled ? QString("-")
            : hours == RecordSchedule::kCells ? tr("record_schedule_view.schedule_always")
                                              : tr("record_schedule_view.schedule_hours").arg(hours)));

        // 엔진이 알려 주는 것으로만 정한다: recording (지금 녹화 세션이 있다) 과 메인 스트림의 상태.
        // 세션이 없으면 일정이 있는 카메라는 "일정 밖", 없는 카메라는 엔진이 녹화하지 않는 중이다 (--no-record 등).
        QString state;
        QColor color("#aaaaaa");
        if (!camera.recordEnabled) {
            state = tr("record_schedule_view.state_off");
        } else if (!camera.recording && !camera.recordError.isEmpty()) {
            // 카메라는 붙어 있는데 녹화 파일을 쓰지 못한다 (폴더, 디스크).
            state = tr("record_schedule_view.state_write_failed").arg(camera.recordError);
            color = QColor("#ff6b6b");
        } else if (!camera.recording) {
            state = tr(camera.recordSchedule.isEmpty() ? "record_schedule_view.state_idle" : "record_schedule_view.state_outside");
        } else if (camera.mainStreamState == StreamState::Ok) {
            state = tr("record_schedule_view.state_recording");
            color = QColor("#4caf50");
        } else if (camera.mainStreamState == StreamState::Failed) {
            state = tr("record_schedule_view.state_failed").arg(camera.mainStreamError);
            color = QColor("#ff6b6b");
        } else {
            state = tr("record_schedule_view.state_connecting");
        }
        auto* stateItem = new QTableWidgetItem(state);
        stateItem->setForeground(color);
        m_table->setItem(row, StateColumn, stateItem);

        recorded += camera.recording ? 1 : 0;
        if (camera.id == selected) {
            m_table->setCurrentCell(row, NameColumn);
        }
    }
    m_summary->setText(tr("record_schedule_view.summary").arg(recorded).arg(cameras.size()));

    // 격자: 고치는 중이 아니면 등록부의 값으로 맞춘다 (다른 곳에서 바뀌었거나 방금 보낸 것이 반영됐다).
    if (!m_editCameraId.isEmpty() && !(m_cameras && m_cameras->contains(m_editCameraId))) {
        loadGrid(QString());
    } else if (!m_dirty) {
        loadGrid(m_editCameraId);
    }
}

QString RecordScheduleView::selectedCameraId() const {
    const int row = m_table->currentRow();
    return row >= 0 && m_table->item(row, NameColumn) ? m_table->item(row, NameColumn)->data(Qt::UserRole).toString() : QString();
}

void RecordScheduleView::onSelectionChanged() {
    if (m_filling) {
        return;
    }
    const QString id = selectedCameraId();
    if (id != m_editCameraId) {
        loadGrid(id);      // 다른 카메라를 고르면 보내지 않은 수정은 버린다
    }
}

void RecordScheduleView::loadGrid(const QString& cameraId) {
    m_editCameraId = m_cameras && m_cameras->contains(cameraId) ? cameraId : QString();
    m_dirty = false;
    if (m_editCameraId.isEmpty()) {
        m_scheduleTitle->setText(tr("record_schedule_view.schedule_none_selected"));
        m_grid->setSchedule(QString());
    } else {
        const CameraInfo camera = m_cameras->getCamera(m_editCameraId);
        m_scheduleTitle->setText(tr("record_schedule_view.schedule_title").arg(camera.name));
        m_grid->setSchedule(camera.recordSchedule);
    }
    updateEditButtons();
}

void RecordScheduleView::updateEditButtons() {
    const bool editable = m_editingAllowed && !m_editCameraId.isEmpty();
    m_grid->setEnabled(!m_editCameraId.isEmpty());
    m_grid->setEditable(editable);
    m_grid->update();
    for (QPushButton* button : {m_alwaysButton, m_weekdaysButton, m_clearButton, m_applyAllButton}) {
        button->setEnabled(editable);
    }
    m_revertButton->setEnabled(editable && m_dirty);
    m_applyButton->setEnabled(editable && m_dirty);
}

// 격자의 일정을 고른 카메라(또는 모든 카메라)에 보낸다. 한 칸도 칠하지 않은 일정은 "녹화하지 않는다"는 뜻이라
// 그대로 보낸다 (녹화를 아예 끄려면 표의 체크 상자가 더 분명하다).
void RecordScheduleView::onApply(bool allCameras) {
    if (!m_cameras || !m_editor || m_editCameraId.isEmpty()) {
        return;
    }
    const QString schedule = m_grid->schedule();
    QList<CameraInfo> targets;
    if (allCameras) {
        targets = m_cameras->getAllCameras();
    } else {
        targets << m_cameras->getCamera(m_editCameraId);
    }
    m_dirty = false;
    int sent = 0;
    for (CameraInfo camera : std::as_const(targets)) {
        if (camera.recordSchedule == schedule) {
            continue;
        }
        camera.recordSchedule = schedule;
        m_editor->updateCamera(camera);     // 비밀번호는 비어 있다: 엔진은 저장된 것을 그대로 둔다
        ++sent;
    }
    qInfo() << "Record schedule: sent to" << sent << "camera(s)," << RecordSchedule::hoursPerWeek(schedule) << "hours per week";
    updateEditButtons();
}

void RecordScheduleView::showSampleForTesting() {
    if (m_table->rowCount() > 0) {
        m_table->setCurrentCell(0, NameColumn);
        m_grid->fillWeekdays(9, 18);
    }
}

void RecordScheduleView::onItemChanged(QTableWidgetItem* item) {
    if (m_filling || item->column() != RecordColumn || !m_cameras || !m_editor) {
        return;
    }
    const QString id = m_table->item(item->row(), NameColumn)->data(Qt::UserRole).toString();
    if (!m_cameras->contains(id)) {
        return;
    }
    CameraInfo camera = m_cameras->getCamera(id);
    const bool wanted = item->checkState() == Qt::Checked;
    if (camera.recordEnabled == wanted) {
        return;
    }
    camera.recordEnabled = wanted;
    qInfo().noquote() << "Record schedule:" << camera.name << (wanted ? "record always" : "do not record");
    // 비밀번호는 비어 있다 (목록에는 오지 않는다): 엔진은 저장된 것을 그대로 둔다.
    m_editor->updateCamera(camera);
}

#include "record_schedule_view.moc"
