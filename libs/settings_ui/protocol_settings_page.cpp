#include "protocol_settings_page.h"
#include "app_settings.h"
#include "engine_client.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDebug>
#include <QFormLayout>
#include <QGroupBox>
#include <QUrl>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QHBoxLayout>
#include <QSpinBox>
#include <QUrlQuery>
#include <QVBoxLayout>

ProtocolSettingsPage::ProtocolSettingsPage(QWidget* parent)
    : SettingsPage(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(15);

    // --- Discovery ---
    QGroupBox* discoveryGroup = createGroup(tr("protocol_settings_page.device_discovery"), this);
    auto* discoveryForm = new QFormLayout(discoveryGroup);
    discoveryForm->setContentsMargins(15, 20, 15, 15);
    discoveryForm->setSpacing(10);

    m_onvifCheck = new QCheckBox(tr("protocol_settings_page.discovery_onvif"), discoveryGroup);
    m_mdnsCheck = new QCheckBox(tr("protocol_settings_page.discovery_mdns"), discoveryGroup);
    m_ssdpCheck = new QCheckBox(tr("protocol_settings_page.discovery_ssdp"), discoveryGroup);
    auto* protocolColumn = new QVBoxLayout();
    protocolColumn->setSpacing(6);
    protocolColumn->addWidget(m_onvifCheck);
    protocolColumn->addWidget(m_mdnsCheck);
    protocolColumn->addWidget(m_ssdpCheck);
    discoveryForm->addRow(tr("protocol_settings_page.search_with_label"), protocolColumn);

    m_discoveryTimeoutSpin = new QSpinBox(discoveryGroup);
    m_discoveryTimeoutSpin->setRange(2, 30);
    m_discoveryTimeoutSpin->setSuffix(tr("protocol_settings_page.seconds_suffix"));
    discoveryForm->addRow(tr("protocol_settings_page.search_duration_label"), m_discoveryTimeoutSpin);

    discoveryForm->addRow(QString(), createHint(
        tr("protocol_settings_page.discovery_hint"),
        discoveryGroup));

    layout->addWidget(discoveryGroup);

    // --- ONVIF defaults ---
    QGroupBox* onvifGroup = createGroup(tr("protocol_settings_page.onvif_defaults"), this);
    auto* onvifForm = new QFormLayout(onvifGroup);
    onvifForm->setContentsMargins(15, 20, 15, 15);
    onvifForm->setSpacing(10);

    m_cameraUsernameEdit = new QLineEdit(onvifGroup);
    m_cameraUsernameEdit->setMaxLength(64);
    m_cameraUsernameEdit->setPlaceholderText("root");
    onvifForm->addRow(tr("protocol_settings_page.default_camera_username_label"), m_cameraUsernameEdit);

    m_onvifPortSpin = new QSpinBox(onvifGroup);
    m_onvifPortSpin->setRange(1, 65535);
    onvifForm->addRow(tr("protocol_settings_page.default_onvif_port_label"), m_onvifPortSpin);

    onvifForm->addRow(QString(), createHint(
        tr("protocol_settings_page.onvif_defaults_hint"),
        onvifGroup));

    layout->addWidget(onvifGroup);

    // --- RTSP ---
    QGroupBox* rtspGroup = createGroup(tr("protocol_settings_page.rtsp_streaming"), this);
    auto* rtspForm = new QFormLayout(rtspGroup);
    rtspForm->setContentsMargins(15, 20, 15, 15);
    rtspForm->setSpacing(10);

    m_rtspTransportCombo = new QComboBox(rtspGroup);
    m_rtspTransportCombo->addItem(tr("protocol_settings_page.transport_tcp"), "tcp");
    m_rtspTransportCombo->addItem(tr("protocol_settings_page.transport_udp"), "udp");
    m_rtspTransportCombo->setToolTip(tr("protocol_settings_page.transport_hint"));
    rtspForm->addRow(tr("protocol_settings_page.transport_label"), m_rtspTransportCombo);

    m_rtspTimeoutSpin = new QSpinBox(rtspGroup);
    m_rtspTimeoutSpin->setRange(2, 30);
    m_rtspTimeoutSpin->setSuffix(tr("protocol_settings_page.seconds_suffix"));
    m_rtspTimeoutSpin->setToolTip(tr("protocol_settings_page.timeout_hint"));
    rtspForm->addRow(tr("protocol_settings_page.connection_timeout_label"), m_rtspTimeoutSpin);

    rtspForm->addRow(QString(), createHint(
        tr("protocol_settings_page.rtsp_hint"),
        rtspGroup));

    layout->addWidget(rtspGroup);

    // --- Engine access ---
    QGroupBox* engineGroup = createGroup(tr("protocol_settings_page.engine_access"), this);
    auto* engineForm = new QFormLayout(engineGroup);
    engineForm->setContentsMargins(15, 20, 15, 15);
    engineForm->setSpacing(10);

    m_apiPortSpin = new QSpinBox(engineGroup);
    m_apiPortSpin->setRange(1, 65535);
    engineForm->addRow(tr("protocol_settings_page.api_port_label"), m_apiPortSpin);

    m_allowRemoteCheck = new QCheckBox(tr("protocol_settings_page.allow_remote"), engineGroup);
    engineForm->addRow(QString(), m_allowRemoteCheck);

    m_engineStateLabel = new QLabel(engineGroup);
    m_engineStateLabel->setWordWrap(true);
    m_engineStateLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    engineForm->addRow(tr("protocol_settings_page.engine_now_label"), m_engineStateLabel);

    engineForm->addRow(QString(), createHint(
        tr("protocol_settings_page.engine_access_hint"),
        engineGroup));

    layout->addWidget(engineGroup);

    // --- 이벤트 알림 (웹훅) ---
    QGroupBox* webhookGroup = createGroup(tr("protocol_settings_page.webhook_group"), this);
    auto* webhookForm = new QFormLayout(webhookGroup);
    webhookForm->setContentsMargins(15, 20, 15, 15);
    webhookForm->setSpacing(10);
    m_webhookEdit = new QLineEdit(webhookGroup);
    m_webhookEdit->setPlaceholderText(tr("protocol_settings_page.webhook_placeholder"));
    m_webhookTestBtn = new QPushButton(tr("protocol_settings_page.webhook_test"), webhookGroup);
    auto* webhookUrlRow = new QHBoxLayout();
    webhookUrlRow->addWidget(m_webhookEdit, 1);
    webhookUrlRow->addWidget(m_webhookTestBtn);
    webhookForm->addRow(tr("protocol_settings_page.webhook_url_label"), webhookUrlRow);
    m_webhookTestLabel = new QLabel(webhookGroup);
    m_webhookTestLabel->setWordWrap(true);
    m_webhookTestLabel->setVisible(false);
    webhookForm->addRow(QString(), m_webhookTestLabel);
    connect(m_webhookTestBtn, &QPushButton::clicked, this, &ProtocolSettingsPage::onWebhookTest);
    m_webhookSecretEdit = new QLineEdit(webhookGroup);
    m_webhookSecretEdit->setObjectName("webhookSecret");
    m_webhookSecretEdit->setEchoMode(QLineEdit::Password);
    m_webhookSecretEdit->setMaxLength(200);
    m_webhookSecretEdit->setPlaceholderText(tr("protocol_settings_page.webhook_secret_placeholder"));
    webhookForm->addRow(tr("protocol_settings_page.webhook_secret_label"), m_webhookSecretEdit);
    connect(m_webhookSecretEdit, &QLineEdit::textChanged, this, &SettingsPage::changed);
    m_webhookLevelCombo = new QComboBox(webhookGroup);
    m_webhookLevelCombo->addItem(tr("protocol_settings_page.webhook_level_alerts"), QString("alerts"));
    m_webhookLevelCombo->addItem(tr("protocol_settings_page.webhook_level_all"), QString("all"));
    webhookForm->addRow(tr("protocol_settings_page.webhook_level_label"), m_webhookLevelCombo);
    m_webhookStateLabel = new QLabel(webhookGroup);
    m_webhookStateLabel->setWordWrap(true);
    m_webhookStateLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    webhookForm->addRow(tr("protocol_settings_page.webhook_state_label"), m_webhookStateLabel);
    webhookForm->addRow(QString(), createHint(tr("protocol_settings_page.webhook_hint"), webhookGroup));
    layout->addWidget(webhookGroup);
    connect(m_webhookEdit, &QLineEdit::textChanged, this, &SettingsPage::changed);
    connect(m_webhookLevelCombo, &QComboBox::currentIndexChanged, this, &SettingsPage::changed);
    layout->addStretch();

    connect(m_onvifCheck, &QCheckBox::toggled, this, &SettingsPage::changed);
    connect(m_mdnsCheck, &QCheckBox::toggled, this, &SettingsPage::changed);
    connect(m_ssdpCheck, &QCheckBox::toggled, this, &SettingsPage::changed);
    connect(m_discoveryTimeoutSpin, &QSpinBox::valueChanged, this, &SettingsPage::changed);
    connect(m_cameraUsernameEdit, &QLineEdit::textEdited, this, &SettingsPage::changed);
    connect(m_onvifPortSpin, &QSpinBox::valueChanged, this, &SettingsPage::changed);
    connect(m_rtspTransportCombo, &QComboBox::currentIndexChanged, this, &SettingsPage::changed);
    connect(m_rtspTimeoutSpin, &QSpinBox::valueChanged, this, &SettingsPage::changed);
    connect(m_apiPortSpin, &QSpinBox::valueChanged, this, &SettingsPage::changed);
    connect(m_allowRemoteCheck, &QCheckBox::toggled, this, &SettingsPage::changed);
}

