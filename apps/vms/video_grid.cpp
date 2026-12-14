#include "video_grid.h"
#include "video_widget.h"
#include "stream_receiver.h"

#include <QCursor>
#include <QApplication>
#include <QWheelEvent>
#include <QDateTime>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QLabel>
#include <QMimeData>
#include <QPushButton>
#include <QShortcut>
#include <QSizePolicy>
#include <cmath>
#include <algorithm>

namespace {
const int kArrowWidth = 44;
const int kArrowHeight = 96;
const int kArrowMargin = 10;
const int kHoverIntervalMs = 100;
const int kDragFlipDelayMs = 700;
}

VideoGrid::VideoGrid(QWidget* parent)
    : QWidget(parent)
    , m_gridLayout(new QGridLayout(this))
{
    m_gridLayout->setSpacing(2);
    m_gridLayout->setContentsMargins(2, 2, 2, 2);
    setAcceptDrops(true);   // 칸(VideoWidget)은 드롭을 받지 않으므로 이벤트가 여기로 올라온다

    setupOverlays();
    initLayout(4);
}

VideoGrid::~VideoGrid() {
    removeAllStreams();
}

void VideoGrid::initLayout(int cellCount) {
    m_cellCount = cellCount;
    createWidgets(cellCount);
    arrangeWidgets();
}

// ---------------------------------------------------------------------------
// 페이지 넘김 오버레이
// ---------------------------------------------------------------------------

void VideoGrid::setupOverlays() {
    const QString arrowStyle =
        "QPushButton { "
        "   background-color: rgba(0, 0, 0, 150); "
        "   color: white; "
        "   border: 1px solid rgba(255, 255, 255, 110); "
        "   border-radius: 8px; "
        "   font-size: 20px; "
        "} "
        "QPushButton:hover { "
        "   background-color: rgba(9, 71, 113, 230); "
        "   border: 1px solid #4da6ff; "
        "}";

    m_prevButton = new QPushButton(QString(QChar(0x25C0)), this);   // ◀
    m_nextButton = new QPushButton(QString(QChar(0x25B6)), this);   // ▶
    for (QPushButton* button : {m_prevButton, m_nextButton}) {
        button->setFixedSize(kArrowWidth, kArrowHeight);
        button->setStyleSheet(arrowStyle);
        button->setFocusPolicy(Qt::NoFocus);
        button->setCursor(Qt::PointingHandCursor);
        button->hide();
    }
    m_prevButton->setToolTip(tr("video_grid.previous_page"));
    m_nextButton->setToolTip(tr("video_grid.next_page"));
    connect(&m_alertTimer, &QTimer::timeout, this, &VideoGrid::expireAlerts);
    connect(m_prevButton, &QPushButton::clicked, this, [this]() { setPage(m_page - 1); });
    connect(m_nextButton, &QPushButton::clicked, this, [this]() { setPage(m_page + 1); });

    m_pageLabel = new QLabel(this);
    m_pageLabel->setStyleSheet(
        "QLabel { background-color: rgba(0, 0, 0, 150); color: white; "
        "border-radius: 10px; padding: 3px 12px; font-size: 12px; }");
    m_pageLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_pageLabel->hide();

    auto* prevShortcut = new QShortcut(QKeySequence(Qt::Key_PageUp), this);
    prevShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(prevShortcut, &QShortcut::activated, this, [this]() { setPage(m_page - 1); });
    auto* nextShortcut = new QShortcut(QKeySequence(Qt::Key_PageDown), this);
    nextShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(nextShortcut, &QShortcut::activated, this, [this]() { setPage(m_page + 1); });

    m_hoverTimer.setInterval(kHoverIntervalMs);
    connect(&m_hoverTimer, &QTimer::timeout, this, &VideoGrid::updateOverlays);

    m_dragFlipTimer.setSingleShot(true);
    m_dragFlipTimer.setInterval(kDragFlipDelayMs);
    connect(&m_dragFlipTimer, &QTimer::timeout, this, &VideoGrid::onDragFlipTimeout);
}

