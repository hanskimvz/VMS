#include "camera_tree.h"
#include <QMimeData>
#include "video_widget.h"
#include "camera_editor.h"
#include "remote_device_registry.h"
#include "stream_manager.h"
#include "camera.h"

#include <QHeaderView>
#include <QMenu>
#include <QContextMenuEvent>
#include <QMessageBox>
#include <QInputDialog>
#include <QPainter>
#include <QThreadPool>
#include <QRunnable>
#include <QTcpSocket>

CameraTree::CameraTree(QWidget* parent)
    : QTreeWidget(parent)
{
    setupUi();
    
    connect(this, &QTreeWidget::itemSelectionChanged,
            this, &CameraTree::onItemSelectionChanged);
    connect(this, &QTreeWidget::itemDoubleClicked,
            this, &CameraTree::onItemDoubleClicked);
    
    m_statusCheckTimer = new QTimer(this);
    connect(m_statusCheckTimer, &QTimer::timeout, this, &CameraTree::checkCameraStatus);
    m_statusCheckTimer->start(30000);
}

CameraTree::~CameraTree() {
    if (m_statusCheckTimer) {
        m_statusCheckTimer->stop();
    }
}

void CameraTree::setupUi() {
    setHeaderHidden(true);
    setRootIsDecorated(true);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setDragEnabled(true);
    setDragDropMode(QAbstractItemView::DragOnly);
    
    setStyleSheet(
        "QTreeWidget { "
        "   background-color: #252526; "
        "   border: none; "
        "   color: #cccccc; "
        "   font-size: 12px; "
        "} "
        "QTreeWidget::item { "
        "   padding: 4px 2px; "
        "   border: none; "
        "} "
        "QTreeWidget::item:hover { "
        "   background-color: #2a2d2e; "
        "} "
        "QTreeWidget::item:selected { "
        "   background-color: #094771; "
        "   color: white; "
        "} "
        "QTreeWidget::branch:has-children:!has-siblings:closed, "
        "QTreeWidget::branch:closed:has-children:has-siblings { "
        "   border-image: none; "
        "   image: url(none); "
        "} "
        "QTreeWidget::branch:open:has-children:!has-siblings, "
        "QTreeWidget::branch:open:has-children:has-siblings { "
        "   border-image: none; "
        "   image: url(none); "
        "} "
    );
    
    // 접고 편 것을 기억해 두었다가 다시 그릴 때 그대로 둔다.
    connect(this, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem* item) {
        if (m_groupItems.contains(item) && m_filter.isEmpty()) {
            m_collapsedGroups.insert(item->data(0, GroupRole).toString());
        }
    });
    connect(this, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* item) {
        if (m_groupItems.contains(item) && m_filter.isEmpty()) {
            m_collapsedGroups.remove(item->data(0, GroupRole).toString());
        }
    });

    addGroupItem(QString());
    applyFilter();
}

QTreeWidgetItem* CameraTree::addGroupItem(const QString& group) {
    QTreeWidgetItem* item = new QTreeWidgetItem(this);
    item->setData(0, GroupRole, group);
    QFont groupFont = item->font(0);
    groupFont.setBold(true);
    item->setFont(0, groupFont);
    item->setForeground(0, QColor("#e0e0e0"));
    item->setFlags(item->flags() & ~Qt::ItemIsDragEnabled);
    m_groupItems.append(item);
    return item;
}

QStringList CameraTree::groupNames() const {
    QStringList names;
    if (m_registry) {
        const QList<CameraInfo> cameras = m_registry->getAllCameras();
        for (const CameraInfo& camera : cameras) {
            if (!camera.group.isEmpty() && !names.contains(camera.group)) {
                names << camera.group;
            }
        }
    }
    names.sort(Qt::CaseInsensitive);
    return names;
}

