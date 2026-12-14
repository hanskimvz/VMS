#ifndef DEVICE_MANAGE_WIDGET_H
#define DEVICE_MANAGE_WIDGET_H

#include <QWidget>
#include <QTableWidget>
#include <QPushButton>
#include <QGroupBox>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QCheckBox>
#include <QMessageBox>
#include <QInputDialog>
#include <QSet>
#include <QList>
#include <QComboBox>
#include <QLabel>
#include <QHostAddress>

#include "discovery_gateway.h"
#include "onvif_gateway.h"

class CameraDirectory;
class CameraEditor;
struct CameraInfo;

class DeviceManageWidget : public QWidget {
    Q_OBJECT

public:
    explicit DeviceManageWidget(QWidget* parent = nullptr);
    ~DeviceManageWidget();

    // 이 화면은 DB 도 카메라도 직접 건드리지 않는다. 아래 네 가지를 모두 받아야 동작한다
    // (VMS.exe 와 device_manager.exe 둘 다 엔진용 구현을 준다).
    //
    // "Added Device" 표, "이미 추가됨" 판정, 수정 대화상자에 쓸 목록 (RemoteDeviceRegistry).
    // 목록에는 저장된 비밀번호가 없다. 수정 대화상자는 비밀번호 칸을 비워 두면 엔진에 저장된 계정을 쓴다.
    void setCameraDirectory(CameraDirectory* directory);
    void setOnvifClient(OnvifGateway* client);
    // mDNS/SSDP 검색을 맡길 곳 (RemoteDeviceDiscovery: 엔진 PC 의 네트워크에서 찾는다).
    void setDiscoveryGateway(DiscoveryGateway* discovery);
    // 카메라 추가·수정·삭제를 보낼 곳 (EngineCameraEditor). 표는 목록이 바뀌었다고 알릴 때 따라간다.
    void setCameraEditor(CameraEditor* editor) { m_cameraEditor = editor; }

public slots:
    void refreshAddedDevices();

protected:
    void showEvent(QShowEvent* event) override;

private slots:
    void onStartSearch();
    void onAddDevice();
    void onModifyIP();
    void onManualAdd();
    
    void onDeleteDevice();
    void onEditDevice();
    
    void onOnvifDeviceDiscovered(const OnvifDevice& device);
    void onOnvifDiscoveryFinished();
    void onOtherDeviceDiscovered(const DiscoveredDevice& device);
    void onOtherDiscoveryFinished();
    void onInterfacesListed(const QList<DiscoveryInterface>& interfaces);
    void onSearchedDeviceDoubleClicked(int row, int column);
    void onAddedDeviceDoubleClicked(int row, int column);

private:
    void setupUi();
    void setupSearchedDeviceGroup();
    void setupAddedDeviceGroup();
    void applyTableStyle(QTableWidget* table);
    void addDeviceToSearchedTable(const OnvifDevice& device);
    void addDiscoveredDeviceToTable(const DiscoveredDevice& device);
    void updateAddedDeviceTable();
    
    void flushPendingDevices();
    bool isDeviceAlreadyAdded(const QString& ip) const;
    void refreshSearchedRowStates();
    // 이미 추가된 장치의 행이면 안내를 띄우고 true 를 돌려준다.
    bool rejectIfAlreadyAdded(int row);
    void updateSearchedGroupTitle();
    void updateAddedGroupTitle();
    void refreshInterfaceList();
    QList<QHostAddress> selectedLocalAddresses() const;   // 비어 있으면 모든 인터페이스
    
    void addCamera(const CameraInfo& info);
    void updateCamera(const CameraInfo& info);
    void removeCamera(const QString& id);

    CameraDirectory* m_directory = nullptr;   // 표와 수정 대화상자의 출처 (엔진의 목록)
    CameraEditor* m_cameraEditor = nullptr;
    OnvifGateway* m_onvifClient = nullptr;
    DiscoveryGateway* m_deviceDiscovery = nullptr;
    
    // Discovery state
    QSet<QString> m_onvifDiscoveredIPs;
    QList<DiscoveredDevice> m_pendingUpnpDevices;
    QList<DiscoveredDevice> m_pendingMdnsDevices;
    bool m_onvifDiscoveryFinished = false;
    bool m_otherDiscoveryFinished = false;
    
    // Searched device section
    QGroupBox* m_searchedGroup = nullptr;
    QTableWidget* m_searchedTable = nullptr;
    QPushButton* m_startSearchBtn = nullptr;
    QPushButton* m_addDeviceBtn = nullptr;
    QPushButton* m_modifyIPBtn = nullptr;
    QPushButton* m_manualAddBtn = nullptr;
    QComboBox* m_interfaceCombo = nullptr;       // 프로브를 보낼 NIC 선택 (기본: 전체)
    QList<DiscoveryInterface> m_interfaces;      // 검색을 하는 쪽(이 PC 또는 엔진 PC)의 인터페이스
    QLabel* m_searchStatusLabel = nullptr;
    
    // Added device section
    QGroupBox* m_addedGroup = nullptr;
    QTableWidget* m_addedTable = nullptr;
    QPushButton* m_deleteBtn = nullptr;
    QPushButton* m_editBtn = nullptr;
};

#endif // DEVICE_MANAGE_WIDGET_H
