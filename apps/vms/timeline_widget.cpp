#include "timeline_widget.h"

#include <QPainter>
#include <QMouseEvent>
#include <QWheelEvent>
#include <cmath>

TimelineWidget::TimelineWidget(QWidget* parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setMinimumHeight(60);
    
    QPalette pal = palette();
    pal.setColor(QPalette::Window, QColor(30, 30, 30));
    setPalette(pal);
    setAutoFillBackground(true);
}

TimelineWidget::~TimelineWidget() {
}

void TimelineWidget::setDuration(int64_t duration) {
    m_duration = duration;
    m_viewDuration = duration;
    m_viewStart = 0;
    update();
}

void TimelineWidget::setCurrentPosition(int64_t position) {
    m_currentPosition = position;
    
    // 확대한 채로 재생 위치가 화면을 벗어나면 따라간다 (위치가 왼쪽 1/4 지점에 오게).
    if (position < m_viewStart || position > m_viewStart + m_viewDuration) {
        m_viewStart = qBound(0LL, position - m_viewDuration / 4, qMax(0LL, m_duration - m_viewDuration));
    }
    
    update();
}

void TimelineWidget::setRecordingSegments(const QVector<RecordingSegment>& segments) {
    m_segments = segments;
    update();
}

void TimelineWidget::setEventMarkers(const QVector<TimelineMarker>& markers) {
    m_markers = markers;
    update();
}

void TimelineWidget::setStartTime(const QDateTime& startTime) {
    m_startTime = startTime;
    update();
}

void TimelineWidget::setViewSpan(int64_t span, int64_t anchor) {
    if (m_duration <= 0) {
        return;
    }
    span = qBound(qMin(MIN_VIEW_MS, m_duration), span, m_duration);
    // anchor 가 화면에서 차지하던 자리(0~1)를 지킨다. 화면 밖이었으면 가운데에 놓는다.
    double ratio = 0.5;
    if (m_viewDuration > 0 && anchor >= m_viewStart && anchor <= m_viewStart + m_viewDuration) {
        ratio = static_cast<double>(anchor - m_viewStart) / m_viewDuration;
    }
    const int64_t before = m_viewDuration;
    m_viewDuration = span;
    m_viewStart = qBound(0LL, anchor - static_cast<int64_t>(ratio * span), m_duration - span);
    update();
    if (span != before) {
        emit viewSpanChanged(span);
    }
}

void TimelineWidget::showSpanAround(int64_t span, int64_t center) {
    if (m_duration <= 0) {
        return;
    }
    span = qBound(qMin(MIN_VIEW_MS, m_duration), span, m_duration);
    const int64_t before = m_viewDuration;
    m_viewDuration = span;
    m_viewStart = qBound(0LL, center - span / 2, m_duration - span);
    update();
    if (span != before) {
        emit viewSpanChanged(span);
    }
}

void TimelineWidget::setZoomLevel(double level) {
    setViewSpan(static_cast<int64_t>(m_duration / qMax(1.0, level)), m_viewStart + m_viewDuration / 2);
}

void TimelineWidget::zoomIn() {
    setViewSpan(static_cast<int64_t>(m_viewDuration / 1.5), m_viewStart + m_viewDuration / 2);
}

void TimelineWidget::zoomOut() {
    setViewSpan(static_cast<int64_t>(m_viewDuration * 1.5), m_viewStart + m_viewDuration / 2);
}

void TimelineWidget::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    
    drawBackground(painter);
    drawTimeScale(painter);
    drawRecordingSegments(painter);
    drawEventMarkers(painter);
    drawCurrentPosition(painter);
    
    if (m_hoverX >= 0) {
        drawHoverPosition(painter);
    }
}

