#ifndef RECORD_SCHEDULE_VIEW_H
#define RECORD_SCHEDULE_VIEW_H

#include <QString>
#include <QWidget>

class CameraDirectory;
class CameraEditor;
class QLabel;
class QTableWidget;
class QTableWidgetItem;
class QPushButton;
class ScheduleGrid;

// "녹화 일정" 탭.
//   위: 카메라마다 녹화를 켜고 끄는 표 (CameraInfo::recordEnabled). 체크를 바꾸면 CameraEditor 로 엔진에 요청하고,
//       표는 등록부의 시그널을 따라 다시 그린다 (요청이 실패하면 등록부가 그대로이므로 체크가 되돌아간다).
//   아래: 고른 카메라의 주간 일정 (CameraInfo::recordSchedule, record_schedule.h). 요일 x 시간 격자를 끌어서 칠하고
//       "적용"을 누르면 보낸다. "모든 카메라에 적용"은 같은 일정을 카메라마다 보낸다.
// 시각은 엔진 PC 의 지역 시각이다. TODO: 이벤트 녹화, 한 시간보다 잘게 나눈 일정.
class RecordScheduleView : public QWidget {
    Q_OBJECT

public:
    explicit RecordScheduleView(QWidget* parent = nullptr);

    void setManagers(CameraDirectory* cameras, CameraEditor* editor);
    // 관리자가 아니면 볼 수만 있다.
    void setEditingAllowed(bool allowed);
    // 시험용 (--record-schedule): 첫 카메라를 고르고, 격자에 평일 9~18시를 칠해 둔다 (보내지는 않는다).
    void showSampleForTesting();

private slots:
    void refresh();
    void onItemChanged(QTableWidgetItem* item);
    void onSelectionChanged();
    void onApply(bool allCameras);

private:
    CameraDirectory* m_cameras = nullptr;
    CameraEditor* m_editor = nullptr;
    QTableWidget* m_table = nullptr;
    QLabel* m_summary = nullptr;
    bool m_editingAllowed = true;
    // 주간 일정 편집
    QLabel* m_scheduleTitle = nullptr;
    ScheduleGrid* m_grid = nullptr;
    QPushButton* m_alwaysButton = nullptr;
    QPushButton* m_clearButton = nullptr;
    QPushButton* m_weekdaysButton = nullptr;
    QPushButton* m_revertButton = nullptr;
    QPushButton* m_applyButton = nullptr;
    QPushButton* m_applyAllButton = nullptr;
    QString m_editCameraId;      // 격자에 올라와 있는 카메라
    bool m_dirty = false;        // 격자를 고쳤고 아직 보내지 않았다: 등록부가 바뀌어도 격자를 덮어쓰지 않는다
    QString selectedCameraId() const;
    void loadGrid(const QString& cameraId);
    void updateEditButtons();
    bool m_filling = false;      // refresh() 가 표를 채우는 동안의 itemChanged 는 사용자가 한 것이 아니다
};

#endif // RECORD_SCHEDULE_VIEW_H
