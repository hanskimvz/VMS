#include "network_settings_dialog.h"
#include "onvif_gateway.h"
#include <QTimer>

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QTime>
#include <QRegularExpression>
#include <QRegularExpressionValidator>

NetworkSettingsDialog::NetworkSettingsDialog(OnvifGateway* onvifClient, QWidget* parent)
    : QDialog(parent)
    , m_onvifClient(onvifClient)
{
    setWindowTitle(tr("network_settings_dialog.network_settings"));
    setMinimumSize(500, 450);
    
    setupUi();
    setupConnections();
}

void NetworkSettingsDialog::setupUi() {
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(15);
    
    // Device Info
    QGroupBox* deviceGroup = new QGroupBox(tr("network_settings_dialog.device_information"), this);
    QFormLayout* deviceLayout = new QFormLayout(deviceGroup);
    
    m_deviceIpLabel = new QLabel("-", deviceGroup);
    m_deviceIpLabel->setStyleSheet("font-weight: bold;");
    deviceLayout->addRow(tr("network_settings_dialog.current_ip_label"), m_deviceIpLabel);
    
    m_macAddressLabel = new QLabel("-", deviceGroup);
    deviceLayout->addRow(tr("network_settings_dialog.mac_address_label"), m_macAddressLabel);
    
    QHBoxLayout* ifaceLayout = new QHBoxLayout();
    m_interfaceCombo = new QComboBox(deviceGroup);
    m_interfaceCombo->setMinimumWidth(200);
    ifaceLayout->addWidget(m_interfaceCombo);
    
    m_refreshBtn = new QPushButton(tr("common.refresh"), deviceGroup);
    m_refreshBtn->setMaximumWidth(80);
    ifaceLayout->addWidget(m_refreshBtn);
    ifaceLayout->addStretch();
    deviceLayout->addRow(tr("common.interface_label"), ifaceLayout);
    
    mainLayout->addWidget(deviceGroup);
    
    // Network Settings
    QGroupBox* networkGroup = new QGroupBox(tr("network_settings_dialog.ipv4_settings"), this);
    QVBoxLayout* networkLayout = new QVBoxLayout(networkGroup);
    
    m_dhcpCheck = new QCheckBox(tr("network_settings_dialog.use_dhcp"), networkGroup);
    networkLayout->addWidget(m_dhcpCheck);
    
    QFormLayout* ipLayout = new QFormLayout();
    ipLayout->setContentsMargins(20, 10, 0, 0);
    
    // IP Address with validation
    m_ipEdit = new QLineEdit(networkGroup);
    m_ipEdit->setPlaceholderText("192.168.1.100");
    QRegularExpression ipRegex("^(?:(?:25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)\\.){3}(?:25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)$");
    m_ipEdit->setValidator(new QRegularExpressionValidator(ipRegex, this));
    ipLayout->addRow(tr("common.ip_address_label"), m_ipEdit);
    
    // Subnet mask
    m_subnetCombo = new QComboBox(networkGroup);
    m_subnetCombo->addItem("255.255.255.0 (/24)", 24);
    m_subnetCombo->addItem("255.255.255.128 (/25)", 25);
    m_subnetCombo->addItem("255.255.255.192 (/26)", 26);
    m_subnetCombo->addItem("255.255.254.0 (/23)", 23);
    m_subnetCombo->addItem("255.255.252.0 (/22)", 22);
    m_subnetCombo->addItem("255.255.248.0 (/21)", 21);
    m_subnetCombo->addItem("255.255.240.0 (/20)", 20);
    m_subnetCombo->addItem("255.255.0.0 (/16)", 16);
    m_subnetCombo->setCurrentIndex(0);
    ipLayout->addRow(tr("network_settings_dialog.subnet_mask_label"), m_subnetCombo);
    
    // Gateway
    m_gatewayEdit = new QLineEdit(networkGroup);
    m_gatewayEdit->setPlaceholderText("192.168.1.1");
    m_gatewayEdit->setValidator(new QRegularExpressionValidator(ipRegex, this));
    ipLayout->addRow(tr("network_settings_dialog.gateway_label"), m_gatewayEdit);
    
    networkLayout->addLayout(ipLayout);
    mainLayout->addWidget(networkGroup);
    
    // Progress and Log
    m_progressBar = new QProgressBar(this);
    m_progressBar->setRange(0, 0);
    m_progressBar->setVisible(false);
    mainLayout->addWidget(m_progressBar);
    
    QGroupBox* logGroup = new QGroupBox(tr("network_settings_dialog.log"), this);
    QVBoxLayout* logLayout = new QVBoxLayout(logGroup);
    m_logEdit = new QTextEdit(logGroup);
    m_logEdit->setReadOnly(true);
    m_logEdit->setMaximumHeight(100);
    m_logEdit->setStyleSheet("QTextEdit { background: #1e1e1e; color: #aaa; font-family: monospace; font-size: 10px; }");
    logLayout->addWidget(m_logEdit);
    mainLayout->addWidget(logGroup);
    
    // Warning
    QLabel* warningLabel = new QLabel(
        tr("network_settings_dialog.connection_loss_warning"), this);
    warningLabel->setWordWrap(true);
    warningLabel->setStyleSheet("color: #c00; padding: 5px; background: #ffe0e0; border-radius: 3px;");
    mainLayout->addWidget(warningLabel);
    
    // Buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    
    m_applyBtn = new QPushButton(tr("common.apply"), this);
    m_applyBtn->setEnabled(false);
    buttonLayout->addWidget(m_applyBtn);
    
    m_rebootBtn = new QPushButton(tr("network_settings_dialog.reboot_device"), this);
    m_rebootBtn->setEnabled(false);
    m_rebootBtn->setStyleSheet("QPushButton { background-color: #d9534f; color: white; }");
    buttonLayout->addWidget(m_rebootBtn);
    
    buttonLayout->addStretch();
    
    m_closeBtn = new QPushButton(tr("network_settings_dialog.close"), this);
    buttonLayout->addWidget(m_closeBtn);
    
    mainLayout->addLayout(buttonLayout);
}