void VideoGrid::positionOverlays() {
    const int y = (height() - kArrowHeight) / 2;
    m_prevButton->move(kArrowMargin, y);
    m_nextButton->move(width() - kArrowWidth - kArrowMargin, y);

    const int first = pageBase() + 1;
    const int last = pageBase() + m_cellCount;
    m_pageLabel->setText(first == last
        ? tr("video_grid.page_label_single").arg(first).arg(m_page + 1).arg(pageCount())
        : tr("video_grid.page_label_range").arg(first).arg(last).arg(m_page + 1).arg(pageCount()));
    m_pageLabel->adjustSize();
    m_pageLabel->move((width() - m_pageLabel->width()) / 2, height() - m_pageLabel->height() - kArrowMargin);
}

int VideoGrid::edgeDirectionAt(const QPoint& pos) const {
    if (m_isMaximized || !rect().contains(pos)) {
        return 0;
    }
    // 가장자리 영역: 폭의 1/8, 최소 70px
    const int zone = qMax(70, width() / 8);
    if (pos.x() < zone && m_page > 0) {
        return -1;
    }
    if (pos.x() >= width() - zone && m_page < pageCount() - 1) {
        return 1;
    }
    return 0;
}

void VideoGrid::updateOverlays() {
    const int direction = isVisible() ? edgeDirectionAt(mapFromGlobal(QCursor::pos())) : 0;

    const bool showPrev = direction < 0;
    const bool showNext = direction > 0;
    if (showPrev || showNext) {
        positionOverlays();
        // 영상 칸이 다시 만들어지면 그 위로 올라와야 한다.
        m_prevButton->raise();
        m_nextButton->raise();
        m_pageLabel->raise();
    }
    m_prevButton->setVisible(showPrev);
    m_nextButton->setVisible(showNext);
    m_pageLabel->setVisible(showPrev || showNext);
}

void VideoGrid::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    positionOverlays();
}

void VideoGrid::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    m_hoverTimer.start();
}

void VideoGrid::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    m_hoverTimer.stop();
    updateOverlays();
}

// ---------------------------------------------------------------------------
// 페이지
// ---------------------------------------------------------------------------

int VideoGrid::pageCount() const {
    // 9분할처럼 16 이 칸 수로 나누어떨어지지 않으면 마지막 페이지에 빈 칸이 남는다.
    // 그 남는 칸에 배정된 카메라가 있으면 다른 레이아웃에서도 닿을 수 있도록 페이지를 늘린다.
    int needed = MAX_CHANNELS;
    for (auto it = m_streams.begin(); it != m_streams.end(); ++it) {
        needed = qMax(needed, it->slotIndex + 1);
    }
    return (needed + m_cellCount - 1) / m_cellCount;
}

void VideoGrid::setPage(int page) {
    if (m_isMaximized) {
        return;
    }
    page = qBound(0, page, pageCount() - 1);
    if (page == m_page) {
        return;
    }
    m_page = page;
    refreshWidgets();
    updateOverlays();
    emit visibleSlotsChanged();
}

int VideoGrid::nextOccupiedPage() const {
    const int pages = pageCount();
    for (int step = 1; step < pages; ++step) {
        const int page = (m_page + step) % pages;
        for (auto it = m_streams.begin(); it != m_streams.end(); ++it) {
            if (it->slotIndex / m_cellCount == page) {
                return page;
            }
        }
    }
    return -1;
}

void VideoGrid::wheelForTesting(int steps, const QPointF& at) {
    for (VideoWidget* widget : std::as_const(m_widgets)) {
        if (!widget->isVisible()) {
            continue;
        }
        const QPointF pos(widget->width() * at.x(), widget->height() * at.y());
        QWheelEvent event(pos, widget->mapToGlobal(pos), QPoint(), QPoint(0, 120 * steps), Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false);
        QApplication::sendEvent(widget, &event);
    }
}

void VideoGrid::showSlot(int slot) {
    if (slot >= 0) {
        setPage(slot / m_cellCount);
    }
}

void VideoGrid::setLayout(int cellCount) {
    // 지원하는 레이아웃: 1, 4, 8 (1+7), 9, 16
    if (cellCount != 1 && cellCount != 4 && cellCount != 8 &&
        cellCount != 9 && cellCount != 16) {
        return;
    }

    if (m_cellCount == cellCount && !m_isMaximized) {
        return;
    }

    // 선택한 칸이 있으면 그 칸이, 없으면 지금 보던 첫 칸이 새 레이아웃에서도 보이도록 페이지를 고른다.
    const int anchorSlot = (m_selectedSlot >= pageBase() && m_selectedSlot < pageBase() + m_cellCount)
        ? m_selectedSlot : pageBase();

    m_isMaximized = false;
    m_maximizedWidgetIndex = -1;
    m_cellCount = cellCount;
    m_previousLayout = cellCount;
    m_page = qBound(0, anchorSlot / cellCount, pageCount() - 1);

    createWidgets(cellCount);
    arrangeWidgets();
    refreshWidgets();
    updateOverlays();

    emit layoutChanged(cellCount);
}

