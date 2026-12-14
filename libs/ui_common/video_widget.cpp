#include "video_widget.h"
#include "stream_receiver.h"

#include <QPainter>
#include <QMouseEvent>
#include <QContextMenuEvent>
#include <QApplication>
#include <QDrag>
#include <QMimeData>
#include <QDebug>
#include <QKeyEvent>
#include <QWheelEvent>
#include <cmath>

VideoWidget::VideoWidget(QWidget* parent)
    : QWidget(parent)
    , m_updateTimer(new QTimer(this))
{
    setMinimumSize(80, 60);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setAutoFillBackground(true);
    
    QPalette pal = palette();
    pal.setColor(QPalette::Window, Qt::black);
    setPalette(pal);
    
    connect(m_updateTimer, &QTimer::timeout, this, &VideoWidget::updateDisplay);
    m_updateTimer->start(UPDATE_INTERVAL_MS);
}

VideoWidget::~VideoWidget() {
    removeStreamReceiver();
}

void VideoWidget::setStreamReceiver(StreamReceiver* receiver) {
    removeStreamReceiver();
    
    m_receiver = receiver;
    if (m_receiver) {
        connect(m_receiver.data(), &StreamReceiver::frameReady,
                this, &VideoWidget::onFrameReady, Qt::QueuedConnection);
        connect(m_receiver.data(), &StreamReceiver::statsUpdated,
                this, &VideoWidget::onStatsUpdated, Qt::QueuedConnection);
    }
}

void VideoWidget::removeStreamReceiver() {
    if (m_receiver) {
        disconnect(m_receiver.data(), nullptr, this, nullptr);
    }
    m_receiver = nullptr;
    
    QMutexLocker locker(&m_frameMutex);
    m_currentFrame = QImage();
    m_currentFrameMs = 0;
    m_scaledFrame = QImage();
    m_frameReady = false;
    
    m_currentFps = 0;
    m_avgDecodeTime = 0;
    m_decodeErrors = 0;
    m_framesReceived = 0;
    m_streamWidth = 0;
    m_streamHeight = 0;
    m_resolutionUpdated = false;
    
    update();
}

void VideoWidget::setShowStats(bool show) {
    m_showStats = show;
    
    if (show && m_receiver && !m_resolutionUpdated) {
        m_streamWidth = m_receiver->width();
        m_streamHeight = m_receiver->height();
        m_resolutionUpdated = true;
    }
    
    update();
}

void VideoWidget::onStatsUpdated(const StreamStats& stats) {
    m_currentFps = stats.currentFps;
    m_avgDecodeTime = stats.avgDecodeTimeMs;
    m_decodeErrors = stats.decodeErrors;
    m_framesReceived = stats.framesReceived;
    
    if (!m_resolutionUpdated && m_receiver) {
        m_streamWidth = m_receiver->width();
        m_streamHeight = m_receiver->height();
        if (m_streamWidth > 0 && m_streamHeight > 0) {
            m_resolutionUpdated = true;
        }
    }
    
    if (m_showStats) {
        update();
    }
}

void VideoWidget::setCameraName(const QString& name) {
    m_cameraName = name;
    update();
}

void VideoWidget::setSelected(bool selected) {
    m_selected = selected;
    update();
}

void VideoWidget::setPaused(bool paused) {
    if (m_paused == paused) {
        return;
    }
    m_paused = paused;
    update();
}

void VideoWidget::setStatusText(const QString& text) {
    if (m_statusText == text) {
        return;
    }
    m_statusText = text;
    update();
}

void VideoWidget::setAlertText(const QString& text) {
    if (m_alertText == text) {
        return;
    }
    m_alertText = text;
    update();
}

QRectF VideoWidget::zoomRect() const {
    const double size = 1.0 / m_zoom;
    const double x = qBound(0.0, m_zoomCenter.x() - size / 2, 1.0 - size);
    const double y = qBound(0.0, m_zoomCenter.y() - size / 2, 1.0 - size);
    return QRectF(x, y, size, size);
}

QRectF VideoWidget::pictureRect() {
    QMutexLocker locker(&m_frameMutex);
    if (m_currentFrame.isNull() || size().isEmpty()) {
        return QRectF();
    }
    QSize scaled = m_currentFrame.size();
    scaled.scale(size(), Qt::KeepAspectRatio);
    return QRectF((width() - scaled.width()) / 2.0, (height() - scaled.height()) / 2.0, scaled.width(), scaled.height());
}