void CameraTree::setManagers(RemoteDeviceRegistry* cameras, CameraEditor* editor, StreamManager* streams) {
    m_registry = cameras;
    m_cameraEditor = editor;
    m_streams = streams;
    
    if (m_registry) {
        connect(m_registry, &RemoteDeviceRegistry::cameraStatusChanged,
                this, &CameraTree::onCameraStatusChanged);
        connect(m_registry, &RemoteDeviceRegistry::cameraAdded,
                this, &CameraTree::refreshCameras);
        connect(m_registry, &RemoteDeviceRegistry::cameraRemoved,
                this, &CameraTree::refreshCameras);
        connect(m_registry, &RemoteDeviceRegistry::cameraUpdated,
                this, &CameraTree::refreshCameras);
        // 엔진에 (다시) 붙어 목록을 받은 직후에는 도달 여부도 바로 다시 확인한다.
        connect(m_registry, &RemoteDeviceRegistry::loaded,
                this, &CameraTree::checkCameraStatus);
    }
    
    refreshCameras();
    
    QTimer::singleShot(500, this, &CameraTree::checkCameraStatus);
}

void CameraTree::refreshCameras() {
    // 그룹은 카메라가 가진 이름에서 나온다 (CameraInfo::group). 통째로 다시 만들고 선택만 되살린다.
    const QString selectedId = getSelectedCameraId();
    {
        const QSignalBlocker blocker(this);     // 다시 그리는 동안의 접힘·선택 시그널은 사용자가 한 일이 아니다
        clear();
        m_groupItems.clear();
        m_cameraItems.clear();

        QTreeWidgetItem* defaultItem = addGroupItem(QString());
        QHash<QString, QTreeWidgetItem*> byName;
        const QStringList names = groupNames();
        for (const QString& name : names) {
            byName.insert(name, addGroupItem(name));
        }
        if (m_registry) {
            const QList<CameraInfo> cameras = m_registry->getAllCameras();
            for (const CameraInfo& camera : cameras) {
                addCameraItem(camera, byName.value(camera.group, defaultItem));
            }
        }
        // 없어진 그룹의 접힘 기억은 버린다 (같은 이름의 그룹이 다시 생기면 펴진 채로 시작한다).
        m_collapsedGroups.removeIf([&byName](const QString& name) { return !name.isEmpty() && !byName.contains(name); });
        applyFilter();
        if (QTreeWidgetItem* item = m_cameraItems.value(selectedId)) {
            if (!item->isHidden()) {
                item->setSelected(true);
            }
        }
    }
}

void CameraTree::setFilter(const QString& text) {
    const QString filter = text.trimmed();
    if (filter != m_filter) {
        m_filter = filter;
        applyFilter();
    }
}

// 걸러진 카메라는 숨기기만 한다 (항목은 남는다: 상태 갱신과 선택이 그대로 동작한다).
// 그룹 줄에는 "이름 (대수)" 또는 거르는 동안 "이름 (전체 중 보이는 대수)"가 나온다. 거르는 동안에는 맞는 카메라가
// 없는 그룹을 숨기고 나머지는 편다. 기본 그룹은 카메라가 없고 다른 그룹이 있으면 숨긴다.
void CameraTree::applyFilter() {
    const QSignalBlocker blocker(this);
    for (QTreeWidgetItem* groupItem : std::as_const(m_groupItems)) {
        const QString group = groupItem->data(0, GroupRole).toString();
        const QString title = group.isEmpty() ? tr("camera_tree.default_group") : group;
        // 그룹 이름이 맞으면 그 그룹의 카메라는 모두 보인다.
        const bool groupMatches = !group.isEmpty() && group.contains(m_filter, Qt::CaseInsensitive);
        const int total = groupItem->childCount();
        int shown = 0;
        for (int i = 0; i < total; ++i) {
            QTreeWidgetItem* item = groupItem->child(i);
            bool match = m_filter.isEmpty() || groupMatches || item->text(0).contains(m_filter, Qt::CaseInsensitive);
            if (!match && m_registry) {
                match = m_registry->getCamera(item->data(0, Qt::UserRole).toString()).ip.contains(m_filter, Qt::CaseInsensitive);
            }
            item->setHidden(!match);
            if (match) {
                ++shown;
            } else if (item->isSelected()) {
                item->setSelected(false);
            }
        }
        // 여러 값을 한 번에 넣는 arg: 그룹 이름에 %2 같은 글자가 있어도 다시 바뀌지 않는다.
        if (m_filter.isEmpty()) {
            groupItem->setText(0, tr("camera_tree.group_count").arg(title, QString::number(total)));
            groupItem->setHidden(total == 0 && m_groupItems.size() > 1);
            groupItem->setExpanded(!m_collapsedGroups.contains(group));
        } else {
            groupItem->setText(0, tr("camera_tree.group_filtered").arg(title, QString::number(shown), QString::number(total)));
            groupItem->setHidden(shown == 0 && m_groupItems.size() > 1);
            groupItem->setExpanded(true);
        }
    }
}

