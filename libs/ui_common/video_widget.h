#ifndef VIDEO_WIDGET_H
#define VIDEO_WIDGET_H

#include <QWidget>
#include <QImage>
#include <QMutex>
#include <QLabel>
#include <QTimer>
#include <QPointer>

#include "stream_receiver.h"

class VideoWidget : public QWidget {
    Q_OBJECT
    
public:
    explicit VideoWidget(QWidget* parent = nullptr);
    ~VideoWidget();
    
    void setStreamReceiver(StreamReceiver* receiver);
    void removeStreamReceiver();
    
    void setCameraId(const QString& id) { m_cameraId = id; }
    void setCameraName(const QString& name);
    QString cameraId() const { return m_cameraId; }
    QString cameraName() const { return m_cameraName; }
    
    bool isPlaying() const { return !m_receiver.isNull(); }
    
    void setSelected(bool selected);
    bool isSelected() const { return m_selected; }

    // 끌어온 카메라를 이 칸에 놓을 수 있음을 표시한다 (점선 테두리).
    void setDropHighlight(bool highlight);
    // 사용자가 재생을 멈춘 칸. 영상 대신 카메라 이름과 "Stopped" 를 보여준다.
    void setPaused(bool paused);
    
    void setShowStats(bool show);
    bool showStats() const { return m_showStats; }

    // 카메라를 끌어 옮길 때 id 를 싣는 MIME 형식. 카메라 트리와 영상 칸이 같은 형식을 쓰므로
    // 받는 쪽(VideoGrid)은 어디서 끌어왔는지 구분할 필요가 없다.
    static QString cameraMimeType() { return QStringLiteral("application/x-vms-camera-id"); }
    
signals:
    void clicked(const QString& cameraId);
    void doubleClicked(const QString& cameraId);
    void contextMenuRequested(const QString& cameraId, const QPoint& pos);
    
public slots:
    void displayFrame(const QImage& image);
    
protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    
private slots:
    void onFrameReady(const VideoFrame& frame);
    void onStatsUpdated(const StreamStats& stats);
    void updateDisplay();
    
private:
    void drawNoSignal(QPainter& painter);
    void drawCameraName(QPainter& painter);
    void drawStats(QPainter& painter);
    
    // 리시버는 StreamManager 가 소유하고 언제든 삭제할 수 있다. QPointer 라 삭제되면 자동으로 null 이 된다.
    QPointer<StreamReceiver> m_receiver;

    QString m_cameraId;
    QString m_cameraName;
    
    QImage m_currentFrame;
    QImage m_scaledFrame;
    QMutex m_frameMutex;
    
    QTimer* m_updateTimer;
    bool m_frameReady = false;
    bool m_selected = false;
    bool m_dropHighlight = false;
    bool m_paused = false;
    QPoint m_pressPos;   // 왼쪽 버튼을 누른 위치. 여기서 일정 거리 이상 끌면 드래그를 시작한다
    bool m_showStats = false;
    
    double m_currentFps = 0;
    double m_avgDecodeTime = 0;
    int64_t m_decodeErrors = 0;
    int64_t m_framesReceived = 0;
    
    int m_streamWidth = 0;
    int m_streamHeight = 0;
    bool m_resolutionUpdated = false;
    
    static const int UPDATE_INTERVAL_MS = 33;
};

#endif // VIDEO_WIDGET_H
