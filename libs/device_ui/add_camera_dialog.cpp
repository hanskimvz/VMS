#include "add_camera_dialog.h"
#include "onvif_gateway.h"
#include "stream_receiver.h"
#include "video_widget.h"
#include "app_settings.h"
#include "engine_client.h"
#include "media_stream.h"
#include "camera_directory.h"

#include <QPointer>

namespace {
QPointer<EngineClient> g_previewEngine;
QPointer<CameraDirectory> g_groupDirectory;
}

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QMessageBox>
#include <QGuiApplication>
#include <QScreen>
#include <QScrollArea>
#include <QSplitter>
#include <QTime>
#include <QThread>

AddCameraDialog::AddCameraDialog(OnvifGateway* onvifClient, QWidget* parent)
    : QDialog(parent)
    , m_onvifClient(onvifClient)
{
    setWindowTitle(tr("add_camera_dialog.add_camera"));
    setMinimumSize(700, 600);
    
    setupUi();
    setupConnections();
    updateFieldsVisibility();

    // 처음 뜨는 창은 Qt 가 화면 높이의 2/3 까지만 키운다 (1080 화면에서 720). 이 대화상자는 그보다 길어서
    // 위쪽 칸들이 눌려 글자가 잘렸다. 필요한 높이를 직접 준다 (작은 화면에서는 화면에 들어가는 만큼).
    const QSize wanted = sizeHint();
    int available = wanted.height();
    if (const QScreen* target = parent && parent->screen() ? parent->screen() : QGuiApplication::primaryScreen()) {
        available = target->availableGeometry().height() - 80;
    }
    resize(qMax(700, wanted.width()), qMax(600, qMin(wanted.height(), available)));
}

QString AddCameraDialog::defaultUsername() {
    return AppSettings().defaultCameraUsername();
}

AddCameraDialog::~AddCameraDialog() {
    stopPreview();
}

