#ifndef TIMELINE_WIDGET_H
#define TIMELINE_WIDGET_H

#include <QColor>
#include <QWidget>
#include <QDateTime>
#include <QVector>
#include <QPair>

struct RecordingSegment {
    int64_t startTime;
    int64_t endTime;
    bool hasAlarm = false;
};

// 타임라인 위의 한 점(카메라 이벤트). time 은 구간과 같은 단위(타임라인 시작부터의 밀리초).
struct TimelineMarker {
    int64_t time = 0;
    QString text;   // 마우스를 가까이 대면 보여 줄 글
    QColor color = QColor(255, 140, 0);   // 표시의 색 (이벤트 종류마다 다르게 준다)
};

class TimelineWidget : public QWidget {
    Q_OBJECT
    
public:
    explicit TimelineWidget(QWidget* parent = nullptr);
    ~TimelineWidget();
    
    void setDuration(int64_t duration);
    void setCurrentPosition(int64_t position);
    void setRecordingSegments(const QVector<RecordingSegment>& segments);
    void setStartTime(const QDateTime& startTime);
    // 다른 카메라들의 녹화 구간 (함께 재생하는 카메라). 주 구간 막대 아래에 줄마다 얇은 띠로 그린다. 빈 목록이면 없앤다.
    void setExtraRows(const QVector<QVector<RecordingSegment>>& rows);
    // 이벤트 표시. 시각 순으로 줄 것. 구간 막대 아래쪽에 작은 표시로 그리고, 가까이 대면 글을 보여 준다.
    void setEventMarkers(const QVector<TimelineMarker>& markers);
    
    // 보이는 범위. 기본은 전체(duration)이고 MIN_VIEW_MS 까지 좁힐 수 있다 (휠, 또는 아래 함수들).
    // setViewSpan: anchor 시각이 화면의 같은 자리에 머물게 넓히거나 좁힌다 (anchor 가 화면 밖이면 가운데로).
    // showSpanAround: 그 길이로 center 를 가운데에 놓는다.
    void setViewSpan(int64_t span, int64_t anchor);
    void showSpanAround(int64_t span, int64_t center);
    void setZoomLevel(double level);
    void zoomIn();
    void zoomOut();
    int64_t viewSpan() const { return m_viewDuration; }
    
    int64_t duration() const { return m_duration; }
    int64_t currentPosition() const { return m_currentPosition; }
    
signals:
    void positionClicked(int64_t timestamp);
    void rangeSelected(int64_t start, int64_t end);
    // 보이는 범위의 길이가 바뀌었다 (밀리초).
    void viewSpanChanged(int64_t span);
    
protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    
private:
    void drawBackground(QPainter& painter);
    void drawTimeScale(QPainter& painter);
    void drawRecordingSegments(QPainter& painter);
    void drawSegmentRow(QPainter& painter, const QVector<RecordingSegment>& segments, int y, int height, const QColor& color);
    void drawEventMarkers(QPainter& painter);
    void drawCurrentPosition(QPainter& painter);
    void drawHoverPosition(QPainter& painter);
    
    int64_t positionToTimestamp(int x) const;
    int timestampToPosition(int64_t timestamp) const;
    QString formatTime(int64_t timestamp) const;
    
    int64_t m_duration = 0;
    int64_t m_currentPosition = 0;
    int64_t m_viewStart = 0;
    int64_t m_viewDuration = 0;
    
    QDateTime m_startTime;
    QVector<RecordingSegment> m_segments;
    QVector<QVector<RecordingSegment>> m_extraRows;
    QVector<TimelineMarker> m_markers;
    
    static constexpr int64_t MIN_VIEW_MS = 60 * 1000;   // 가장 좁은 범위: 1분 (1픽셀이 0.1초보다 짧다)
    bool m_dragging = false;
    int m_dragStartX = 0;
    int64_t m_dragStartViewStart = 0;
    
    int m_hoverX = -1;
    
    static constexpr int MARGIN_LEFT = 50;
    static constexpr int MARGIN_RIGHT = 20;
    static constexpr int MARGIN_TOP = 20;
    static constexpr int MARGIN_BOTTOM = 25;
};

#endif // TIMELINE_WIDGET_H