void TimelineWidget::drawBackground(QPainter& painter) {
    QRect timelineRect(MARGIN_LEFT, MARGIN_TOP, 
                       width() - MARGIN_LEFT - MARGIN_RIGHT,
                       height() - MARGIN_TOP - MARGIN_BOTTOM);
    
    painter.fillRect(timelineRect, QColor(45, 45, 48));
    painter.setPen(QColor(80, 80, 80));
    painter.drawRect(timelineRect);
}

void TimelineWidget::drawTimeScale(QPainter& painter) {
    if (m_viewDuration <= 0) return;
    
    painter.setPen(QColor(150, 150, 150));
    painter.setFont(QFont("Arial", 8));
    
    
    // 눈금 간격: 글자가 겹치지 않도록 눈금 사이가 70픽셀 이상 되는 가장 작은 간격을 고른다.
    const int timelineWidth = qMax(1, width() - MARGIN_LEFT - MARGIN_RIGHT);
    static const int64_t kIntervals[] = {1000, 5000, 10000, 30000, 60000, 5 * 60000, 10 * 60000, 30 * 60000,
                                         3600000, 2 * 3600000, 3 * 3600000, 6 * 3600000, 12 * 3600000};
    int64_t interval = kIntervals[0];
    for (const int64_t candidate : kIntervals) {
        interval = candidate;
        if (static_cast<double>(candidate) / m_viewDuration * timelineWidth >= 70.0) {
            break;
        }
    }

    int64_t start = (m_viewStart / interval) * interval;
    
    for (int64_t t = start; t <= m_viewStart + m_viewDuration; t += interval) {
        int x = timestampToPosition(t);
        
        if (x >= MARGIN_LEFT && x <= width() - MARGIN_RIGHT) {
            painter.drawLine(x, MARGIN_TOP, x, MARGIN_TOP + 5);
            
            QString timeStr = formatTime(t);
            QRect textRect = painter.fontMetrics().boundingRect(timeStr);
            const int textX = qMin(x - textRect.width() / 2, width() - textRect.width() - 2);   // 마지막 눈금이 잘리지 않게
            painter.drawText(textX, height() - 5, timeStr);
        }
    }
}

void TimelineWidget::setExtraRows(const QVector<QVector<RecordingSegment>>& rows) {
    m_extraRows = rows;
    update();
}

void TimelineWidget::drawSegmentRow(QPainter& painter, const QVector<RecordingSegment>& segments, int y, int rowHeight,
                                    const QColor& color) {
    for (const RecordingSegment& segment : segments) {
        // 보이는 범위로 자르고, 짧은 구간도 보이도록 최소 2픽셀로 그린다 (하루 눈금에서 16초는 1픽셀도 안 된다).
        int x1 = qMax(MARGIN_LEFT, timestampToPosition(segment.startTime));
        int x2 = qMin(width() - MARGIN_RIGHT, timestampToPosition(segment.endTime));
        if (x2 < MARGIN_LEFT || x1 > width() - MARGIN_RIGHT) {
            continue;
        }
        x2 = qMax(x2, x1 + 2);
        painter.fillRect(QRect(x1, y, x2 - x1, rowHeight), segment.hasAlarm ? QColor(220, 50, 50, 150) : color);
    }
}

void TimelineWidget::drawRecordingSegments(QPainter& painter) {
    if (!m_extraRows.isEmpty()) {
        // 위 절반은 주 카메라, 아래 절반을 나머지 카메라들이 줄마다 나눠 쓴다.
        const int top = MARGIN_TOP + 10;
        const int total = height() - MARGIN_TOP - MARGIN_BOTTOM - 20;
        const int mainHeight = total / 2;
        drawSegmentRow(painter, m_segments, top, mainHeight, QColor(0, 120, 215, 150));
        const int rows = m_extraRows.size();
        const int rowHeight = qMax(2, (total - mainHeight - 2 * rows) / rows);
        for (int i = 0; i < rows; ++i) {
            drawSegmentRow(painter, m_extraRows.at(i), top + mainHeight + 2 + i * (rowHeight + 2), rowHeight, QColor(0, 170, 140, 150));
        }
        return;
    }

    if (m_segments.isEmpty() && m_duration > 0) {
        int x1 = timestampToPosition(0);
        int x2 = timestampToPosition(m_duration);
        
        QRect segmentRect(x1, MARGIN_TOP + 10, x2 - x1, height() - MARGIN_TOP - MARGIN_BOTTOM - 20);
        painter.fillRect(segmentRect, QColor(0, 120, 215, 150));
        return;
    }
    
    drawSegmentRow(painter, m_segments, MARGIN_TOP + 10, height() - MARGIN_TOP - MARGIN_BOTTOM - 20, QColor(0, 120, 215, 150));
}