void AddCameraDialog::setupUi() {
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(10);
    
    QHBoxLayout* contentLayout = new QHBoxLayout();
    
    // Left side - Settings
    QWidget* leftWidget = new QWidget(this);
    QVBoxLayout* leftLayout = new QVBoxLayout(leftWidget);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(10);
    
    // Basic Information
    QGroupBox* basicGroup = new QGroupBox(tr("add_camera_dialog.basic_information"), leftWidget);
    QFormLayout* basicLayout = new QFormLayout(basicGroup);
    basicLayout->setSpacing(8);
    
    m_nameEdit = new QLineEdit(basicGroup);
    m_nameEdit->setPlaceholderText(tr("add_camera_dialog.enter_camera_name"));
    basicLayout->addRow(tr("add_camera_dialog.name_label"), m_nameEdit);
    
    m_modelEdit = new QLineEdit(basicGroup);
    m_modelEdit->setPlaceholderText(tr("add_camera_dialog.device_model_auto_detected"));
    m_modelEdit->setReadOnly(true);
    m_modelEdit->setStyleSheet("QLineEdit { background-color: #f0f0f0; color: #666; }");
    basicLayout->addRow(tr("add_camera_dialog.model_label"), m_modelEdit);
    
    m_serialNumberEdit = new QLineEdit(basicGroup);
    m_serialNumberEdit->setPlaceholderText(tr("add_camera_dialog.serial_number_auto_detected"));
    m_serialNumberEdit->setReadOnly(true);
    m_serialNumberEdit->setStyleSheet("QLineEdit { background-color: #f0f0f0; color: #666; }");
    basicLayout->addRow(tr("add_camera_dialog.serial_number_label"), m_serialNumberEdit);
    
    m_manufacturerEdit = new QLineEdit(basicGroup);
    m_manufacturerEdit->setPlaceholderText(tr("add_camera_dialog.manufacturer_auto_detected"));
    m_manufacturerEdit->setReadOnly(true);
    m_manufacturerEdit->setStyleSheet("QLineEdit { background-color: #f0f0f0; color: #666; }");
    basicLayout->addRow(tr("add_camera_dialog.manufacturer_label"), m_manufacturerEdit);
    
    m_typeCombo = new QComboBox(basicGroup);
    m_typeCombo->addItem(tr("add_camera_dialog.onvif"), static_cast<int>(CameraType::ONVIF));
    m_typeCombo->addItem(tr("add_camera_dialog.rtsp"), static_cast<int>(CameraType::RTSP));
    basicLayout->addRow(tr("add_camera_dialog.type_label"), m_typeCombo);

    // 녹화하지 않는 카메라로 둘 수 있다. 라이브와 AI 분석은 그대로다.
    // 카메라 트리의 그룹: 쓰이고 있는 이름에서 고르거나 새 이름을 적는다.
    m_groupCombo = new QComboBox(basicGroup);
    m_groupCombo->setEditable(true);
    m_groupCombo->setInsertPolicy(QComboBox::NoInsert);
    m_groupCombo->addItem(QString());
    if (g_groupDirectory) {
        QStringList names;
        const QList<CameraInfo> cameras = g_groupDirectory->getAllCameras();
        for (const CameraInfo& camera : cameras) {
            if (!camera.group.isEmpty() && !names.contains(camera.group)) {
                names << camera.group;
            }
        }
        names.sort(Qt::CaseInsensitive);
        m_groupCombo->addItems(names);
    }
    m_groupCombo->lineEdit()->setMaxLength(CameraInfo::kMaxGroupLength);
    m_groupCombo->lineEdit()->setPlaceholderText(tr("add_camera_dialog.group_placeholder"));
    m_groupCombo->setToolTip(tr("add_camera_dialog.group_tooltip"));
    basicLayout->addRow(tr("add_camera_dialog.group_label"), m_groupCombo);

    m_recordCheck = new QCheckBox(tr("add_camera_dialog.record_enabled"), basicGroup);
    m_recordCheck->setChecked(true);
    m_recordCheck->setToolTip(tr("add_camera_dialog.record_tooltip"));
    basicLayout->addRow(QString(), m_recordCheck);
    // AI 분석(주기 캡처)의 대상에서 이 카메라를 뺄 수 있다. 녹화와 라이브는 그대로다.
    m_analysisCheck = new QCheckBox(tr("add_camera_dialog.analysis_enabled"), basicGroup);
    m_analysisCheck->setChecked(true);
    m_analysisCheck->setToolTip(tr("add_camera_dialog.analysis_tooltip"));
    basicLayout->addRow(QString(), m_analysisCheck);
    // 이 카메라만의 캡처 간격. 0 = 시스템 설정의 간격을 따른다.
    m_captureIntervalSpin = new QSpinBox(basicGroup);
    m_captureIntervalSpin->setRange(0, 3600);
    m_captureIntervalSpin->setSpecialValueText(tr("add_camera_dialog.capture_interval_default"));
    m_captureIntervalSpin->setSuffix(tr("add_camera_dialog.capture_interval_suffix"));
    m_captureIntervalSpin->setToolTip(tr("add_camera_dialog.capture_interval_tooltip"));
    basicLayout->addRow(tr("add_camera_dialog.capture_interval_label"), m_captureIntervalSpin);
    connect(m_analysisCheck, &QCheckBox::toggled, m_captureIntervalSpin, &QSpinBox::setEnabled);
    
    leftLayout->addWidget(basicGroup);
    
    // ONVIF Settings
    m_onvifGroup = new QGroupBox(tr("add_camera_dialog.onvif_connection"), leftWidget);
    QFormLayout* onvifLayout = new QFormLayout(m_onvifGroup);
    onvifLayout->setSpacing(8);
    
    m_ipEdit = new QLineEdit(m_onvifGroup);
    m_ipEdit->setPlaceholderText("192.168.1.100");
    onvifLayout->addRow(tr("common.ip_address_label"), m_ipEdit);
    
    m_onvifPortSpin = new QSpinBox(m_onvifGroup);
    m_onvifPortSpin->setRange(1, 65535);
    m_onvifPortSpin->setValue(AppSettings().defaultOnvifPort());   // 수정 모드에서는 저장된 값으로 덮어쓴다
    onvifLayout->addRow(tr("add_camera_dialog.port_label"), m_onvifPortSpin);
    
    m_usernameEdit = new QLineEdit(m_onvifGroup);
    m_usernameEdit->setPlaceholderText(defaultUsername());
    m_usernameEdit->setText(defaultUsername());   // 수정 모드에서는 setCameraInfo 가 저장된 값으로 덮어쓴다
    onvifLayout->addRow(tr("common.username_label"), m_usernameEdit);
    
    m_passwordEdit = new QLineEdit(m_onvifGroup);
    m_passwordEdit->setEchoMode(QLineEdit::Password);
    onvifLayout->addRow(tr("common.password_label"), m_passwordEdit);
    
    m_onvifPathEdit = new QLineEdit(m_onvifGroup);
    m_onvifPathEdit->setText("/onvif/device_service");
    onvifLayout->addRow(tr("add_camera_dialog.onvif_path_label"), m_onvifPathEdit);
    
    leftLayout->addWidget(m_onvifGroup);
    
    // Profile Selection
    m_profileGroup = new QGroupBox(tr("add_camera_dialog.stream_profiles"), leftWidget);
    QVBoxLayout* profileLayout = new QVBoxLayout(m_profileGroup);
    
    // Get Profiles button
    QHBoxLayout* profileBtnLayout = new QHBoxLayout();
    profileBtnLayout->addStretch();
    m_getProfilesBtn = new QPushButton(tr("add_camera_dialog.get_profiles"), m_profileGroup);
    profileBtnLayout->addWidget(m_getProfilesBtn);
    profileLayout->addLayout(profileBtnLayout);
    
    // Main Stream
    QFormLayout* mainStreamLayout = new QFormLayout();
    QLabel* mainLabel = new QLabel(tr("add_camera_dialog.main_stream_heading"), m_profileGroup);
    profileLayout->addWidget(mainLabel);
    
    m_mainProfileCombo = new QComboBox(m_profileGroup);
    m_mainProfileCombo->setEnabled(false);
    mainStreamLayout->addRow(tr("add_camera_dialog.profile_label"), m_mainProfileCombo);
    
    m_mainProfileInfoLabel = new QLabel(m_profileGroup);
    m_mainProfileInfoLabel->setStyleSheet("color: #888;");
    mainStreamLayout->addRow("", m_mainProfileInfoLabel);
    
    m_mainRtspUrlDisplay = new QLineEdit(m_profileGroup);
    m_mainRtspUrlDisplay->setReadOnly(true);
    m_mainRtspUrlDisplay->setPlaceholderText(tr("add_camera_dialog.main_rtsp_url"));
    mainStreamLayout->addRow(tr("add_camera_dialog.url_label"), m_mainRtspUrlDisplay);
    profileLayout->addLayout(mainStreamLayout);
    
    // Sub Stream
    profileLayout->addSpacing(10);
    QLabel* subLabel = new QLabel(tr("add_camera_dialog.sub_stream_heading"), m_profileGroup);
    profileLayout->addWidget(subLabel);
    
    QFormLayout* subStreamLayout = new QFormLayout();
    m_subProfileCombo = new QComboBox(m_profileGroup);
    m_subProfileCombo->setEnabled(false);
    subStreamLayout->addRow(tr("add_camera_dialog.profile_label"), m_subProfileCombo);
    
    m_subProfileInfoLabel = new QLabel(m_profileGroup);
    m_subProfileInfoLabel->setStyleSheet("color: #888;");
    subStreamLayout->addRow("", m_subProfileInfoLabel);
    
    m_subRtspUrlDisplay = new QLineEdit(m_profileGroup);
    m_subRtspUrlDisplay->setReadOnly(true);
    m_subRtspUrlDisplay->setPlaceholderText(tr("add_camera_dialog.sub_rtsp_url"));
    subStreamLayout->addRow(tr("add_camera_dialog.url_label"), m_subRtspUrlDisplay);
    profileLayout->addLayout(subStreamLayout);
    
    leftLayout->addWidget(m_profileGroup);
    
    // RTSP Settings (alternative)
    m_rtspGroup = new QGroupBox(tr("add_camera_dialog.rtsp_settings"), leftWidget);
    QFormLayout* rtspLayout = new QFormLayout(m_rtspGroup);
    rtspLayout->setSpacing(8);
    
    m_rtspMainUrlEdit = new QLineEdit(m_rtspGroup);
    m_rtspMainUrlEdit->setPlaceholderText("rtsp://192.168.1.100:554/stream1");
    rtspLayout->addRow(tr("add_camera_dialog.main_url_label"), m_rtspMainUrlEdit);
    
    m_rtspSubUrlEdit = new QLineEdit(m_rtspGroup);
    m_rtspSubUrlEdit->setPlaceholderText("rtsp://192.168.1.100:554/stream2 (optional)");
    rtspLayout->addRow(tr("add_camera_dialog.sub_url_label"), m_rtspSubUrlEdit);
    
    m_rtspUsernameEdit = new QLineEdit(m_rtspGroup);
    m_rtspUsernameEdit->setPlaceholderText(tr("add_camera_dialog.optional"));
    rtspLayout->addRow(tr("common.username_label"), m_rtspUsernameEdit);
    
    m_rtspPasswordEdit = new QLineEdit(m_rtspGroup);
    m_rtspPasswordEdit->setEchoMode(QLineEdit::Password);
    rtspLayout->addRow(tr("common.password_label"), m_rtspPasswordEdit);
    
    leftLayout->addWidget(m_rtspGroup);
    
    leftLayout->addStretch();
    
    contentLayout->addWidget(leftWidget, 1);
    
    // Right side - Preview
    QWidget* rightWidget = new QWidget(this);
    QVBoxLayout* rightLayout = new QVBoxLayout(rightWidget);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    
    m_previewGroup = new QGroupBox(tr("add_camera_dialog.preview"), rightWidget);
    QVBoxLayout* previewLayout = new QVBoxLayout(m_previewGroup);
    
    m_previewWidget = new VideoWidget(m_previewGroup);
    m_previewWidget->setMinimumSize(320, 240);
    m_previewWidget->setCameraName(tr("add_camera_dialog.no_preview"));
    previewLayout->addWidget(m_previewWidget);
    
    m_testButton = new QPushButton(tr("add_camera_dialog.test_connection"), m_previewGroup);
    previewLayout->addWidget(m_testButton);
    
    rightLayout->addWidget(m_previewGroup);
    
    // Log
    QGroupBox* logGroup = new QGroupBox(tr("add_camera_dialog.connection_log"), rightWidget);
    QVBoxLayout* logLayout = new QVBoxLayout(logGroup);
    
    m_logEdit = new QTextEdit(logGroup);
    m_logEdit->setReadOnly(true);
    m_logEdit->setMaximumHeight(100);
    m_logEdit->setStyleSheet("QTextEdit { background: #1e1e1e; color: #aaa; font-family: monospace; font-size: 10px; }");
    logLayout->addWidget(m_logEdit);
    
    rightLayout->addWidget(logGroup);
    
    contentLayout->addWidget(rightWidget, 1);
    
    mainLayout->addLayout(contentLayout, 1);
    
    // Bottom buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();
    
    m_okButton = new QPushButton(tr("common.ok"), this);
    m_okButton->setDefault(true);
    m_okButton->setMinimumWidth(80);
    buttonLayout->addWidget(m_okButton);
    
    m_cancelButton = new QPushButton(tr("add_camera_dialog.cancel"), this);
    m_cancelButton->setMinimumWidth(80);
    buttonLayout->addWidget(m_cancelButton);
    
    mainLayout->addLayout(buttonLayout);
}