void VideoWidget::setZoom(double factor, const QPointF& center) {
    factor = qBound(1.0, factor, MAX_ZOOM);
    if (factor < 1.02) {
        factor = 1.0;
    }
    const double half = 0.5 / factor;
    const QPointF bounded(qBound(half, center.x(), 1.0 - half), qBound(half, center.y(), 1.0 - half));
    if (qFuzzyCompare(factor, m_zoom) && bounded == m_zoomCenter) {
        return;
    }
    m_zoom = factor;
    m_zoomCenter = bounded;
    m_zoomChanged = true;
    updateDisplay();
    update();
}

void VideoWidget::wheelEvent(QWheelEvent* event) {
    const QRectF picture = pictureRect();
    if (picture.isEmpty() || event->angleDelta().y() == 0) {
        QWidget::wheelEvent(event);
        return;
    }
    // 커서 아래의 점이 확대 뒤에도 커서 아래에 있게 한다. 커서가 그림 밖이면 보던 곳의 가운데를 기준으로.
    QPointF relative(0.5, 0.5);
    if (picture.contains(event->position())) {
        relative = QPointF((event->position().x() - picture.left()) / picture.width(),
                           (event->position().y() - picture.top()) / picture.height());
    }
    const QRectF before = zoomRect();
    const QPointF anchor(before.left() + relative.x() * before.width(), before.top() + relative.y() * before.height());
    const double factor = qBound(1.0, m_zoom * std::pow(1.25, event->angleDelta().y() / 120.0), MAX_ZOOM);
    const double size = 1.0 / factor;
    setZoom(factor, QPointF(anchor.x() - relative.x() * size + size / 2, anchor.y() - relative.y() * size + size / 2));
    event->accept();
}

void VideoWidget::setDropHighlight(bool highlight) {
    if (m_dropHighlight == highlight) {
        return;
    }
    m_dropHighlight = highlight;
    update();
}

void VideoWidget::onFrameReady(const VideoFrame& frame) {
    QMutexLocker locker(&m_frameMutex);
    m_currentFrame = frame.image;
    m_currentFrameMs = frame.wallClockMs;
    m_frameReady = true;
}

QImage VideoWidget::currentFrame(qint64* timeMs) {
    QMutexLocker locker(&m_frameMutex);
    if (timeMs) {
        *timeMs = m_currentFrameMs;
    }
    return m_currentFrame;
}

void VideoWidget::displayFrame(const QImage& image) {
    QMutexLocker locker(&m_frameMutex);
    m_currentFrame = image;
    m_currentFrameMs = 0;
    m_frameReady = true;
}

void VideoWidget::updateDisplay() {
    QMutexLocker locker(&m_frameMutex);
    
    if (m_currentFrame.isNull()) {
        return;
    }
    
    QSize targetSize = size();
    if (targetSize.isEmpty()) {
        return;
    }
    
    QSize scaledSize = m_currentFrame.size();
    scaledSize.scale(targetSize, Qt::KeepAspectRatio);
    
    bool sizeChanged = m_scaledFrame.isNull() || 
                       m_scaledFrame.width() != scaledSize.width() ||
                       m_scaledFrame.height() != scaledSize.height();
    
    if (m_frameReady || sizeChanged || m_zoomChanged) {
        if (m_zoom > 1.0) {
            // 원본에서 보이는 부분만 잘라 같은 크기로 늘린다 (잘라 낸 부분은 원본과 종횡비가 같다).
            const QRectF part = zoomRect();
            const QRect source(qRound(part.x() * m_currentFrame.width()), qRound(part.y() * m_currentFrame.height()),
                               qMax(1, qRound(part.width() * m_currentFrame.width())),
                               qMax(1, qRound(part.height() * m_currentFrame.height())));
            m_scaledFrame = m_currentFrame.copy(source).scaled(scaledSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        } else {
            m_scaledFrame = m_currentFrame.scaled(scaledSize,
                                                   Qt::KeepAspectRatio,
                                                   Qt::SmoothTransformation);
        }
        m_zoomChanged = false;
        m_frameReady = false;
        locker.unlock();
        update();
    }
}

void VideoWidget::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    
    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    
    painter.fillRect(rect(), Qt::black);
    
    bool hasFrame = false;
    QImage frameToDraw;
    
    {
        QMutexLocker locker(&m_frameMutex);
        if (!m_scaledFrame.isNull()) {
            frameToDraw = m_scaledFrame;
            hasFrame = true;
        }
    }
    
    if (hasFrame) {
        int x = (width() - frameToDraw.width()) / 2;
        int y = (height() - frameToDraw.height()) / 2;
        painter.drawImage(x, y, frameToDraw);
        if (!m_statusText.isEmpty() && !m_paused) {
            drawStatusBand(painter);   // 멈춘 그림 위에 까닭을 알린다
        }
    } else {
        drawNoSignal(painter);
    }
    
    drawCameraName(painter);
    
    if (m_showStats && m_receiver) {
        drawStats(painter);
    }
    
    if (m_zoom > 1.0 && hasFrame) {
        painter.setFont(QFont("Arial", 10, QFont::Bold));
        const QString label = QString("\u00D7%1").arg(m_zoom, 0, 'f', 1);
        const QRect box(width() - painter.fontMetrics().horizontalAdvance(label) - 17, height() - painter.fontMetrics().height() - 13,
                        painter.fontMetrics().horizontalAdvance(label) + 12, painter.fontMetrics().height() + 8);
        painter.fillRect(box, QColor(0, 0, 0, 150));
        painter.setPen(QColor(255, 220, 120));
        painter.drawText(box, Qt::AlignCenter, label);
    }

    if (!m_alertText.isEmpty()) {
        drawAlert(painter);
    }

    if (m_selected) {
        painter.setPen(QPen(QColor(0, 122, 204), 3));
        painter.drawRect(rect().adjusted(1, 1, -2, -2));
    }

    if (m_dropHighlight) {
        painter.fillRect(rect(), QColor(77, 166, 255, 40));
        painter.setPen(QPen(QColor(77, 166, 255), 3, Qt::DashLine));
        painter.drawRect(rect().adjusted(1, 1, -2, -2));
    }
}

