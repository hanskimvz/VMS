#ifndef VIDEO_GRID_H
#define VIDEO_GRID_H

#include <QWidget>
#include <QGridLayout>
#include <QVector>
#include <QMap>
#include <QPointer>
#include <QStringList>
#include <QTimer>

class QLabel;
class QPushButton;
class VideoWidget;
class StreamReceiver;

// 채널 칸 하나에 배정된 카메라.
struct StreamInfo {
    QString cameraId;
    QString name;
    QPointer<StreamReceiver> receiver;   // StreamManager 소유. 보이지 않는 페이지의 카메라는 null (스트림을 멈춰 둔다)
    QString statusText;                  // 영상이 안 나오는 까닭 (접속 중 등). 비어 있으면 표시하지 않는다
    QString alertText;                   // 방금 일어난 일 (AI 이상 상황). alertUntilMs 까지 칸에 빨갛게 표시한다
    qint64 alertUntilMs = 0;
    bool paused = false;                 // 사용자가 팝업 메뉴에서 정지시켰다. 배정은 남고 스트림만 끈다
    int slotIndex = -1;                  // 채널 칸 번호(0 부터). 화면의 칸 번호가 아니라 전체 페이지를 통튼 번호다
};

// 라이브 화면. 채널 칸은 MAX_CHANNELS 개가 있고, 레이아웃(1/4/8/9/16)은 그중 한 페이지를 보여준다.
//   채널 칸 번호 = 페이지 번호 × 칸 수 + 화면의 칸 번호
// 카메라는 채널 칸에 "배정"되고, 그 칸이 보이는 동안만 리시버가 붙는다. 스트림을 켜고 끄는 일은
// MainWindow 가 visibleSlotsChanged 를 받아 한다. 이 클래스는 StreamManager 를 모른다.
class VideoGrid : public QWidget {
    Q_OBJECT

public:
    static constexpr int MAX_CHANNELS = 16;

    explicit VideoGrid(QWidget* parent = nullptr);
    ~VideoGrid();

    void setLayout(int cellCount);
    int layout() const { return m_cellCount; }

    // 카메라를 채널 칸에 배정하고 그 칸 번호를 돌려준다.
    //   slot 이 유효하면 그 칸. 이미 다른 칸에 있던 카메라면 옮기고, 그 칸에 다른 카메라가 있으면 자리를 맞바꾼다.
    //   slot 이 -1 이면 현재 페이지의 첫 빈 칸, 없으면 전체에서 첫 빈 칸. 빈 칸이 없으면 -1 을 돌려준다.
    int assignCamera(const QString& cameraId, const QString& name, int slot = -1);
    // 배정된 카메라의 리시버를 바꾼다(null 이면 뗀다). 그 칸이 보이는 중이면 화면에도 반영한다.
    void setReceiver(const QString& cameraId, StreamReceiver* receiver);
    // 정지/재생 표시. 실제로 스트림을 끄고 켜는 일은 MainWindow::syncLiveStreams 가 한다.
    void setPaused(const QString& cameraId, bool paused);
    // 그 카메라의 칸에 상태 글을 보여 준다 ("접속 중..." 등, 빈 문자열이면 지운다). 보이지 않는 페이지면 기억만 한다.
    void setStatusText(const QString& cameraId, const QString& text);
    // 그 카메라의 칸에 seconds 초 동안 빨간 테두리와 글을 보여 준다 (AI 이상 상황 알림). 배정되지 않은 카메라면 false.
    // 보이지 않는 페이지의 카메라면 기억해 두었다가 그 페이지가 보일 때 남은 시간만큼 보여 준다.
    bool setAlert(const QString& cameraId, const QString& text, int seconds);
    bool isPaused(const QString& cameraId) const { return m_streams.value(cameraId).paused; }
    // 그 카메라의 칸에 지금 나와 있는 그림 (보이지 않는 페이지이거나 그림이 없으면 null) 과 그 시각 (UTC ms, 모르면 0).
    QImage currentFrame(const QString& cameraId, qint64* timeMs = nullptr) const;
    void removeStream(const QString& cameraId);
    void removeAllStreams();