void NetworkSettingsDialog::setupConnections() {
    connect(m_refreshBtn, &QPushButton::clicked, this, &NetworkSettingsDialog::onRefresh);
    connect(m_applyBtn, &QPushButton::clicked, this, &NetworkSettingsDialog::onApply);
    connect(m_rebootBtn, &QPushButton::clicked, this, &NetworkSettingsDialog::onReboot);
    connect(m_closeBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_dhcpCheck, &QCheckBox::toggled, this, &NetworkSettingsDialog::onDhcpToggled);
    
    connect(m_interfaceCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int index) {
        if (index >= 0 && index < m_interfaces.size()) {
            const NetworkInterface& iface = m_interfaces[index];
            m_currentInterfaceToken = iface.token;
            m_macAddressLabel->setText(iface.macAddress);
            
            m_dhcpCheck->setChecked(iface.dhcpEnabled);
            if (!iface.dhcpEnabled) {
                m_ipEdit->setText(iface.ipAddress);
                
                // Find matching prefix in combo
                for (int i = 0; i < m_subnetCombo->count(); ++i) {
                    if (m_subnetCombo->itemData(i).toInt() == iface.prefixLength) {
                        m_subnetCombo->setCurrentIndex(i);
                        break;
                    }
                }
                m_gatewayEdit->setText(iface.gateway.isEmpty() ? m_deviceGateway : iface.gateway);
            }
        }
    });
    
    if (m_onvifClient) {
        connect(m_onvifClient, &OnvifGateway::networkInterfacesReceived,
                this, &NetworkSettingsDialog::onNetworkInterfacesReceived);
        connect(m_onvifClient, &OnvifGateway::networkSettingsChanged,
                this, &NetworkSettingsDialog::onNetworkSettingsChanged);
        // 게이트웨이는 인터페이스 목록과 따로 묻는다 (ONVIF 에서 장치 전체의 값이다). DHCP 일 때도 지금 값을 보여 준다.
        connect(m_onvifClient, &OnvifGateway::networkGatewayReceived, this, [this](const QString& gateway) {
            m_deviceGateway = gateway;
            if (!gateway.isEmpty()) {
                m_gatewayEdit->setText(gateway);
                appendLog(tr("network_settings_dialog.gateway_is").arg(gateway));
            } else {
                appendLog(tr("network_settings_dialog.gateway_unknown"));
            }
        });
        connect(m_onvifClient, &OnvifGateway::systemRebooting,
                this, &NetworkSettingsDialog::onSystemRebooting);
        connect(m_onvifClient, &OnvifGateway::error,
                this, &NetworkSettingsDialog::onError);
    }
}

void NetworkSettingsDialog::setDeviceInfo(const QString& ip, const QString& serviceUrl,
                                          const QString& username, const QString& password) {
    m_deviceServiceUrl = serviceUrl;
    m_deviceIpLabel->setText(ip);
    
    if (m_onvifClient) {
        m_onvifClient->setCredentials(username, password);
    }
    
    // Auto-refresh
    onRefresh();
}