void ProtocolSettingsPage::setEngineClient(EngineClient* client) {
    m_client = client;
    refreshEngineState();
}

void ProtocolSettingsPage::refreshEngineState() {
    const int serial = ++m_requestSerial;
    if (!m_client || !m_client->isConnected()) {
        m_engineStateLabel->setText(tr("protocol_settings_page.engine_state_unknown"));
        m_webhookStateLabel->setText(tr("protocol_settings_page.engine_state_unknown"));
        return;
    }
    m_client->get("/system/status", QUrlQuery(), this, [this, serial](const ApiResult& result) {
        if (serial != m_requestSerial) {
            return;
        }
        // 웹훅: 엔진이 시작한 뒤로 보낸 수와 실패한 수.
        const QJsonObject hook = result.body.value("webhook").toObject();
        if (!result.ok || hook.isEmpty()) {
            m_webhookStateLabel->setText(tr("protocol_settings_page.engine_state_unknown"));
        } else if (!hook.value("enabled").toBool()) {
            m_webhookStateLabel->setText(tr("protocol_settings_page.webhook_state_off"));
        } else {
            QString hookText = tr("protocol_settings_page.webhook_state")
                                   .arg(hook.value("sent").toInteger()).arg(hook.value("failed").toInteger());
            if (hook.value("waiting").toInteger() > 0) {
                hookText += QLatin1Char(' ') + tr("protocol_settings_page.webhook_state_waiting").arg(hook.value("waiting").toInteger());
            }
            if (hook.value("dropped").toInteger() > 0) {
                hookText += QLatin1Char(' ') + tr("protocol_settings_page.webhook_state_dropped").arg(hook.value("dropped").toInteger());
            }
            if (!hook.value("lastError").toString().isEmpty()) {
                hookText += QLatin1Char('\n') + tr("protocol_settings_page.webhook_state_error").arg(hook.value("lastError").toString());
            }
            m_webhookStateLabel->setText(hookText);
        }
        const QJsonObject api = result.body.value("api").toObject();
        if (!result.ok || api.isEmpty()) {
            qWarning() << "Network settings: cannot read the engine status:" << result.errorCode << result.errorMessage;
            m_engineStateLabel->setText(tr("protocol_settings_page.engine_state_unknown"));
            return;
        }
        // 엔진이 지금 돌고 있는 값이다. 저장만 하고 엔진을 다시 시작하지 않았으면 위 칸과 다르다.
        const int port = api.value("port").toInt();
        const QString firewall = api.value("firewall").toString();
        QString text;
        if (!api.value("allowRemote").toBool()) {
            text = tr("protocol_settings_page.engine_state_local").arg(port);
        } else if (firewall == "open") {
            text = tr("protocol_settings_page.engine_state_remote_open").arg(port);
        } else if (firewall == "missing") {
            text = tr("protocol_settings_page.engine_state_remote_blocked").arg(port);
        } else {
            text = tr("protocol_settings_page.engine_state_remote").arg(port);
        }
        if (api.value("allowRemote").toBool() && !api.value("requireAuth").toBool()) {
            text += QLatin1Char('\n') + tr("protocol_settings_page.engine_state_no_auth");
        }
        m_engineStateLabel->setText(text);
        qInfo().noquote() << QString("Network settings: the engine runs on port %1, remote %2, firewall %3")
                                 .arg(port).arg(api.value("allowRemote").toBool() ? "on" : "off", firewall);
    });
}