    QString cameraIdAt(int slot) const;
    // 채널 칸마다 배정된 카메라 id (빈 칸은 빈 글자). 길이는 MAX_CHANNELS 이상이다. 배치를 저장할 때 쓴다.
    QStringList slotCameras() const;
    bool hasStream(const QString& cameraId) const { return m_streams.contains(cameraId); }
    // 그 카메라가 배정된 채널 칸 번호. 배정되지 않았으면 -1.
    int slotOf(const QString& cameraId) const { return m_streams.value(cameraId).slotIndex; }
    // 현재 페이지에 보이는 칸에 배정된 카메라들
    QStringList visibleCameras() const;
    bool isCameraVisible(const QString& cameraId) const;

    // 클릭해서 선택한 채널 칸. 없으면 -1. 빈 칸도 선택된다.
    int selectedSlot() const { return m_selectedSlot; }

    int page() const { return m_page; }
    int pageCount() const;
    void setPage(int page);
    // 지금 페이지의 다음부터 돌아가며 찾은, 카메라가 배정된 첫 페이지. 다른 페이지에 카메라가 없으면 -1 (순환 보기용).
    int nextOccupiedPage() const;
    // 그 채널 칸이 들어 있는 페이지로 넘긴다.
    void showSlot(int slot);

    bool isMaximized() const { return m_isMaximized; }
    void toggleMaximize(int widgetIndex);
    void toggleStats();
    // 시험용 (--live-zoom): 보이는 칸마다 그 칸의 (x, y) 자리(0~1)에서 휠을 steps 칸 굴린 것처럼 한다.
    void wheelForTesting(int steps, const QPointF& at);

signals:
    void widgetClicked(int slot, const QString& cameraId);
    void widgetDoubleClicked(int slot, const QString& cameraId);
    void contextMenuRequested(int slot, const QString& cameraId, const QPoint& pos);
    void layoutChanged(int cellCount);
    // 카메라 트리나 다른 칸에서 끌어온 카메라를 slot 번 채널 칸에 놓았다. 스트림 시작은 MainWindow 가 한다.
    void cameraDropped(const QString& cameraId, int slot);
    // 페이지가 넘어가 보이는 칸이 달라졌다. 받는 쪽이 보이는 카메라의 스트림을 켜고 나머지를 끈다.
    void visibleSlotsChanged();

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private slots:
    void onWidgetClicked(const QString& cameraId);
    void onWidgetDoubleClicked(const QString& cameraId);
    void onContextMenuRequested(const QString& cameraId, const QPoint& pos);
    void updateOverlays();
    void onDragFlipTimeout();
    void expireAlerts();

private:
    void initLayout(int cellCount);
    void createWidgets(int count);
    void arrangeWidgets();
    void arrangeWidgetsMaximized(int focusIndex);
    void refreshWidgets();
    void setupOverlays();
    void positionOverlays();

    int pageBase() const { return m_page * m_cellCount; }
    int totalSlots() const { return pageCount() * m_cellCount; }
    int widgetIndexAt(const QPoint& pos) const;
    // 가장자리 화살표 영역이면 -1(이전) / +1(다음), 아니면 0. 그 방향에 페이지가 없어도 0.
    int edgeDirectionAt(const QPoint& pos) const;
    void setDropTarget(int widgetIndex);

    QGridLayout* m_gridLayout;
    QVector<VideoWidget*> m_widgets;      // 화면의 칸. m_widgets[i] 는 채널 칸 pageBase()+i 를 보여준다
    QMap<QString, StreamInfo> m_streams;  // 카메라 id → 배정

    int m_cellCount = 4;
    int m_page = 0;
    int m_selectedSlot = -1;
    int m_dropTargetIndex = -1;

    bool m_isMaximized = false;
    int m_previousLayout = 4;
    int m_maximizedWidgetIndex = -1;
    bool m_showStats = false;

    // 페이지 넘김 오버레이. 마우스가 좌우 가장자리에 가면 나타난다.
    QPushButton* m_prevButton = nullptr;
    QPushButton* m_nextButton = nullptr;
    QLabel* m_pageLabel = nullptr;
    QTimer m_hoverTimer;        // 커서 위치를 주기적으로 본다. 영상 칸들이 마우스 이벤트를 가져가므로 폴링이 가장 단순하다
    QTimer m_alertTimer;        // 알림 표시가 있는 동안 1초마다 돌며 시간이 지난 것을 지운다
    QTimer m_dragFlipTimer;     // 끌고 있는 채 가장자리에 머물면 페이지를 넘긴다
    int m_dragFlipDirection = 0;
};

#endif // VIDEO_GRID_H