// ---------------------------------------------------------------------------
// 화면의 칸
// ---------------------------------------------------------------------------

void VideoGrid::createWidgets(int count) {
    setDropTarget(-1);   // 아래에서 칸이 지워질 수 있다

    for (VideoWidget* widget : m_widgets) {
        m_gridLayout->removeWidget(widget);
        widget->removeStreamReceiver();
        widget->hide();
    }

    while (m_widgets.size() > count) {
        VideoWidget* widget = m_widgets.takeLast();
        delete widget;
    }

    while (m_widgets.size() < count) {
        VideoWidget* widget = new VideoWidget(this);
        widget->setShowStats(m_showStats);

        connect(widget, &VideoWidget::clicked,
                this, &VideoGrid::onWidgetClicked);
        connect(widget, &VideoWidget::doubleClicked,
                this, &VideoGrid::onWidgetDoubleClicked);
        connect(widget, &VideoWidget::contextMenuRequested,
                this, &VideoGrid::onContextMenuRequested);

        m_widgets.append(widget);
    }
}

// 현재 페이지에 맞게 각 칸의 카메라, 리시버, 선택 표시를 다시 건다.
void VideoGrid::refreshWidgets() {
    QVector<const StreamInfo*> bySlot(m_widgets.size(), nullptr);
    for (auto it = m_streams.begin(); it != m_streams.end(); ++it) {
        const int index = it->slotIndex - pageBase();
        if (index >= 0 && index < m_widgets.size()) {
            bySlot[index] = &it.value();
        }
    }

    for (int i = 0; i < m_widgets.size(); ++i) {
        VideoWidget* widget = m_widgets[i];
        const StreamInfo* stream = bySlot[i];
        if (stream) {
            widget->setCameraId(stream->cameraId);
            widget->setCameraName(stream->name);
            widget->setPaused(stream->paused);
            widget->setStatusText(stream->statusText);
            widget->setAlertText(stream->alertText);
            if (stream->receiver) {
                widget->setStreamReceiver(stream->receiver.data());
            } else {
                widget->removeStreamReceiver();
            }
        } else {
            widget->removeStreamReceiver();
            widget->setCameraId("");
            widget->setCameraName("");
            widget->setPaused(false);
            widget->setStatusText(QString());
            widget->setAlertText(QString());
        }
        widget->setSelected(pageBase() + i == m_selectedSlot);
    }
}