void AddCameraDialog::setupConnections() {
    connect(m_typeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &AddCameraDialog::onTypeChanged);
    connect(m_testButton, &QPushButton::clicked, this, &AddCameraDialog::onTestConnection);
    connect(m_getProfilesBtn, &QPushButton::clicked, this, &AddCameraDialog::onGetProfiles);
    connect(m_mainProfileCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &AddCameraDialog::onMainProfileChanged);
    connect(m_subProfileCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &AddCameraDialog::onSubProfileChanged);
    connect(m_okButton, &QPushButton::clicked, this, &AddCameraDialog::validate);
    connect(m_cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    
    // ONVIF signals
    connect(m_onvifClient, &OnvifGateway::capabilitiesReceived,
            this, &AddCameraDialog::onCapabilitiesReceived);
    connect(m_onvifClient, &OnvifGateway::deviceInformationReceived,
            this, &AddCameraDialog::onDeviceInformationReceived);
    connect(m_onvifClient, &OnvifGateway::profilesReceived,
            this, &AddCameraDialog::onProfilesReceived);
    connect(m_onvifClient, &OnvifGateway::streamUriReceived,
            this, &AddCameraDialog::onStreamUriReceived);
    connect(m_onvifClient, &OnvifGateway::error,
            this, &AddCameraDialog::onOnvifError);
}

void AddCameraDialog::onTypeChanged(int index) {
    Q_UNUSED(index);
    stopPreview();
    updateFieldsVisibility();
}

void AddCameraDialog::updateFieldsVisibility() {
    CameraType type = static_cast<CameraType>(m_typeCombo->currentData().toInt());
    
    bool isOnvif = (type == CameraType::ONVIF);
    
    m_onvifGroup->setVisible(isOnvif);
    m_profileGroup->setVisible(isOnvif);
    m_rtspGroup->setVisible(!isOnvif);
}

void AddCameraDialog::onTestConnection() {
    stopPreview();
    m_logEdit->clear();
    
    CameraType type = static_cast<CameraType>(m_typeCombo->currentData().toInt());
    
    // Stop any existing preview first to free camera resources
    stopPreview();
    
    if (type == CameraType::ONVIF) {
        QString ip = m_ipEdit->text().trimmed();
        int port = m_onvifPortSpin->value();
        QString path = m_onvifPathEdit->text().trimmed();
        
        if (ip.isEmpty()) {
            QMessageBox::warning(this, tr("common.error"), tr("add_camera_dialog.please_enter_ip_address"));
            return;
        }
        
        if (path.isEmpty()) {
            path = "/onvif/device_service";
        }
        if (!path.startsWith('/')) {
            path = "/" + path;
        }
        
        // Always rebuild URL from current form values
        m_deviceServiceUrl = QString("http://%1:%2%3").arg(ip).arg(port).arg(path);
        m_mediaServiceUrl.clear(); // Reset media URL
        m_fallbackMediaUrls.clear();
        m_useGetServices = true; // Try GetServices first
        
        appendLog(tr("add_camera_dialog.connecting_to").arg(m_deviceServiceUrl));
        
        applyOnvifAccount();
        m_onvifClient->getServices(m_deviceServiceUrl);
        
        m_testButton->setEnabled(false);
        m_testButton->setText(tr("add_camera_dialog.connecting"));
        
    } else {
        QString url = m_rtspMainUrlEdit->text().trimmed();
        if (url.isEmpty()) {
            QMessageBox::warning(this, tr("common.error"), tr("add_camera_dialog.please_enter_rtsp_url"));
            return;
        }
        
        appendLog(tr("add_camera_dialog.connecting_to").arg(url));
        startPreview(url);
    }
}

void AddCameraDialog::onGetProfiles() {
    if (m_mediaServiceUrl.isEmpty()) {
        // First get capabilities
        onTestConnection();
        return;
    }
    
    appendLog(tr("add_camera_dialog.getting_profiles_from_ip").arg(m_mediaServiceUrl));
    m_getProfilesBtn->setEnabled(false);
    m_getProfilesBtn->setText(tr("add_camera_dialog.loading"));
    
    applyOnvifAccount();
    m_onvifClient->getProfiles(m_mediaServiceUrl);
}

void AddCameraDialog::onMainProfileChanged(int index) {
    if (index < 0 || index >= m_profiles.size()) return;
    
    const OnvifProfile& profile = m_profiles[index];
    m_mainProfileToken = profile.token;
    
    QString info = QString("%1x%2 @ %3fps, %4")
        .arg(profile.width)
        .arg(profile.height)
        .arg(profile.fps)
        .arg(profile.encoding);
    m_mainProfileInfoLabel->setText(info);
    
    // Get stream URI for this profile
    if (!m_mediaServiceUrl.isEmpty()) {
        appendLog(tr("add_camera_dialog.getting_main_stream_uri_for").arg(profile.name));
        m_pendingStreamUriRequests++;
        
        QTimer::singleShot(500, this, [this, profile]() {
            if (!m_mediaServiceUrl.isEmpty()) {
                m_onvifClient->getStreamUri(m_mediaServiceUrl, profile.token);
            }
        });
    }
}

void AddCameraDialog::onSubProfileChanged(int index) {
    if (index < 0 || index >= m_profiles.size()) return;
    
    const OnvifProfile& profile = m_profiles[index];
    m_subProfileToken = profile.token;
    
    QString info = QString("%1x%2 @ %3fps, %4")
        .arg(profile.width)
        .arg(profile.height)
        .arg(profile.fps)
        .arg(profile.encoding);
    m_subProfileInfoLabel->setText(info);
    
    // Get stream URI for this profile
    if (!m_mediaServiceUrl.isEmpty()) {
        appendLog(tr("add_camera_dialog.getting_sub_stream_uri_for").arg(profile.name));
        m_pendingStreamUriRequests++;
        
        QTimer::singleShot(800, this, [this, profile]() {
            if (!m_mediaServiceUrl.isEmpty()) {
                m_onvifClient->getStreamUri(m_mediaServiceUrl, profile.token);
            }
        });
    }
}

void AddCameraDialog::onCapabilitiesReceived(const OnvifCapabilities& capabilities) {
    m_testButton->setEnabled(true);
    m_testButton->setText(tr("add_camera_dialog.test_connection"));
    
    appendLog(tr("add_camera_dialog.capabilities_services_received_label"));
    appendLog(tr("add_camera_dialog.log_media_url").arg(capabilities.mediaServiceUrl));
    if (!capabilities.ptzServiceUrl.isEmpty()) {
        appendLog(tr("add_camera_dialog.log_ptz_url").arg(capabilities.ptzServiceUrl));
    }
    
    m_mediaServiceUrl = capabilities.mediaServiceUrl;
    
    // Check if media URL is empty
    bool needsFallback = m_mediaServiceUrl.isEmpty();
    
    if (needsFallback) {
        // If GetServices returned nothing useful, try GetCapabilities
        if (m_useGetServices) {
            m_useGetServices = false;
            appendLog(tr("add_camera_dialog.no_media_url_trying_capabilities"));
            m_onvifClient->getCapabilities(m_deviceServiceUrl);
            return;
        }
        
        // Use device_service as media URL (some cameras use single endpoint)
        m_mediaServiceUrl = m_deviceServiceUrl;
        appendLog(tr("add_camera_dialog.using_device_service_url_for_media").arg(m_mediaServiceUrl));
    }
    
    // Some cameras use single endpoint for all services - that's valid!
    // Only set up fallback URLs if device_service doesn't work
    if (m_mediaServiceUrl.contains("device_service")) {
        QUrl deviceUrl(m_deviceServiceUrl);
        QString baseUrl = QString("http://%1:%2").arg(deviceUrl.host()).arg(deviceUrl.port(80));
        
    }
    
    // Get device information (manufacturer, model, serial number)
    appendLog(tr("add_camera_dialog.getting_device_information"));
    QTimer::singleShot(300, this, [this]() {
        m_onvifClient->getDeviceInformation(m_deviceServiceUrl);
    });
    
    appendLog(tr("add_camera_dialog.getting_profiles_from_url").arg(m_mediaServiceUrl));
    
    // Automatically get profiles (with delay to avoid overwhelming camera)
    QTimer::singleShot(800, this, [this]() {
        onGetProfiles();
    });
}

void AddCameraDialog::onDeviceInformationReceived(const OnvifDeviceInfo& info) {
    appendLog(tr("add_camera_dialog.device_information_received_label"));
    appendLog(tr("add_camera_dialog.log_manufacturer").arg(info.manufacturer));
    appendLog(tr("add_camera_dialog.log_model").arg(info.model));
    appendLog(tr("add_camera_dialog.log_serial_number").arg(info.serialNumber));
    appendLog(tr("add_camera_dialog.log_firmware").arg(info.firmwareVersion));
    
    // Update UI fields
    if (!info.model.isEmpty()) {
        m_modelEdit->setText(info.model);
    }
    if (!info.serialNumber.isEmpty()) {
        m_serialNumberEdit->setText(info.serialNumber);
    }
    if (!info.manufacturer.isEmpty()) {
        m_manufacturerEdit->setText(info.manufacturer);
    }
}

void AddCameraDialog::onProfilesReceived(const QList<OnvifProfile>& profiles) {
    m_getProfilesBtn->setEnabled(true);
    m_getProfilesBtn->setText(tr("add_camera_dialog.get_profiles"));
    
    m_profiles = profiles;
    m_mainProfileCombo->clear();
    m_subProfileCombo->clear();
    m_mainProfileCombo->setEnabled(!profiles.isEmpty());
    m_subProfileCombo->setEnabled(!profiles.isEmpty());
    
    appendLog(tr("add_camera_dialog.found_profiles").arg(profiles.size()));
    
    // Sort profiles by resolution (highest first)
    QList<OnvifProfile> sortedProfiles = profiles;
    std::sort(sortedProfiles.begin(), sortedProfiles.end(), [](const OnvifProfile& a, const OnvifProfile& b) {
        return (a.width * a.height) > (b.width * b.height);
    });
    
    for (const OnvifProfile& profile : sortedProfiles) {
        QString displayText = QString("%1 (%2x%3)")
            .arg(profile.name)
            .arg(profile.width)
            .arg(profile.height);
        m_mainProfileCombo->addItem(displayText, profile.token);
        m_subProfileCombo->addItem(displayText, profile.token);
        
        appendLog(tr("add_camera_dialog.log_profile_line")
            .arg(profile.name)
            .arg(profile.width)
            .arg(profile.height)
            .arg(profile.fps)
            .arg(profile.encoding));
    }
    
    if (!sortedProfiles.isEmpty()) {
        // Set Main to highest resolution (index 0)
        m_mainProfileCombo->blockSignals(true);
        m_mainProfileCombo->setCurrentIndex(0);
        m_mainProfileCombo->blockSignals(false);
        
        const OnvifProfile& mainProfile = sortedProfiles[0];
        m_mainProfileToken = mainProfile.token;
        QString mainInfo = QString("%1x%2 @ %3fps, %4")
            .arg(mainProfile.width).arg(mainProfile.height)
            .arg(mainProfile.fps).arg(mainProfile.encoding);
        m_mainProfileInfoLabel->setText(mainInfo);
        
        // Set Sub to lowest resolution (last index) or second if only 2
        int subIndex = sortedProfiles.size() > 1 ? sortedProfiles.size() - 1 : 0;
        m_subProfileCombo->blockSignals(true);
        m_subProfileCombo->setCurrentIndex(subIndex);
        m_subProfileCombo->blockSignals(false);
        
        const OnvifProfile& subProfile = sortedProfiles[subIndex];
        m_subProfileToken = subProfile.token;
        QString subInfo = QString("%1x%2 @ %3fps, %4")
            .arg(subProfile.width).arg(subProfile.height)
            .arg(subProfile.fps).arg(subProfile.encoding);
        m_subProfileInfoLabel->setText(subInfo);
        
        // Get stream URIs for both profiles
        m_pendingStreamUriRequests = 2;
        appendLog(tr("add_camera_dialog.getting_stream_uris"));
        
        QTimer::singleShot(500, this, [this, mainProfile]() {
            if (!m_mediaServiceUrl.isEmpty()) {
                m_onvifClient->getStreamUri(m_mediaServiceUrl, mainProfile.token);
            }
        });
        
        QTimer::singleShot(1500, this, [this, subProfile]() {
            if (!m_mediaServiceUrl.isEmpty()) {
                m_onvifClient->getStreamUri(m_mediaServiceUrl, subProfile.token);
            }
        });
    }
}

void AddCameraDialog::onStreamUriReceived(const QString& profileToken, const QString& uri) {
    QString username = m_usernameEdit->text();
    QString password = m_passwordEdit->text();
    
    QString displayUri = uri;
    QString connectUri = uri;
    
    if (!username.isEmpty()) {
        QUrl url(uri);
        url.setUserName(username);
        url.setPassword(password);
        connectUri = url.toString();
    }
    
    // Determine if this is Main or Sub stream
    if (profileToken == m_mainProfileToken) {
        m_mainRtspUrl = uri;
        m_mainRtspUrlDisplay->setText(displayUri);
        appendLog(tr("add_camera_dialog.main_stream_uri").arg(displayUri));
        
        // Start preview with main stream
        m_pendingStreamUriRequests--;
        if (m_pendingStreamUriRequests <= 0) {
            appendLog(tr("add_camera_dialog.starting_preview"));
            startPreview(connectUri);
        }
    } else if (profileToken == m_subProfileToken) {
        m_subRtspUrl = uri;
        m_subRtspUrlDisplay->setText(displayUri);
        appendLog(tr("add_camera_dialog.sub_stream_uri").arg(displayUri));
        m_pendingStreamUriRequests--;
    } else {
        // Unknown profile, treat as main
        m_mainRtspUrl = uri;
        m_mainRtspUrlDisplay->setText(displayUri);
        appendLog(tr("add_camera_dialog.stream_uri").arg(displayUri));
        
        appendLog(tr("add_camera_dialog.starting_preview"));
        startPreview(connectUri);
    }
}

void AddCameraDialog::onOnvifError(const QString& message) {
    appendLog(tr("common.error_with_message").arg(message));
    
    // If we have fallback URLs to try for media service
    if (message.contains("Not Found") && !m_fallbackMediaUrls.isEmpty()) {
        m_mediaServiceUrl = m_fallbackMediaUrls.takeFirst();
        appendLog(tr("add_camera_dialog.trying_alternative_media_url").arg(m_mediaServiceUrl));
        
        applyOnvifAccount();
        m_onvifClient->getProfiles(m_mediaServiceUrl);
        return;
    }
    
    // Handle 503 Service Not Available - camera might be busy
    if (message.contains("503") || message.contains("Service Not Available") || 
        message.contains("Service Unavailable")) {
        appendLog(tr("add_camera_dialog.camera_busy"));
        appendLog(tr("add_camera_dialog.camera_busy_tip"));
    }
    
    m_testButton->setEnabled(true);
    m_testButton->setText(tr("add_camera_dialog.test_connection"));
    m_getProfilesBtn->setEnabled(true);
    m_getProfilesBtn->setText(tr("add_camera_dialog.get_profiles"));
}

void AddCameraDialog::setGroupDirectory(CameraDirectory* directory) {
    g_groupDirectory = directory;
}

void AddCameraDialog::setPreviewEngine(EngineClient* client) {
    g_previewEngine = client;
}

bool AddCameraDialog::usesStoredAccount() const {
    if (!isEditMode() || !m_hasStoredPassword) {
        return false;
    }
    const bool onvif = static_cast<CameraType>(m_typeCombo->currentData().toInt()) == CameraType::ONVIF;
    const QLineEdit* userEdit = onvif ? m_usernameEdit : m_rtspUsernameEdit;
    const QLineEdit* passwordEdit = onvif ? m_passwordEdit : m_rtspPasswordEdit;
    return passwordEdit->text().isEmpty() && userEdit->text() == m_storedUsername;
}

void AddCameraDialog::applyOnvifAccount() {
    if (usesStoredAccount()) {
        m_onvifClient->useCameraAccount(m_editingCameraId);
    } else {
        m_onvifClient->setCredentials(m_usernameEdit->text(), m_passwordEdit->text());
    }
}

// 저장된 계정을 쓰는 동안의 미리보기: 등록된 카메라의 메인 스트림을 엔진의 중계로 받는다.
// (방금 조회한 새 주소가 아니라 지금 등록되어 있는 스트림이다. 새 주소를 보려면 비밀번호를 넣는다.)
void AddCameraDialog::startRelayPreview() {
    stopPreview();
    if (!g_previewEngine || !g_previewEngine->isConnected()) {
        appendLog(tr("add_camera_dialog.preview_needs_password"));
        return;
    }
    m_previewReceiver = new StreamReceiver(this);
    m_previewReceiver->openRelay();
    StreamReceiver* receiver = m_previewReceiver;
    auto* media = new MediaStream(g_previewEngine, receiver);   // 리시버와 함께 지워진다
    connect(media, &MediaStream::infoReceived, receiver,
            [receiver](const QList<MediaTrackInfo>& tracks) { receiver->setRelayTracks(tracks); });
    connect(media, &MediaStream::frameReceived, receiver,
            [receiver](const MediaFrameHeader& header, const QByteArray& payload) { receiver->pushRelayFrame(header, payload); });
    connect(media, &MediaStream::failed, this, [this](const QString& code, const QString& message) {
        appendLog(tr("common.error_with_message").arg(QString("%1 (%2)").arg(message, code)));
    });
    m_previewWidget->setStreamReceiver(m_previewReceiver);
    m_previewWidget->setCameraName(tr("add_camera_dialog.preview"));
    m_previewReceiver->start();
    media->openLive(m_editingCameraId, false);
    appendLog(tr("add_camera_dialog.preview_from_engine"));
}

void AddCameraDialog::startPreview(const QString& rtspUrl) {
    if (usesStoredAccount()) {
        startRelayPreview();
        m_testButton->setEnabled(true);
        m_testButton->setText(tr("add_camera_dialog.test_connection"));
        m_getProfilesBtn->setEnabled(true);
        m_getProfilesBtn->setText(tr("add_camera_dialog.get_profiles"));
        return;
    }
    stopPreview();
    
    m_previewReceiver = new StreamReceiver(this);
    
    QString username, password;
    CameraType type = static_cast<CameraType>(m_typeCombo->currentData().toInt());
    
    if (type == CameraType::ONVIF) {
        username = m_usernameEdit->text();
        password = m_passwordEdit->text();
    } else {
        username = m_rtspUsernameEdit->text();
        password = m_rtspPasswordEdit->text();
    }
    
    // 접속은 리시버의 스레드가 한다: 닿지 않는 주소여도 대화상자가 멈추지 않는다. 결과는 시그널로 온다.
    StreamReceiver* receiver = m_previewReceiver;
    connect(receiver, &StreamReceiver::connected, this, [this, receiver]() {
        if (receiver == m_previewReceiver) {
            appendLog(tr("add_camera_dialog.preview_started_successfully"));
        }
    });
    connect(receiver, &StreamReceiver::error, this, [this, receiver](const QString& message) {
        if (receiver != m_previewReceiver) {
            return;   // 그사이 다른 미리보기로 바뀌었다
        }
        appendLog(tr("add_camera_dialog.failed_to_open_stream") + QString(" (%1)").arg(message));
    });
    // 접속하지 못했거나 도중에 끊겼다: 스레드가 끝났으니 미리보기를 치운다. 리시버를 그 시그널 안에서 지우지 않게 한 박자 뒤에 한다.
    connect(receiver, &StreamReceiver::disconnected, this, [this, receiver]() {
        QMetaObject::invokeMethod(this, [this, receiver]() {
            if (receiver == m_previewReceiver) {
                stopPreview();
            }
        }, Qt::QueuedConnection);
    });
    m_previewReceiver->open(rtspUrl, username, password);
    m_previewWidget->setStreamReceiver(m_previewReceiver);
    m_previewWidget->setCameraName(tr("add_camera_dialog.preview"));
    m_previewReceiver->start();
    appendLog(tr("add_camera_dialog.preview_connecting"));

    m_testButton->setEnabled(true);
    m_testButton->setText(tr("add_camera_dialog.test_connection"));
}

void AddCameraDialog::stopPreview() {
    if (m_previewReceiver) {
        m_previewWidget->removeStreamReceiver();
        m_previewReceiver->stop();   // 스레드 종료까지 기다린다. GUI 스레드에서 추가로 sleep 하지 않는다.
        delete m_previewReceiver;
        m_previewReceiver = nullptr;
    }
}

void AddCameraDialog::setCredentials(const QString& username, const QString& password) {
    m_usernameEdit->setText(username);
    m_passwordEdit->setText(password);
    m_rtspUsernameEdit->setText(username);
    m_rtspPasswordEdit->setText(password);
}

void AddCameraDialog::startConnectionTest() {
    onTestConnection();
}

void AddCameraDialog::appendLog(const QString& message) {
    m_logEdit->append(QString("[%1] %2")
        .arg(QTime::currentTime().toString("hh:mm:ss"))
        .arg(message));
}

void AddCameraDialog::validate() {
    QString name = m_nameEdit->text().trimmed();
    
    if (name.isEmpty()) {
        QMessageBox::warning(this, tr("add_camera_dialog.validation_error"), tr("add_camera_dialog.please_enter_a_camera_name"));
        m_nameEdit->setFocus();
        return;
    }
    
    CameraType type = static_cast<CameraType>(m_typeCombo->currentData().toInt());
    
    if (type == CameraType::ONVIF) {
        QString ip = m_ipEdit->text().trimmed();
        if (ip.isEmpty()) {
            QMessageBox::warning(this, tr("add_camera_dialog.validation_error"), tr("add_camera_dialog.please_enter_an_ip_address"));
            m_ipEdit->setFocus();
            return;
        }
    } else if (type == CameraType::RTSP) {
        QString url = m_rtspMainUrlEdit->text().trimmed();
        if (url.isEmpty()) {
            QMessageBox::warning(this, tr("add_camera_dialog.validation_error"), tr("add_camera_dialog.please_enter_main_rtsp_url"));
            m_rtspMainUrlEdit->setFocus();
            return;
        }
    }
    
    stopPreview();
    accept();
}

CameraInfo AddCameraDialog::getCameraInfo() const {
    CameraInfo info;
    
    info.name = m_nameEdit->text().trimmed();
    info.model = m_modelEdit->text().trimmed();
    info.serialNumber = m_serialNumberEdit->text().trimmed();
    info.manufacturer = m_manufacturerEdit->text().trimmed();
    info.type = static_cast<CameraType>(m_typeCombo->currentData().toInt());
    info.group = m_groupCombo->currentText().simplified();
    info.recordEnabled = m_recordCheck->isChecked();
    info.analysisEnabled = m_analysisCheck->isChecked();
    // 1~4 초는 받지 않는 값이다 (엔진의 범위는 0 또는 5~3600): 가장 짧은 간격으로 올린다.
    const int captureInterval = m_captureIntervalSpin->value();
    info.captureIntervalSeconds = (captureInterval > 0 && captureInterval < 5) ? 5 : captureInterval;
    
    if (info.type == CameraType::ONVIF) {
        info.ip = m_ipEdit->text().trimmed();
        info.port = m_onvifPortSpin->value();
        info.username = m_usernameEdit->text();
        info.password = m_passwordEdit->text();
        info.onvifPath = m_onvifPathEdit->text().trimmed();
        info.rtspUrl = m_mainRtspUrl.isEmpty() ? m_mainRtspUrlDisplay->text() : m_mainRtspUrl;
        info.rtspUrlSub = m_subRtspUrl.isEmpty() ? m_subRtspUrlDisplay->text() : m_subRtspUrl;
    } else if (info.type == CameraType::RTSP) {
        info.rtspUrl = m_rtspMainUrlEdit->text().trimmed();
        info.rtspUrlSub = m_rtspSubUrlEdit->text().trimmed();
        info.username = m_rtspUsernameEdit->text();
        info.password = m_rtspPasswordEdit->text();
        
        QUrl url(info.rtspUrl);
        if (url.isValid()) {
            info.ip = url.host();
            info.port = url.port(554);
        }
    }
    
    return info;
}

void AddCameraDialog::setDeviceInfo(const QString& ip, const QString& name, const QString& serviceUrl, const QString& model) {
    m_nameEdit->setText(name.isEmpty() ? ip : name);
    m_ipEdit->setText(ip);
    m_modelEdit->setText(model);
    
    if (!serviceUrl.isEmpty()) {
        // Parse service URL to extract port and path
        QUrl url(serviceUrl);
        if (url.isValid()) {
            m_onvifPortSpin->setValue(url.port(80));
            QString path = url.path();
            if (!path.isEmpty()) {
                m_onvifPathEdit->setText(path);
            }
        }
        m_typeCombo->setCurrentIndex(m_typeCombo->findData(static_cast<int>(CameraType::ONVIF)));
    }
    
    updateFieldsVisibility();
}

void AddCameraDialog::setCameraInfo(const CameraInfo& info) {
    m_editingCameraId = info.id;
    m_storedUsername = info.username;
    // 엔진의 목록에서 온 정보에는 비밀번호가 없고 "있다"는 표시만 있다. 칸을 비워 두면 저장된 것을 유지한다.
    m_hasStoredPassword = info.hasPassword && info.password.isEmpty() && !info.id.isEmpty();
    if (m_hasStoredPassword) {
        m_passwordEdit->setPlaceholderText(tr("add_camera_dialog.password_unchanged"));
        m_rtspPasswordEdit->setPlaceholderText(tr("add_camera_dialog.password_unchanged"));
    }
    
    m_nameEdit->setText(info.name);
    m_groupCombo->setCurrentText(info.group);
    m_recordCheck->setChecked(info.recordEnabled);
    m_analysisCheck->setChecked(info.analysisEnabled);
    m_captureIntervalSpin->setValue(info.captureIntervalSeconds);
    m_modelEdit->setText(info.model);
    m_serialNumberEdit->setText(info.serialNumber);
    m_manufacturerEdit->setText(info.manufacturer);
    
    int typeIndex = m_typeCombo->findData(static_cast<int>(info.type));
    if (typeIndex >= 0) {
        m_typeCombo->setCurrentIndex(typeIndex);
    }
    
    if (info.type == CameraType::ONVIF) {
        m_ipEdit->setText(info.ip);
        m_onvifPortSpin->setValue(info.port > 0 ? info.port : 80);
        m_usernameEdit->setText(info.username);
        m_passwordEdit->setText(info.password);
        m_onvifPathEdit->setText(info.onvifPath.isEmpty() ? "/onvif/device_service" : info.onvifPath);
        m_mainRtspUrlDisplay->setText(info.rtspUrl);
        m_subRtspUrlDisplay->setText(info.rtspUrlSub);
        m_mainRtspUrl = info.rtspUrl;
        m_subRtspUrl = info.rtspUrlSub;
    } else if (info.type == CameraType::RTSP) {
        m_rtspMainUrlEdit->setText(info.rtspUrl);
        m_rtspSubUrlEdit->setText(info.rtspUrlSub);
        m_rtspUsernameEdit->setText(info.username);
        m_rtspPasswordEdit->setText(info.password);
    }
    
    updateFieldsVisibility();
    setWindowTitle(tr("add_camera_dialog.edit_camera"));
}