void TimelineWidget::drawEventMarkers(QPainter& painter) {
    // 하루에 수천 개가 올 수 있으므로 같은 픽셀에는 한 번만 그린다.
    const int bottom = height() - MARGIN_BOTTOM;
    // 색이 다른 것(다른 종류)은 같은 픽셀이라도 그린다: 나중 것이 위에 온다.
    int lastX = -1;
    QRgb lastColor = 0;
    painter.setPen(Qt::NoPen);
    for (const TimelineMarker& marker : std::as_const(m_markers)) {
        const int x = timestampToPosition(marker.time);
        if ((x == lastX && marker.color.rgb() == lastColor) || x < MARGIN_LEFT || x > width() - MARGIN_RIGHT) {
            continue;
        }
        lastX = x;
        lastColor = marker.color.rgb();
        QColor line = marker.color;
        line.setAlpha(200);
        painter.fillRect(x, bottom - 12, 1, 12, line);
        painter.setBrush(marker.color);
        QPolygon triangle;
        triangle << QPoint(x - 4, bottom) << QPoint(x + 4, bottom) << QPoint(x, bottom - 7);
        painter.drawPolygon(triangle);
    }
}

void TimelineWidget::drawCurrentPosition(QPainter& painter) {
    int x = timestampToPosition(m_currentPosition);
    
    if (x >= MARGIN_LEFT && x <= width() - MARGIN_RIGHT) {
        painter.setPen(QPen(QColor(255, 200, 0), 2));
        painter.drawLine(x, MARGIN_TOP, x, height() - MARGIN_BOTTOM);
        
        QPolygon triangle;
        triangle << QPoint(x - 5, MARGIN_TOP - 2)
                 << QPoint(x + 5, MARGIN_TOP - 2)
                 << QPoint(x, MARGIN_TOP + 5);
        painter.setBrush(QColor(255, 200, 0));
        painter.drawPolygon(triangle);
    }
}

void TimelineWidget::drawHoverPosition(QPainter& painter) {
    if (m_hoverX < MARGIN_LEFT || m_hoverX > width() - MARGIN_RIGHT) {
        return;
    }
    
    painter.setPen(QPen(QColor(255, 255, 255, 100), 1, Qt::DashLine));
    painter.drawLine(m_hoverX, MARGIN_TOP, m_hoverX, height() - MARGIN_BOTTOM);
    
    int64_t timestamp = positionToTimestamp(m_hoverX);
    QString timeStr = formatTime(timestamp);

    // 이벤트 표시 가까이(5픽셀)면 그 이벤트의 글을 보여 준다. 여러 개가 겹치면 가장 가까운 것과 개수.
    const TimelineMarker* nearest = nullptr;
    int nearestDistance = 6;
    int nearCount = 0;
    for (const TimelineMarker& marker : std::as_const(m_markers)) {
        const int distance = qAbs(timestampToPosition(marker.time) - m_hoverX);
        if (distance <= 5) {
            ++nearCount;
            if (distance < nearestDistance) {
                nearestDistance = distance;
                nearest = &marker;
            }
        }
    }
    if (nearest) {
        timeStr = nearCount > 1 ? QString("%1  (+%2)").arg(nearest->text).arg(nearCount - 1) : nearest->text;
    }
    
    painter.setPen(Qt::white);
    painter.setFont(QFont("Arial", 9));
    
    QRect textRect = painter.fontMetrics().boundingRect(timeStr);
    int textX = qBound(MARGIN_LEFT, m_hoverX - textRect.width() / 2, 
                       width() - MARGIN_RIGHT - textRect.width());
    
    painter.fillRect(textX - 2, MARGIN_TOP - 18, textRect.width() + 4, textRect.height() + 2,
                     QColor(0, 0, 0, 180));
    painter.drawText(textX, MARGIN_TOP - 5, timeStr);
}