void VideoGrid::arrangeWidgets() {
    // 모든 위젯 제거
    for (int i = 0; i < m_widgets.size(); ++i) {
        m_gridLayout->removeWidget(m_widgets[i]);
    }

    // 이전 stretch 설정 초기화 (최대 4x4)
    for (int i = 0; i < 4; ++i) {
        m_gridLayout->setRowStretch(i, 0);
        m_gridLayout->setColumnStretch(i, 0);
    }

    // 특수 레이아웃: 8 (1+7)
    // [M M M S]
    // [M M M S]
    // [M M M S]
    // [S S S S]
    if (m_cellCount == 8) {
        // 메인 화면 (widget 0): 3x3 크기
        m_widgets[0]->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        m_gridLayout->addWidget(m_widgets[0], 0, 0, 3, 3);
        m_widgets[0]->show();

        // 오른쪽 3개 (widget 1, 2, 3)
        for (int i = 0; i < 3; ++i) {
            m_widgets[i + 1]->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
            m_gridLayout->addWidget(m_widgets[i + 1], i, 3, 1, 1);
            m_widgets[i + 1]->show();
        }

        // 하단 4개 (widget 4, 5, 6, 7)
        for (int i = 0; i < 4; ++i) {
            m_widgets[i + 4]->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
            m_gridLayout->addWidget(m_widgets[i + 4], 3, i, 1, 1);
            m_widgets[i + 4]->show();
        }

        // stretch 설정
        for (int i = 0; i < 4; ++i) {
            m_gridLayout->setRowStretch(i, 1);
            m_gridLayout->setColumnStretch(i, 1);
        }

        return;
    }

    // 일반 그리드 레이아웃 (1x1, 2x2, 3x3, 4x4)
    int gridSize = static_cast<int>(std::sqrt(m_cellCount));

    // 위젯 배치
    for (int i = 0; i < m_widgets.size(); ++i) {
        int row = i / gridSize;
        int col = i % gridSize;
        m_gridLayout->addWidget(m_widgets[i], row, col);
        m_widgets[i]->show();
        m_widgets[i]->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    // stretch 설정
    for (int i = 0; i < gridSize; ++i) {
        m_gridLayout->setRowStretch(i, 1);
        m_gridLayout->setColumnStretch(i, 1);
    }
}

// ---------------------------------------------------------------------------
// 카메라 배정
// ---------------------------------------------------------------------------

int VideoGrid::assignCamera(const QString& cameraId, const QString& name, int slot) {
    const bool slotGiven = slot >= 0 && slot < totalSlots();

    if (m_streams.contains(cameraId)) {
        StreamInfo& stream = m_streams[cameraId];
        stream.name = name;

        if (slotGiven && stream.slotIndex != slot) {
            // 이미 배정된 카메라를 다른 칸으로 옮긴다. 그 칸에 다른 카메라가 있으면 자리를 맞바꾼다.
            const int oldSlot = stream.slotIndex;
            for (auto it = m_streams.begin(); it != m_streams.end(); ++it) {
                if (it->slotIndex == slot) {
                    it->slotIndex = oldSlot;
                    break;
                }
            }
            m_streams[cameraId].slotIndex = slot;
        }
        refreshWidgets();
        return m_streams[cameraId].slotIndex;
    }

    if (!slotGiven) {
        // 현재 페이지의 첫 빈 칸, 없으면 전체에서 첫 빈 칸
        slot = -1;
        for (int i = pageBase(); i < pageBase() + m_cellCount && slot < 0; ++i) {
            if (cameraIdAt(i).isEmpty()) slot = i;
        }
        for (int i = 0; i < totalSlots() && slot < 0; ++i) {
            if (cameraIdAt(i).isEmpty()) slot = i;
        }
        if (slot < 0) {
            return -1;
        }
    }

    // 그 칸에 다른 카메라가 남아 있으면 배정을 지운다. 남겨 두면 두 카메라가 같은 칸을 가리킨다.
    for (auto it = m_streams.begin(); it != m_streams.end(); ++it) {
        if (it->slotIndex == slot) {
            m_streams.erase(it);
            break;
        }
    }

    StreamInfo stream;
    stream.cameraId = cameraId;
    stream.name = name;
    stream.slotIndex = slot;
    m_streams.insert(cameraId, stream);

    refreshWidgets();
    return slot;
}

void VideoGrid::setPaused(const QString& cameraId, bool paused) {
    auto it = m_streams.find(cameraId);
    if (it == m_streams.end() || it->paused == paused) {
        return;
    }
    it->paused = paused;
    refreshWidgets();
}

QImage VideoGrid::currentFrame(const QString& cameraId, qint64* timeMs) const {
    for (VideoWidget* widget : m_widgets) {
        if (!cameraId.isEmpty() && widget->cameraId() == cameraId && widget->isVisible()) {
            return widget->currentFrame(timeMs);
        }
    }
    return QImage();
}

void VideoGrid::setStatusText(const QString& cameraId, const QString& text) {
    auto it = m_streams.find(cameraId);
    if (it == m_streams.end() || it->statusText == text) {
        return;
    }
    it->statusText = text;
    const int index = it->slotIndex - pageBase();
    if (index >= 0 && index < m_widgets.size()) {
        m_widgets[index]->setStatusText(text);
    }
}

bool VideoGrid::setAlert(const QString& cameraId, const QString& text, int seconds) {
    auto it = m_streams.find(cameraId);
    if (it == m_streams.end()) {
        return false;
    }
    it->alertText = text;
    it->alertUntilMs = QDateTime::currentMSecsSinceEpoch() + seconds * 1000LL;
    const int index = it->slotIndex - pageBase();
    if (index >= 0 && index < m_widgets.size()) {
        m_widgets[index]->setAlertText(text);
    }
    if (!m_alertTimer.isActive()) {
        m_alertTimer.start(1000);
    }
    return true;
}

void VideoGrid::expireAlerts() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    bool left = false;
    for (auto it = m_streams.begin(); it != m_streams.end(); ++it) {
        if (it->alertText.isEmpty()) {
            continue;
        }
        if (now < it->alertUntilMs) {
            left = true;
            continue;
        }
        it->alertText.clear();
        const int index = it->slotIndex - pageBase();
        if (index >= 0 && index < m_widgets.size()) {
            m_widgets[index]->setAlertText(QString());
        }
    }
    if (!left) {
        m_alertTimer.stop();
    }
}