void NetworkSettingsDialog::onRefresh() {
    if (!m_onvifClient || m_deviceServiceUrl.isEmpty()) {
        appendLog(tr("network_settings_dialog.no_service_url"));
        return;
    }
    
    appendLog(tr("network_settings_dialog.getting_network_interfaces"));
    m_progressBar->setVisible(true);
    m_refreshBtn->setEnabled(false);
    m_applyBtn->setEnabled(false);
    
    m_onvifClient->getNetworkInterfaces(m_deviceServiceUrl);
}

void NetworkSettingsDialog::onApply() {
    if (m_currentInterfaceToken.isEmpty()) {
        QMessageBox::warning(this, tr("common.error"), tr("network_settings_dialog.no_interface_selected"));
        return;
    }
    
    NetworkInterface config;
    config.token = m_currentInterfaceToken;
    config.enabled = true;
    config.dhcpEnabled = m_dhcpCheck->isChecked();
    
    if (!config.dhcpEnabled) {
        config.ipAddress = m_ipEdit->text().trimmed();
        config.prefixLength = m_subnetCombo->currentData().toInt();
        config.gateway = m_gatewayEdit->text().trimmed();
        
        if (config.ipAddress.isEmpty()) {
            QMessageBox::warning(this, tr("common.error"), tr("network_settings_dialog.please_enter_a_valid_ip_address"));
            m_ipEdit->setFocus();
            return;
        }
    }
    
    QString newIp = config.dhcpEnabled ? "DHCP" : config.ipAddress;
    int ret = QMessageBox::question(this, tr("network_settings_dialog.confirm_changes"),
        tr("network_settings_dialog.confirm_apply").arg(newIp),
        QMessageBox::Yes | QMessageBox::No);
    
    if (ret != QMessageBox::Yes) {
        return;
    }
    
    appendLog(tr("network_settings_dialog.applying_network_settings"));
    m_progressBar->setVisible(true);
    setFieldsEnabled(false);
    
    m_gatewayPending = !config.dhcpEnabled && !config.gateway.isEmpty();
    m_pendingRebootNeeded = false;

    m_onvifClient->setNetworkInterfaces(m_deviceServiceUrl, config);

    // Also set gateway if provided and not using DHCP
    if (m_gatewayPending) {
        appendLog(tr("network_settings_dialog.setting_gateway_to").arg(config.gateway));
        QTimer::singleShot(1000, this, [this, config]() {
            m_onvifClient->setNetworkDefaultGateway(m_deviceServiceUrl, config.gateway);
        });
    }
}

void NetworkSettingsDialog::onReboot() {
    int ret = QMessageBox::warning(this, tr("network_settings_dialog.reboot_device"),
        tr("network_settings_dialog.confirm_reboot"),
        QMessageBox::Yes | QMessageBox::No);
    
    if (ret != QMessageBox::Yes) {
        return;
    }
    
    appendLog(tr("network_settings_dialog.sending_reboot_command"));
    m_progressBar->setVisible(true);
    setFieldsEnabled(false);
    
    m_onvifClient->systemReboot(m_deviceServiceUrl);
}

void NetworkSettingsDialog::onDhcpToggled(bool checked) {
    m_ipEdit->setEnabled(!checked);
    m_subnetCombo->setEnabled(!checked);
    m_gatewayEdit->setEnabled(!checked);
    
    if (checked) {
        m_ipEdit->setPlaceholderText(tr("network_settings_dialog.assigned_by_dhcp"));
        m_gatewayEdit->setPlaceholderText(tr("network_settings_dialog.assigned_by_dhcp"));
    } else {
        m_ipEdit->setPlaceholderText("192.168.1.100");
        m_gatewayEdit->setPlaceholderText("192.168.1.1");
    }
}

