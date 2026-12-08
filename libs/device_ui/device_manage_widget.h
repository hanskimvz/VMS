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

#include "device_discovery.h"
#include "onvif_client.h"

class DeviceRegistry;
struct CameraInfo;

class DeviceManageWidget : public QWidget {
    Q_OBJECT

public:
    explicit DeviceManageWidget(QWidget* parent = nullptr);
    ~DeviceManageWidget();

    void setDeviceRegistry(DeviceRegistry* registry);
    void setOnvifClient(OnvifClient* client);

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
    
    DeviceRegistry* m_registry = nullptr;
    OnvifClient* m_onvifClient = nullptr;
    DeviceDiscovery* m_deviceDiscovery = nullptr;
    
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
    QLabel* m_searchStatusLabel = nullptr;
    
    // Added device section
    QGroupBox* m_addedGroup = nullptr;
    QTableWidget* m_addedTable = nullptr;
    QPushButton* m_deleteBtn = nullptr;
    QPushButton* m_editBtn = nullptr;
};

#endif // DEVICE_MANAGE_WIDGET_H