void VideoGrid::setReceiver(const QString& cameraId, StreamReceiver* receiver) {
    auto it = m_streams.find(cameraId);
    if (it == m_streams.end()) {
        return;
    }
    it->receiver = receiver;

    const int index = it->slotIndex - pageBase();
    if (index >= 0 && index < m_widgets.size()) {
        if (receiver) {
            m_widgets[index]->setStreamReceiver(receiver);
        } else {
            m_widgets[index]->removeStreamReceiver();
        }
    }
}

void VideoGrid::removeStream(const QString& cameraId) {
    if (m_streams.remove(cameraId) > 0) {
        refreshWidgets();
    }
}

void VideoGrid::removeAllStreams() {
    m_streams.clear();
    refreshWidgets();
}

QString VideoGrid::cameraIdAt(int slot) const {
    for (auto it = m_streams.begin(); it != m_streams.end(); ++it) {
        if (it->slotIndex == slot) {
            return it->cameraId;
        }
    }
    return QString();
}

QStringList VideoGrid::slotCameras() const {
    QStringList ids;
    for (int i = 0; i < MAX_CHANNELS; ++i) {
        ids.append(QString());
    }
    for (auto it = m_streams.begin(); it != m_streams.end(); ++it) {
        if (it->slotIndex < 0) {
            continue;
        }
        while (ids.size() <= it->slotIndex) {
            ids.append(QString());
        }
        ids[it->slotIndex] = it->cameraId;
    }
    return ids;
}

QStringList VideoGrid::visibleCameras() const {
    QStringList ids;
    for (auto it = m_streams.begin(); it != m_streams.end(); ++it) {
        if (it->slotIndex >= pageBase() && it->slotIndex < pageBase() + m_cellCount) {
            ids.append(it->cameraId);
        }
    }
    return ids;
}

bool VideoGrid::isCameraVisible(const QString& cameraId) const {
    auto it = m_streams.find(cameraId);
    return it != m_streams.end() && it->slotIndex >= pageBase() && it->slotIndex < pageBase() + m_cellCount;
}

// ---------------------------------------------------------------------------
// 끌어다 놓기
// ---------------------------------------------------------------------------

int VideoGrid::widgetIndexAt(const QPoint& pos) const {
    for (int i = 0; i < m_widgets.size(); ++i) {
        if (m_widgets[i]->isVisible() && m_widgets[i]->geometry().contains(pos)) {
            return i;
        }
    }
    return -1;
}

void VideoGrid::setDropTarget(int widgetIndex) {
    if (m_dropTargetIndex == widgetIndex) {
        return;
    }
    if (m_dropTargetIndex >= 0 && m_dropTargetIndex < m_widgets.size()) {
        m_widgets[m_dropTargetIndex]->setDropHighlight(false);
    }
    m_dropTargetIndex = widgetIndex;
    if (widgetIndex >= 0 && widgetIndex < m_widgets.size()) {
        m_widgets[widgetIndex]->setDropHighlight(true);
    }
}

void VideoGrid::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasFormat(VideoWidget::cameraMimeType())) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    } else {
        event->ignore();
    }
}

void VideoGrid::dragMoveEvent(QDragMoveEvent* event) {
    const QPoint pos = event->position().toPoint();
    const int index = event->mimeData()->hasFormat(VideoWidget::cameraMimeType())
        ? widgetIndexAt(pos) : -1;
    setDropTarget(index);

    // 끌고 있는 채 가장자리에 머물면 잠시 뒤 페이지를 넘긴다. 다른 페이지의 칸으로 옮길 때 쓴다.
    const int direction = index >= 0 ? edgeDirectionAt(pos) : 0;
    if (direction != m_dragFlipDirection) {
        m_dragFlipDirection = direction;
        if (direction != 0) {
            m_dragFlipTimer.start();
        } else {
            m_dragFlipTimer.stop();
        }
    }

    if (index >= 0) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    } else {
        event->ignore();   // 칸 사이의 틈
    }
}