void ProtocolSettingsPage::onWebhookTest() {
    const QString url = m_webhookEdit->text().trimmed();
    const QUrl parsed(url);
    m_webhookTestLabel->setVisible(true);
    if (url.isEmpty()) {
        m_webhookTestLabel->setText(tr("protocol_settings_page.webhook_test_no_url"));
        return;
    }
    if (!parsed.isValid() || parsed.host().isEmpty() || (parsed.scheme() != "http" && parsed.scheme() != "https")) {
        m_webhookTestLabel->setText(tr("protocol_settings_page.webhook_invalid_url"));
        return;
    }
    if (!m_client || !m_client->isConnected()) {
        m_webhookTestLabel->setText(tr("protocol_settings_page.engine_state_unknown"));
        return;
    }
    m_webhookTestBtn->setEnabled(false);
    m_webhookTestLabel->setText(tr("protocol_settings_page.webhook_testing"));
    // 엔진이 받는 쪽의 답을 10초까지 기다리므로 그보다 길게 기다린다.
    // 서명 키도 저장 전의 입력값으로 시험한다.
    m_client->post("/notify/test", QJsonObject{{"url", url}, {"secret", m_webhookSecretEdit->text().trimmed()}}, this, [this](const ApiResult& result) {
        m_webhookTestBtn->setEnabled(true);
        QString text;
        if (!result.ok) {
            text = tr("protocol_settings_page.webhook_test_failed").arg(result.errorMessage.isEmpty() ? result.errorCode : result.errorMessage);
        } else if (result.body.value("ok").toBool()) {
            text = tr("protocol_settings_page.webhook_test_ok").arg(result.body.value("httpStatus").toInt());
        } else {
            text = tr("protocol_settings_page.webhook_test_failed").arg(result.body.value("error").toString());
        }
        m_webhookTestLabel->setText(text);
        qInfo().noquote() << "Network settings: webhook test:" << text;
    }, 20000);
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
    m_apiPortSpin->setValue(settings.apiPort());
    m_allowRemoteCheck->setChecked(settings.apiAllowRemote());
    m_webhookEdit->setText(settings.webhookUrl());
    m_webhookLevelCombo->setCurrentIndex(qMax(0, m_webhookLevelCombo->findData(settings.webhookLevel())));
    m_webhookSecretEdit->setText(settings.webhookSecret());
    refreshEngineState();
}

bool ProtocolSettingsPage::validate(QString* error) {
    if (!m_onvifCheck->isChecked() && !m_mdnsCheck->isChecked() && !m_ssdpCheck->isChecked()) {
        *error = tr("protocol_settings_page.no_protocol_selected");
        return false;
    }
    const QString hook = m_webhookEdit->text().trimmed();
    if (!hook.isEmpty()) {
        const QUrl url(hook);
        if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "http" && url.scheme() != "https")) {
            *error = tr("protocol_settings_page.webhook_invalid_url");
            return false;
        }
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
    settings.setApiPort(m_apiPortSpin->value());
    settings.setApiAllowRemote(m_allowRemoteCheck->isChecked());
    settings.setWebhookUrl(m_webhookEdit->text());
    settings.setWebhookLevel(m_webhookLevelCombo->currentData().toString());
    settings.setWebhookSecret(m_webhookSecretEdit->text());
}
