#include "protocol_settings_page.h"
#include "app_settings.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QVBoxLayout>

ProtocolSettingsPage::ProtocolSettingsPage(QWidget* parent)
    : SettingsPage(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(15);

    // --- Discovery ---
    QGroupBox* discoveryGroup = createGroup(tr("Device Discovery"), this);
    auto* discoveryForm = new QFormLayout(discoveryGroup);
    discoveryForm->setContentsMargins(15, 20, 15, 15);
    discoveryForm->setSpacing(10);

    m_onvifCheck = new QCheckBox(tr("ONVIF (WS-Discovery, UDP 3702)"), discoveryGroup);
    m_mdnsCheck = new QCheckBox(tr("mDNS (UDP 5353)"), discoveryGroup);
    m_ssdpCheck = new QCheckBox(tr("UPnP / SSDP (UDP 1900)"), discoveryGroup);
    auto* protocolColumn = new QVBoxLayout();
    protocolColumn->setSpacing(6);
    protocolColumn->addWidget(m_onvifCheck);
    protocolColumn->addWidget(m_mdnsCheck);
    protocolColumn->addWidget(m_ssdpCheck);
    discoveryForm->addRow(tr("Search with:"), protocolColumn);

    m_discoveryTimeoutSpin = new QSpinBox(discoveryGroup);
    m_discoveryTimeoutSpin->setRange(2, 30);
    m_discoveryTimeoutSpin->setSuffix(tr(" s"));
    discoveryForm->addRow(tr("Search duration:"), m_discoveryTimeoutSpin);

    discoveryForm->addRow(QString(), createHint(
        tr("Applies to Start Search on the Device Manage tab. ONVIF results come with the service "
           "address and model; mDNS and UPnP only report that something answers at an IP address."),
        discoveryGroup));

    layout->addWidget(discoveryGroup);

    // --- ONVIF defaults ---
    QGroupBox* onvifGroup = createGroup(tr("ONVIF Defaults"), this);
    auto* onvifForm = new QFormLayout(onvifGroup);
    onvifForm->setContentsMargins(15, 20, 15, 15);
    onvifForm->setSpacing(10);

    m_cameraUsernameEdit = new QLineEdit(onvifGroup);
    m_cameraUsernameEdit->setMaxLength(64);
    m_cameraUsernameEdit->setPlaceholderText("root");
    onvifForm->addRow(tr("Default camera username:"), m_cameraUsernameEdit);

    m_onvifPortSpin = new QSpinBox(onvifGroup);
    m_onvifPortSpin->setRange(1, 65535);
    onvifForm->addRow(tr("Default ONVIF port:"), m_onvifPortSpin);

    onvifForm->addRow(QString(), createHint(
        tr("Pre-filled when a camera is added. Each camera keeps its own values once it is saved."),
        onvifGroup));

    layout->addWidget(onvifGroup);

    // --- RTSP ---
    QGroupBox* rtspGroup = createGroup(tr("RTSP Streaming"), this);
    auto* rtspForm = new QFormLayout(rtspGroup);
    rtspForm->setContentsMargins(15, 20, 15, 15);
    rtspForm->setSpacing(10);

    m_rtspTransportCombo = new QComboBox(rtspGroup);
    m_rtspTransportCombo->addItem(tr("TCP (recommended)"), "tcp");
    m_rtspTransportCombo->addItem(tr("UDP"), "udp");
    m_rtspTransportCombo->setToolTip(tr("TCP survives packet loss and firewalls. UDP can have slightly lower "
                                        "latency but shows broken pictures on a lossy network."));
    rtspForm->addRow(tr("Transport:"), m_rtspTransportCombo);

    m_rtspTimeoutSpin = new QSpinBox(rtspGroup);
    m_rtspTimeoutSpin->setRange(2, 30);
    m_rtspTimeoutSpin->setSuffix(tr(" s"));
    m_rtspTimeoutSpin->setToolTip(tr("A stream that sends nothing for this long is treated as disconnected."));
    rtspForm->addRow(tr("Connection timeout:"), m_rtspTimeoutSpin);

    rtspForm->addRow(QString(), createHint(
        tr("Applies to streams opened after the change: live view, health checks and recording."),
        rtspGroup));

    layout->addWidget(rtspGroup);
    layout->addStretch();

    connect(m_onvifCheck, &QCheckBox::toggled, this, &SettingsPage::changed);
    connect(m_mdnsCheck, &QCheckBox::toggled, this, &SettingsPage::changed);
    connect(m_ssdpCheck, &QCheckBox::toggled, this, &SettingsPage::changed);
    connect(m_discoveryTimeoutSpin, &QSpinBox::valueChanged, this, &SettingsPage::changed);
    connect(m_cameraUsernameEdit, &QLineEdit::textEdited, this, &SettingsPage::changed);
    connect(m_onvifPortSpin, &QSpinBox::valueChanged, this, &SettingsPage::changed);
    connect(m_rtspTransportCombo, &QComboBox::currentIndexChanged, this, &SettingsPage::changed);
    connect(m_rtspTimeoutSpin, &QSpinBox::valueChanged, this, &SettingsPage::changed);
}

void ProtocolSettingsPage::load(const AppSettings& settings) {
    m_onvifCheck->setChecked(settings.onvifDiscoveryEnabled());
    m_mdnsCheck->setChecked(settings.mdnsDiscoveryEnabled());
    m_ssdpCheck->setChecked(settings.ssdpDiscoveryEnabled());
    m_discoveryTimeoutSpin->setValue(settings.discoveryTimeoutMs() / 1000);
    m_cameraUsernameEdit->setText(settings.defaultCameraUsername());
    m_onvifPortSpin->setValue(settings.defaultOnvifPort());
    m_rtspTransportCombo->setCurrentIndex(qMax(0, m_rtspTransportCombo->findData(settings.rtspTransport())));
    m_rtspTimeoutSpin->setValue(settings.rtspTimeoutMs() / 1000);
}

bool ProtocolSettingsPage::validate(QString* error) {
    if (!m_onvifCheck->isChecked() && !m_mdnsCheck->isChecked() && !m_ssdpCheck->isChecked()) {
        *error = tr("Select at least one protocol for device discovery.");
        return false;
    }
    return true;
}

void ProtocolSettingsPage::save(AppSettings& settings) {
    settings.setOnvifDiscoveryEnabled(m_onvifCheck->isChecked());
    settings.setMdnsDiscoveryEnabled(m_mdnsCheck->isChecked());
    settings.setSsdpDiscoveryEnabled(m_ssdpCheck->isChecked());
    settings.setDiscoveryTimeoutMs(m_discoveryTimeoutSpin->value() * 1000);
    settings.setDefaultCameraUsername(m_cameraUsernameEdit->text());
    settings.setDefaultOnvifPort(m_onvifPortSpin->value());
    settings.setRtspTransport(m_rtspTransportCombo->currentData().toString());
    settings.setRtspTimeoutMs(m_rtspTimeoutSpin->value() * 1000);
}