void VideoGrid::dragLeaveEvent(QDragLeaveEvent* event) {
    setDropTarget(-1);
    m_dragFlipTimer.stop();
    m_dragFlipDirection = 0;
    event->accept();
}

void VideoGrid::onDragFlipTimeout() {
    const int direction = m_dragFlipDirection;
    m_dragFlipDirection = 0;   // 계속 머물면 dragMoveEvent 가 다시 건다
    if (direction != 0) {
        setPage(m_page + direction);
    }
}

void VideoGrid::dropEvent(QDropEvent* event) {
    const int index = widgetIndexAt(event->position().toPoint());
    setDropTarget(-1);
    m_dragFlipTimer.stop();
    m_dragFlipDirection = 0;

    const QString cameraId = QString::fromUtf8(event->mimeData()->data(VideoWidget::cameraMimeType()));
    if (index < 0 || cameraId.isEmpty()) {
        event->ignore();
        return;
    }
    event->setDropAction(Qt::CopyAction);
    event->accept();

    const int slot = pageBase() + index;
    m_selectedSlot = slot;
    refreshWidgets();
    emit cameraDropped(cameraId, slot);
}

// ---------------------------------------------------------------------------
// 선택, 확대
// ---------------------------------------------------------------------------

void VideoGrid::onWidgetClicked(const QString& cameraId) {
    // 빈 칸도 선택할 수 있어야 하므로 카메라 id 가 아니라 누른 위젯으로 칸을 찾는다.
    const int index = m_widgets.indexOf(qobject_cast<VideoWidget*>(sender()));
    m_selectedSlot = index >= 0 ? pageBase() + index : -1;
    for (int i = 0; i < m_widgets.size(); ++i) {
        m_widgets[i]->setSelected(i == index);
    }

    emit widgetClicked(m_selectedSlot, cameraId);
}

void VideoGrid::onWidgetDoubleClicked(const QString& cameraId) {
    const int index = m_widgets.indexOf(qobject_cast<VideoWidget*>(sender()));
    if (index >= 0) {
        toggleMaximize(index);
    }

    emit widgetDoubleClicked(index >= 0 ? pageBase() + index : -1, cameraId);
}

void VideoGrid::toggleMaximize(int widgetIndex) {
    if (widgetIndex < 0 || widgetIndex >= m_widgets.size()) {
        return;
    }

    if (m_isMaximized) {
        m_isMaximized = false;
        m_maximizedWidgetIndex = -1;

        createWidgets(m_previousLayout);
        arrangeWidgets();
        refreshWidgets();

        emit layoutChanged(m_previousLayout);
    } else {
        if (m_cellCount > 1) {
            m_previousLayout = m_cellCount;
        }

        m_isMaximized = true;
        m_maximizedWidgetIndex = widgetIndex;

        arrangeWidgetsMaximized(widgetIndex);

        emit layoutChanged(1);
    }
    updateOverlays();
}

void VideoGrid::arrangeWidgetsMaximized(int focusIndex) {
    for (int i = 0; i < m_widgets.size(); ++i) {
        m_gridLayout->removeWidget(m_widgets[i]);
        m_widgets[i]->hide();
    }

    for (int i = 0; i < 4; ++i) {
        m_gridLayout->setRowStretch(i, 0);
        m_gridLayout->setColumnStretch(i, 0);
    }

    if (focusIndex >= 0 && focusIndex < m_widgets.size()) {
        m_widgets[focusIndex]->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        m_gridLayout->addWidget(m_widgets[focusIndex], 0, 0, 1, 1);
        m_widgets[focusIndex]->show();

        m_gridLayout->setRowStretch(0, 1);
        m_gridLayout->setColumnStretch(0, 1);
    }
}

void VideoGrid::onContextMenuRequested(const QString& cameraId, const QPoint& pos) {
    const int index = m_widgets.indexOf(qobject_cast<VideoWidget*>(sender()));
    // 어느 칸의 메뉴인지 보이도록 오른쪽 클릭한 칸을 선택한다.
    if (index >= 0) {
        m_selectedSlot = pageBase() + index;
        for (int i = 0; i < m_widgets.size(); ++i) {
            m_widgets[i]->setSelected(i == index);
        }
    }
    emit contextMenuRequested(index >= 0 ? pageBase() + index : -1, cameraId, pos);
}

void VideoGrid::toggleStats() {
    m_showStats = !m_showStats;
    for (VideoWidget* widget : m_widgets) {
        widget->setShowStats(m_showStats);
    }
}