int64_t TimelineWidget::positionToTimestamp(int x) const {
    int timelineWidth = width() - MARGIN_LEFT - MARGIN_RIGHT;
    if (m_viewDuration <= 0) return 0;
    
    double ratio = static_cast<double>(x - MARGIN_LEFT) / timelineWidth;
    
    return m_viewStart + static_cast<int64_t>(ratio * m_viewDuration);
}

int TimelineWidget::timestampToPosition(int64_t timestamp) const {
    int timelineWidth = width() - MARGIN_LEFT - MARGIN_RIGHT;
    if (m_viewDuration <= 0) return MARGIN_LEFT;
    
    double ratio = static_cast<double>(timestamp - m_viewStart) / m_viewDuration;
    
    return MARGIN_LEFT + static_cast<int>(ratio * timelineWidth);
}

QString TimelineWidget::formatTime(int64_t timestamp) const {
    int64_t totalSeconds = timestamp / 1000;
    int hours = totalSeconds / 3600;
    int minutes = (totalSeconds / 60) % 60;
    int seconds = totalSeconds % 60;
    
    if (hours > 0) {
        return QString("%1:%2:%3")
            .arg(hours)
            .arg(minutes, 2, 10, QChar('0'))
            .arg(seconds, 2, 10, QChar('0'));
    } else {
        return QString("%1:%2")
            .arg(minutes)
            .arg(seconds, 2, 10, QChar('0'));
    }
}

void TimelineWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        if (event->modifiers() & Qt::ShiftModifier) {
            m_dragging = true;
            m_dragStartX = event->pos().x();
            m_dragStartViewStart = m_viewStart;
            setCursor(Qt::ClosedHandCursor);
        } else {
            int64_t timestamp = positionToTimestamp(event->pos().x());
            timestamp = qBound(0LL, timestamp, m_duration);
            emit positionClicked(timestamp);
        }
    }
    
    QWidget::mousePressEvent(event);
}

void TimelineWidget::mouseMoveEvent(QMouseEvent* event) {
    m_hoverX = event->pos().x();
    
    if (m_dragging) {
        int dx = event->pos().x() - m_dragStartX;
        int timelineWidth = width() - MARGIN_LEFT - MARGIN_RIGHT;
        int64_t dt = static_cast<int64_t>(-dx * m_viewDuration / timelineWidth);
        
        m_viewStart = qBound(0LL, m_dragStartViewStart + dt, m_duration - m_viewDuration);
    }
    
    update();
    QWidget::mouseMoveEvent(event);
}

void TimelineWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (m_dragging) {
        m_dragging = false;
        setCursor(Qt::ArrowCursor);
    }
    
    QWidget::mouseReleaseEvent(event);
}

void TimelineWidget::wheelEvent(QWheelEvent* event) {
    // 마우스가 가리키는 시각을 그 자리에 둔 채 넓히거나 좁힌다.
    const int delta = event->angleDelta().y();
    const int64_t anchor = qBound(0LL, positionToTimestamp(qRound(event->position().x())), m_duration);
    if (delta > 0) {
        setViewSpan(static_cast<int64_t>(m_viewDuration / 1.5), anchor);
    } else if (delta < 0) {
        setViewSpan(static_cast<int64_t>(m_viewDuration * 1.5), anchor);
    }
    event->accept();
}

void TimelineWidget::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    update();
}