void VideoWidget::drawNoSignal(QPainter& painter) {
    painter.setPen(QColor(60, 60, 60));
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
    
    painter.setPen(QColor(80, 80, 80));
    painter.setFont(QFont("Arial", 12));
    
    QString text = m_cameraName.isEmpty() ? tr("video_widget.no_signal") : m_cameraName;
    if (m_paused) {
        text = tr("video_widget.name_stopped").arg(text);
    }
    
    QRect textRect = painter.fontMetrics().boundingRect(text);
    int x = (width() - textRect.width()) / 2;
    int y = (height() + textRect.height()) / 2;
    
    painter.drawText(x, y, text);

    if (!m_statusText.isEmpty() && !m_paused && !m_cameraName.isEmpty()) {
        painter.setPen(QColor(200, 160, 60));
        painter.setFont(QFont("Arial", 10));
        const QString status = painter.fontMetrics().elidedText(m_statusText, Qt::ElideRight, qMax(40, width() - 16));
        const QRect statusRect = painter.fontMetrics().boundingRect(status);
        painter.drawText((width() - statusRect.width()) / 2, y + statusRect.height() + 6, status);
    }
}

void VideoWidget::drawStatusBand(QPainter& painter) {
    painter.setFont(QFont("Arial", 10));
    const QString status = painter.fontMetrics().elidedText(m_statusText, Qt::ElideRight, qMax(40, width() - 16));
    const int bandHeight = painter.fontMetrics().height() + 12;
    const QRect band(0, (height() - bandHeight) / 2, width(), bandHeight);
    painter.fillRect(band, QColor(0, 0, 0, 170));
    painter.setPen(QColor(255, 200, 80));
    painter.drawText(band, Qt::AlignCenter, status);
}

void VideoWidget::drawAlert(QPainter& painter) {
    painter.setFont(QFont("Arial", 10, QFont::Bold));
    const QString text = painter.fontMetrics().elidedText(m_alertText, Qt::ElideRight, qMax(40, width() - 20));
    const int bandHeight = painter.fontMetrics().height() + 10;
    const QRect band(0, height() - bandHeight, width(), bandHeight);
    painter.fillRect(band, QColor(190, 30, 30, 215));
    painter.setPen(Qt::white);
    painter.drawText(band.adjusted(10, 0, -10, 0), Qt::AlignVCenter | Qt::AlignLeft, text);
    painter.setPen(QPen(QColor(230, 40, 40), 4));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(rect().adjusted(2, 2, -2, -2));
}

void VideoWidget::drawCameraName(QPainter& painter) {
    if (m_cameraName.isEmpty()) {
        return;
    }
    
    painter.setPen(Qt::white);
    painter.setFont(QFont("Arial", 10, QFont::Bold));
    
    QRect textRect = painter.fontMetrics().boundingRect(m_cameraName);
    int padding = 4;
    
    QRect bgRect(5, 5, textRect.width() + padding * 2, textRect.height() + padding * 2);
    painter.fillRect(bgRect, QColor(0, 0, 0, 150));
    
    painter.drawText(bgRect, Qt::AlignCenter, m_cameraName);
}