QIcon CameraTree::createStatusIcon(bool isOnline) const {
    int size = 12;
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    
    QColor color = isOnline ? QColor(0, 200, 83) : QColor(244, 67, 54);
    
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawEllipse(1, 1, size - 2, size - 2);
    
    if (isOnline) {
        QColor highlight(150, 255, 180, 100);
        painter.setBrush(highlight);
        painter.drawEllipse(3, 2, 4, 4);
    }
    
    return QIcon(pixmap);
}

void CameraTree::addCameraItem(const CameraInfo& camera, QTreeWidgetItem* groupItem) {
    QTreeWidgetItem* item = new QTreeWidgetItem();
    item->setText(0, camera.name);
    item->setData(0, Qt::UserRole, camera.id);
    item->setToolTip(0, QString("%1\nIP: %2\nStatus: %3")
        .arg(camera.name)
        .arg(camera.ip)
        .arg(camera.status == CameraStatus::Online ? tr("common.online") :
             camera.status == CameraStatus::Offline ? tr("common.offline") : tr("common.checking")));
    
    // 아이콘은 "도달 가능"(30초 TCP 핑) 여부다. 스트리밍 여부(CameraStatus)와는 별개이므로
    // 이미 핑으로 알아낸 값이 있으면 그것을 유지한다.
    bool isOnline = m_cameraStatusCache.value(camera.id, camera.status == CameraStatus::Online);
    m_cameraStatusCache[camera.id] = isOnline;
    item->setIcon(0, createStatusIcon(isOnline));
    
    groupItem->addChild(item);
    m_cameraItems.insert(camera.id, item);
}

class CameraStatusChecker : public QRunnable {
public:
    CameraStatusChecker(CameraTree* tree, const QString& cameraId, const QString& ip, int port)
        : m_tree(tree), m_cameraId(cameraId), m_ip(ip), m_port(port) {}
    
    void run() override {
        bool isOnline = false;
        
        QTcpSocket socket;
        socket.connectToHost(m_ip, m_port);
        isOnline = socket.waitForConnected(2000);
        socket.close();
        
        QMetaObject::invokeMethod(m_tree, [tree = m_tree, cameraId = m_cameraId, isOnline]() {
            tree->updateCameraStatus(cameraId, isOnline);
        }, Qt::QueuedConnection);
    }
    
private:
    CameraTree* m_tree;
    QString m_cameraId;
    QString m_ip;
    int m_port;
};

void CameraTree::checkCameraStatus() {
    if (!m_registry) {
        return;
    }
    
    QList<CameraInfo> cameras = m_registry->getAllCameras();
    
    for (const CameraInfo& camera : cameras) {
        CameraStatusChecker* checker = new CameraStatusChecker(this, camera.id, camera.ip, camera.port);
        QThreadPool::globalInstance()->start(checker);
    }
}

void CameraTree::updateCameraStatus(const QString& cameraId, bool isOnline) {
    if (!m_cameraItems.contains(cameraId)) {
        return;
    }
    
    if (m_cameraStatusCache.contains(cameraId) && m_cameraStatusCache[cameraId] == isOnline) {
        return;
    }
    
    m_cameraStatusCache[cameraId] = isOnline;
    
    QTreeWidgetItem* item = m_cameraItems[cameraId];
    item->setIcon(0, createStatusIcon(isOnline));
    
    if (m_registry) {
        CameraInfo camera = m_registry->getCamera(cameraId);
        item->setToolTip(0, QString("%1\nIP: %2\nStatus: %3")
            .arg(camera.name)
            .arg(camera.ip)
            .arg(isOnline ? tr("common.online") : tr("common.offline")));
    }
}

