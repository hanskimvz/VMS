#ifndef CAMERA_TREE_H
#define CAMERA_TREE_H

#include <QTreeWidget>
#include <QMap>
#include <QSet>
#include <QTimer>
#include "camera.h"

class CameraEditor;
class RemoteDeviceRegistry;
class StreamManager;

class CameraTree : public QTreeWidget {
    Q_OBJECT
    
public:
    explicit CameraTree(QWidget* parent = nullptr);
    ~CameraTree();
    
    // 목록은 엔진에서 받은 사본(cameras)으로 그린다. 엔진과 끊겨 있으면 마지막으로 받은 목록이 남는다.
    // 삭제는 editor 로 엔진에 요청하고, 엔진이 지웠다고 알려 주면 목록에서 빠진다.
    void setManagers(RemoteDeviceRegistry* cameras, CameraEditor* editor, StreamManager* streams);
    // false 면 컨텍스트 메뉴에서 Edit / Delete 를 뺀다 (관리자가 아닌 사용자).
    void setDeviceEditingAllowed(bool allowed) { m_deviceEditingAllowed = allowed; }
    
public slots:
    void refreshCameras();
    // 이름이나 IP 에 이 글자가 든 카메라만 보인다 (대소문자 구분 없음, 빈 글자 = 전부). 검색 상자가 부른다.
    void setFilter(const QString& text);
    void checkCameraStatus();
    void updateCameraStatus(const QString& cameraId, bool isOnline);
    
signals:
    void cameraSelected(const QString& cameraId);
    void cameraDoubleClicked(const QString& cameraId);
    void cameraContextMenu(const QString& cameraId, const QPoint& pos);
    // 컨텍스트 메뉴의 Start Stream / Edit. 실제 처리는 MainWindow 가 한다(그리드 배치, 대화상자).
    void streamStartRequested(const QString& cameraId);
    void cameraEditRequested(const QString& cameraId);
    // 그룹 줄의 메뉴 "라이브에 표시": 그 그룹(빈 글자 = 기본 그룹)의 카메라들로 라이브 화면을 바꿔 달라.
    void groupLiveRequested(const QString& group);

protected:
    void contextMenuEvent(QContextMenuEvent* event) override;
    QMimeData* mimeData(const QList<QTreeWidgetItem*>& items) const override;

private slots:
    void onItemSelectionChanged();
    void onCameraStatusChanged(const QString& cameraId, CameraStatus status);
    void onItemDoubleClicked(QTreeWidgetItem* item, int column);
    void onDeleteCamera();
    void onEditCamera();
    void onStartStream();
    void onStopStream();
    void onRenameGroup();
    
private:
    void setupUi();
    void addCameraItem(const CameraInfo& camera, QTreeWidgetItem* groupItem);
    QTreeWidgetItem* addGroupItem(const QString& group);
    // 카메라를 다른 그룹으로 옮긴다 (엔진에 수정 요청; 트리는 돌아오는 cameraUpdated 로 다시 그린다).
    void moveToGroup(const QString& cameraId, const QString& group);
    QString askGroupName(const QString& title, const QString& initial);
    QStringList groupNames() const;
    QString getSelectedCameraId() const;
    void applyFilter();
    QIcon createStatusIcon(bool isOnline) const;
    
    bool m_deviceEditingAllowed = true;
    RemoteDeviceRegistry* m_registry = nullptr;
    CameraEditor* m_cameraEditor = nullptr;
    StreamManager* m_streams = nullptr;
    QMap<QString, QTreeWidgetItem*> m_cameraItems;
    QMap<QString, bool> m_cameraStatusCache;
    QString m_filter;
    
    // 그룹 항목: 기본 그룹(이름 "")이 맨 위, 그 아래에 이름순. refreshCameras 가 매번 다시 만든다.
    // 항목의 UserRole 은 비어 있고(카메라가 아니다) GroupRole 에 그룹 이름이 있다.
    static constexpr int GroupRole = Qt::UserRole + 1;
    QList<QTreeWidgetItem*> m_groupItems;
    QSet<QString> m_collapsedGroups;     // 사용자가 접어 둔 그룹 (다시 그려도 접힌 채로)
    QString m_menuGroup;                 // 컨텍스트 메뉴가 열린 그룹
    QTimer* m_statusCheckTimer = nullptr;
};

#endif // CAMERA_TREE_H