void VideoWidget::drawStats(QPainter& painter) {
    painter.setFont(QFont("Consolas", 9));
    
    QStringList lines;
    if (m_streamWidth > 0 && m_streamHeight > 0) {
        lines << QString("%1x%2").arg(m_streamWidth).arg(m_streamHeight);
    }
    lines << QString("FPS: %1").arg(m_currentFps, 0, 'f', 1);
    lines << QString("Decode: %1ms").arg(m_avgDecodeTime, 0, 'f', 1);
    lines << QString("Errors: %1").arg(m_decodeErrors);
    
    int lineHeight = painter.fontMetrics().height();
    int padding = 4;
    int maxWidth = 0;
    
    for (const QString& line : lines) {
        maxWidth = qMax(maxWidth, painter.fontMetrics().horizontalAdvance(line));
    }
    
    int boxHeight = lines.size() * lineHeight + padding * 2;
    int boxWidth = maxWidth + padding * 2;
    
    QRect bgRect(width() - boxWidth - 5, 5, boxWidth, boxHeight);
    painter.fillRect(bgRect, QColor(0, 0, 0, 180));
    
    painter.setPen(m_decodeErrors > 0 ? QColor(255, 200, 100) : Qt::green);
    
    int y = bgRect.top() + padding + lineHeight - painter.fontMetrics().descent();
    for (const QString& line : lines) {
        painter.drawText(bgRect.left() + padding, y, line);
        y += lineHeight;
    }
}

void VideoWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        m_pressPos = event->pos();
        m_panLast = event->pos();
        m_panning = false;
        emit clicked(m_cameraId);
    } else if (event->button() == Qt::MiddleButton && m_zoom > 1.0) {
        resetZoom();
    }
    QWidget::mousePressEvent(event);
}

// 카메라가 표시 중인 칸을 왼쪽 버튼으로 끌면 그 카메라를 다른 칸으로 옮길 수 있다.
// 놓는 처리는 VideoGrid 가 한다(카메라 트리에서 끌어온 것과 같은 경로).
void VideoWidget::mouseMoveEvent(QMouseEvent* event) {
    // 확대된 동안에는 끌기가 "보이는 곳 옮기기"다.
    if ((event->buttons() & Qt::LeftButton) && m_zoom > 1.0) {
        const QRectF picture = pictureRect();
        if (!m_panning && (event->pos() - m_pressPos).manhattanLength() < QApplication::startDragDistance()) {
            return;
        }
        m_panning = true;
        if (!picture.isEmpty()) {
            const QPoint delta = event->pos() - m_panLast;
            setZoom(m_zoom, QPointF(m_zoomCenter.x() - delta.x() / picture.width() / m_zoom,
                                    m_zoomCenter.y() - delta.y() / picture.height() / m_zoom));
        }
        m_panLast = event->pos();
        return;
    }
    if (!(event->buttons() & Qt::LeftButton) || m_cameraId.isEmpty()
        || (event->pos() - m_pressPos).manhattanLength() < QApplication::startDragDistance()) {
        QWidget::mouseMoveEvent(event);
        return;
    }

    auto* mime = new QMimeData();
    mime->setData(cameraMimeType(), m_cameraId.toUtf8());

    auto* drag = new QDrag(this);
    drag->setMimeData(mime);

    // 끌고 가는 동안 보이는 작은 화면
    QPixmap preview = grab().scaled(200, 120, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    drag->setPixmap(preview);
    drag->setHotSpot(QPoint(preview.width() / 2, preview.height() / 2));

    drag->exec(Qt::CopyAction);   // 끝날 때까지 여기서 머문다. 그동안 이 위젯이 지워질 수 있으므로 이후 멤버를 건드리지 않는다.
}

void VideoWidget::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        emit doubleClicked(m_cameraId);
    }
    QWidget::mouseDoubleClickEvent(event);
}

void VideoWidget::contextMenuEvent(QContextMenuEvent* event) {
    emit contextMenuRequested(m_cameraId, event->globalPos());
}

void VideoWidget::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    
    {
        QMutexLocker locker(&m_frameMutex);
        m_scaledFrame = QImage();
    }
    
    QMetaObject::invokeMethod(this, &VideoWidget::updateDisplay, Qt::QueuedConnection);
}