void CameraTree::onItemSelectionChanged() {
    QString cameraId = getSelectedCameraId();
    if (!cameraId.isEmpty()) {
        emit cameraSelected(cameraId);
    }
}

void CameraTree::onItemDoubleClicked(QTreeWidgetItem* item, int column) {
    Q_UNUSED(column);
    
    QString cameraId = item->data(0, Qt::UserRole).toString();
    if (!cameraId.isEmpty()) {
        emit cameraDoubleClicked(cameraId);
    }
}

void CameraTree::contextMenuEvent(QContextMenuEvent* event) {
    QTreeWidgetItem* item = itemAt(event->pos());
    
    if (!item) {
        return;
    }
    
    QMenu menu(this);
    menu.setStyleSheet(
        "QMenu { background-color: #2d2d30; border: 1px solid #3f3f46; color: #cccccc; } "
        "QMenu::item:selected { background-color: #094771; } "
        "QMenu::separator { background-color: #3f3f46; height: 1px; margin: 4px 10px; }"
    );

    QString cameraId = item->data(0, Qt::UserRole).toString();
    if (cameraId.isEmpty()) {
        // 그룹 줄: 라이브에 표시, 이름 바꾸기 (기본 그룹은 이름이 없어 바꿀 수 없다).
        if (!m_groupItems.contains(item)) {
            return;
        }
        m_menuGroup = item->data(0, GroupRole).toString();
        const QString group = m_menuGroup;
        QAction* liveAction = menu.addAction(tr("camera_tree.show_group_live"), this, [this, group]() { emit groupLiveRequested(group); });
        liveAction->setEnabled(item->childCount() > 0);
        if (!m_menuGroup.isEmpty() && m_deviceEditingAllowed) {
            menu.addSeparator();
            menu.addAction(tr("camera_tree.rename_group"), this, &CameraTree::onRenameGroup);
        }
        menu.exec(event->globalPos());
        return;
    }
    
    // 메뉴는 실제 스트리밍 여부로 결정한다. 핑 결과(도달 가능)와 혼동하면
    // 재생 중이 아닌 카메라에 "Stop Stream" 이 뜬다.
    bool isStreaming = m_streams && m_streams->getStreamReceiver(cameraId) != nullptr;

    if (isStreaming) {
        menu.addAction(tr("camera_tree.stop_stream"), this, &CameraTree::onStopStream);
    } else {
        menu.addAction(tr("camera_tree.start_stream"), this, &CameraTree::onStartStream);
    }
    
    if (m_deviceEditingAllowed) {
        menu.addSeparator();
        // 그룹 옮기기: 기본, 있는 그룹들(지금 그룹에 체크), 새 그룹.
        const QString current = m_registry ? m_registry->getCamera(cameraId).group : QString();
        QMenu* groupMenu = menu.addMenu(tr("camera_tree.move_to_group"));
        QStringList targets = groupNames();
        targets.prepend(QString());
        for (const QString& group : std::as_const(targets)) {
            // 메뉴 글자의 & 는 단축키 표시로 읽힌다.
            QAction* action = groupMenu->addAction(group.isEmpty() ? tr("camera_tree.default_group")
                                                                   : QString(group).replace("&", "&&"));
            action->setCheckable(true);
            action->setChecked(group == current);
            connect(action, &QAction::triggered, this, [this, cameraId, group]() { moveToGroup(cameraId, group); });
        }
        groupMenu->addSeparator();
        groupMenu->addAction(tr("camera_tree.new_group"), this, [this, cameraId]() {
            const QString name = askGroupName(tr("camera_tree.new_group_title"), QString());
            if (!name.isEmpty()) {
                moveToGroup(cameraId, name);
            }
        });
        menu.addAction(tr("common.edit"), this, &CameraTree::onEditCamera);
        menu.addAction(tr("common.delete"), this, &CameraTree::onDeleteCamera);
    }
    
    menu.exec(event->globalPos());
}

// 카메라 항목을 끌면 그 id 를 실어 보낸다. 그룹 항목은 id 가 없으므로 받는 쪽이 거절한다.
QMimeData* CameraTree::mimeData(const QList<QTreeWidgetItem*>& items) const {
    QMimeData* data = QTreeWidget::mimeData(items);
    for (const QTreeWidgetItem* item : items) {
        const QString cameraId = item->data(0, Qt::UserRole).toString();
        if (!cameraId.isEmpty()) {
            if (!data) {
                data = new QMimeData();
            }
            data->setData(VideoWidget::cameraMimeType(), cameraId.toUtf8());
            break;
        }
    }
    return data;
}

