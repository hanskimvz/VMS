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
    
    // 다른 카메라로 바뀌면 확대를 푼다.
    void setCameraId(const QString& id) { if (id != m_cameraId) { m_cameraId = id; resetZoom(); } }
    void setCameraName(const QString& name);
    QString cameraId() const { return m_cameraId; }
    QString cameraName() const { return m_cameraName; }
    
    bool isPlaying() const { return !m_receiver.isNull(); }

    // 지금 보여 주고 있는 그림의 사본 (원래 해상도; 그림이 없으면 null) 과 그 그림의 시각 (UTC ms, 모르면 0). 스냅샷에 쓴다.
    QImage currentFrame(qint64* timeMs = nullptr);
    
    void setSelected(bool selected);
    bool isSelected() const { return m_selected; }

    // 끌어온 카메라를 이 칸에 놓을 수 있음을 표시한다 (점선 테두리).
    void setDropHighlight(bool highlight);
    // 사용자가 재생을 멈춘 칸. 영상 대신 카메라 이름과 "Stopped" 를 보여준다.
    void setPaused(bool paused);
    // 영상이 안 나오는 까닭("접속 중..." 등). 그림이 없으면 이름 아래에, 멈춘 그림이 남아 있으면 그 위에 띠로 보여 준다.
    // 빈 문자열이면 아무것도 그리지 않는다.
    void setStatusText(const QString& text);
    // 이 칸의 카메라에서 방금 일어난 일을 알린다 (AI 이상 상황 등): 빨간 테두리와 아래쪽 띠. 빈 문자열이면 지운다.
    void setAlertText(const QString& text);
    
    // 디지털 확대. 그림 위에서 휠을 굴리면 커서 자리를 중심으로 1~MAX_ZOOM 배로 확대하고, 확대된 동안에는
    // 왼쪽 버튼으로 끌어 보이는 곳을 옮긴다 (이때는 카메라를 다른 칸으로 끌어 옮기지 않는다). 가운데 버튼이나
    // 1배까지 줄이면 풀린다. 원본 해상도에서 잘라 내므로 메인 스트림에서는 실제로 더 자세히 보인다.
    // center 는 보이는 영역의 중심 (그림 전체를 0~1 로 본 좌표). 그림 밖으로 나가지 않게 맞춰진다.
    void setZoom(double factor, const QPointF& center);
    void resetZoom() { setZoom(1.0, QPointF(0.5, 0.5)); }
    double zoom() const { return m_zoom; }
    static constexpr double MAX_ZOOM = 8.0;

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
    void wheelEvent(QWheelEvent* event) override;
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
    void drawStatusBand(QPainter& painter);
    void drawAlert(QPainter& painter);
    // 위젯 안에서 그림이 그려지는 사각형 (종횡비를 지켜 가운데에). 그림이 없으면 빈 사각형.
    QRectF pictureRect();
    // 확대 상태에서 원본 그림의 어느 부분을 보여 주는가 (0~1 좌표).
    QRectF zoomRect() const;
    
    // 리시버는 StreamManager 가 소유하고 언제든 삭제할 수 있다. QPointer 라 삭제되면 자동으로 null 이 된다.
    QPointer<StreamReceiver> m_receiver;

    QString m_cameraId;
    QString m_cameraName;
    
    QImage m_currentFrame;
    qint64 m_currentFrameMs = 0;
    QImage m_scaledFrame;
    QMutex m_frameMutex;
    
    QTimer* m_updateTimer;
    bool m_frameReady = false;
    bool m_selected = false;
    bool m_dropHighlight = false;
    bool m_paused = false;
    QString m_statusText;
    QString m_alertText;
    double m_zoom = 1.0;
    QPointF m_zoomCenter{0.5, 0.5};
    bool m_zoomChanged = false;   // 새 그림이 오지 않아도 다시 잘라 그려야 한다
    bool m_panning = false;
    QPoint m_panLast;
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