void NetworkSettingsDialog::onNetworkInterfacesReceived(const QList<NetworkInterface>& interfaces) {
    m_progressBar->setVisible(false);
    m_refreshBtn->setEnabled(true);
    m_applyBtn->setEnabled(true);
    m_rebootBtn->setEnabled(true);
    
    m_interfaces = interfaces;
    m_interfaceCombo->clear();
    
    if (interfaces.isEmpty()) {
        appendLog(tr("network_settings_dialog.no_network_interfaces_found"));
        return;
    }
    
    appendLog(tr("network_settings_dialog.found_interfaces").arg(interfaces.size()));
    
    for (const NetworkInterface& iface : interfaces) {
        QString displayName = iface.token;
        if (!iface.name.isEmpty()) {
            displayName = QString("%1 (%2)").arg(iface.name, iface.token);
        }
        if (!iface.ipAddress.isEmpty()) {
            displayName += QString(" - %1").arg(iface.ipAddress);
        }
        m_interfaceCombo->addItem(displayName, iface.token);
        
        appendLog(tr("network_settings_dialog.log_interface_line")
            .arg(iface.token)
            .arg(iface.ipAddress.isEmpty() ? "No IP" : iface.ipAddress)
            .arg(iface.dhcpEnabled ? "Yes" : "No"));
    }
    
    // Select first interface
    if (!interfaces.isEmpty()) {
        m_interfaceCombo->setCurrentIndex(0);
    }
    // 이어서 게이트웨이를 묻는다 (요청을 겹치지 않게 목록을 받은 뒤에).
    if (m_onvifClient && !m_deviceServiceUrl.isEmpty()) {
        m_onvifClient->getNetworkDefaultGateway(m_deviceServiceUrl);
    }
}

void NetworkSettingsDialog::onNetworkSettingsChanged(bool rebootNeeded) {
    if (m_gatewayPending) {
        // 첫 번째 응답. 게이트웨이 응답이 아직 남았으므로 결과만 기억하고 기다린다.
        m_gatewayPending = false;
        m_pendingRebootNeeded = rebootNeeded;
        return;
    }
    rebootNeeded = rebootNeeded || m_pendingRebootNeeded;
    m_pendingRebootNeeded = false;

    m_progressBar->setVisible(false);
    setFieldsEnabled(true);
    
    if (rebootNeeded) {
        appendLog(tr("network_settings_dialog.applied_reboot_needed"));
        
        int ret = QMessageBox::question(this, tr("network_settings_dialog.reboot_required"),
            tr("network_settings_dialog.applied_ask_reboot"),
            QMessageBox::Yes | QMessageBox::No);
        
        if (ret == QMessageBox::Yes) {
            onReboot();
        }
    } else {
        appendLog(tr("network_settings_dialog.settings_applied_successfully"));
        QMessageBox::information(this, tr("network_settings_dialog.success"),
            tr("network_settings_dialog.applied_note_reconnect"));
    }
}

void NetworkSettingsDialog::onSystemRebooting() {
    m_progressBar->setVisible(false);
    appendLog(tr("network_settings_dialog.device_is_rebooting"));
    
    QMessageBox::information(this, tr("network_settings_dialog.rebooting"),
        tr("network_settings_dialog.rebooting_message"));
    
    accept();
}

void NetworkSettingsDialog::onError(const QString& message) {
    m_gatewayPending = false;
    m_pendingRebootNeeded = false;
    m_progressBar->setVisible(false);
    setFieldsEnabled(true);
    m_refreshBtn->setEnabled(true);
    
    appendLog(tr("common.error_with_message").arg(message));
}

void NetworkSettingsDialog::appendLog(const QString& message) {
    m_logEdit->append(QString("[%1] %2")
        .arg(QTime::currentTime().toString("hh:mm:ss"))
        .arg(message));
}

void NetworkSettingsDialog::setFieldsEnabled(bool enabled) {
    m_interfaceCombo->setEnabled(enabled);
    m_dhcpCheck->setEnabled(enabled);
    m_ipEdit->setEnabled(enabled && !m_dhcpCheck->isChecked());
    m_subnetCombo->setEnabled(enabled && !m_dhcpCheck->isChecked());
    m_gatewayEdit->setEnabled(enabled && !m_dhcpCheck->isChecked());
    m_applyBtn->setEnabled(enabled);
    m_rebootBtn->setEnabled(enabled);
}

QString NetworkSettingsDialog::prefixToSubnetMask(int prefix) const {
    uint32_t mask = prefix ? (0xFFFFFFFF << (32 - prefix)) : 0;
    return QString("%1.%2.%3.%4")
        .arg((mask >> 24) & 0xFF)
        .arg((mask >> 16) & 0xFF)
        .arg((mask >> 8) & 0xFF)
        .arg(mask & 0xFF);
}

int NetworkSettingsDialog::subnetMaskToPrefix(const QString& mask) const {
    QStringList parts = mask.split('.');
    if (parts.size() != 4) return 24;
    
    uint32_t maskValue = (parts[0].toUInt() << 24) |
                         (parts[1].toUInt() << 16) |
                         (parts[2].toUInt() << 8) |
                         parts[3].toUInt();
    
    int prefix = 0;
    while (maskValue & 0x80000000) {
        prefix++;
        maskValue <<= 1;
    }
    return prefix;
}