QString CameraTree::getSelectedCameraId() const {
    QList<QTreeWidgetItem*> selected = selectedItems();
    if (selected.isEmpty()) {
        return QString();
    }
    
    return selected.first()->data(0, Qt::UserRole).toString();
}

void CameraTree::onStartStream() {
    QString cameraId = getSelectedCameraId();
    if (!cameraId.isEmpty()) {
        // StreamManager 를 직접 부르면 그리드에 배치되지 않아 화면 없이 디코드만 한다.
        emit streamStartRequested(cameraId);
    }
}

void CameraTree::onCameraStatusChanged(const QString& cameraId, CameraStatus status) {
    // 스트림이 열렸다는 것은 도달 가능하다는 뜻이므로 핑을 기다리지 않고 바로 반영한다.
    // 스트림이 닫힌 것은 도달 불가를 뜻하지 않으므로 그대로 둔다.
    if (status == CameraStatus::Online) {
        updateCameraStatus(cameraId, true);
    }
}

void CameraTree::onStopStream() {
    QString cameraId = getSelectedCameraId();
    if (!cameraId.isEmpty() && m_streams) {
        m_streams->stopStream(cameraId);
    }
}

QString CameraTree::askGroupName(const QString& title, const QString& initial) {
    QInputDialog dialog(this);
    dialog.setWindowTitle(title);
    dialog.setLabelText(tr("camera_tree.group_name_prompt"));
    dialog.setTextValue(initial);
    if (dialog.exec() != QDialog::Accepted) {
        return QString();
    }
    return dialog.textValue().simplified().left(CameraInfo::kMaxGroupLength);
}

void CameraTree::moveToGroup(const QString& cameraId, const QString& group) {
    if (!m_registry || !m_cameraEditor || !m_registry->contains(cameraId)) {
        return;
    }
    CameraInfo camera = m_registry->getCamera(cameraId);
    if (camera.group == group) {
        return;
    }
    qInfo() << "Camera tree: moving" << camera.name << "from group" << camera.group << "to" << group;
    camera.group = group;
    m_cameraEditor->updateCamera(camera);     // 비밀번호는 비어 있다: 엔진은 저장된 것을 그대로 둔다
}

// 그룹은 카메라가 가진 이름일 뿐이므로, 이름을 바꾸는 것은 그 그룹의 카메라를 하나씩 고치는 것이다.
// 이미 있는 이름으로 바꾸면 두 그룹이 합쳐진다.
void CameraTree::onRenameGroup() {
    const QString from = m_menuGroup;
    if (from.isEmpty() || !m_registry) {
        return;
    }
    const QString to = askGroupName(tr("camera_tree.rename_group"), from);
    if (to.isEmpty() || to == from) {
        return;
    }
    if (m_collapsedGroups.remove(from)) {
        m_collapsedGroups.insert(to);
    }
    const QList<CameraInfo> cameras = m_registry->getAllCameras();
    for (const CameraInfo& camera : cameras) {
        if (camera.group == from) {
            moveToGroup(camera.id, to);
        }
    }
}

void CameraTree::onEditCamera() {
    QString cameraId = getSelectedCameraId();
    if (!cameraId.isEmpty()) {
        emit cameraEditRequested(cameraId);
    }
}

void CameraTree::onDeleteCamera() {
    QString cameraId = getSelectedCameraId();
    if (cameraId.isEmpty() || !m_registry) {
        return;
    }
    
    CameraInfo camera = m_registry->getCamera(cameraId);
    
    QMessageBox::StandardButton reply = QMessageBox::question(
        this, tr("camera_tree.delete_camera"),
        tr("camera_tree.confirm_delete_camera").arg(camera.name),
        QMessageBox::Yes | QMessageBox::No
    );
    
    if (reply == QMessageBox::Yes && m_cameraEditor) {
        m_cameraEditor->removeCamera(cameraId);
    }
}
