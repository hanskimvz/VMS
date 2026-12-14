#include "analysis_settings_page.h"
#include "app_settings.h"
#include "engine_client.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

AnalysisSettingsPage::AnalysisSettingsPage(QWidget* parent)
    : SettingsPage(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(15);

    // --- 주기 캡처 ---
    QGroupBox* captureGroup = createGroup(tr("analysis_settings_page.capture_group"), this);
    auto* captureForm = new QFormLayout(captureGroup);
    captureForm->setContentsMargins(15, 20, 15, 15);
    captureForm->setSpacing(10);

    m_captureCheck = new QCheckBox(tr("analysis_settings_page.capture_enabled"), captureGroup);
    captureForm->addRow(QString(), m_captureCheck);
    m_intervalSpin = new QSpinBox(captureGroup);
    m_intervalSpin->setRange(5, 3600);
    m_intervalSpin->setSuffix(tr("analysis_settings_page.seconds_suffix"));
    captureForm->addRow(tr("analysis_settings_page.interval_label"), m_intervalSpin);
    m_skipCheck = new QCheckBox(tr("analysis_settings_page.skip_unchanged"), captureGroup);
    captureForm->addRow(QString(), m_skipCheck);
    m_keepSpin = new QSpinBox(captureGroup);
    m_keepSpin->setRange(1, 1440);
    m_keepSpin->setSuffix(tr("analysis_settings_page.minutes_suffix"));
    captureForm->addRow(tr("analysis_settings_page.keep_label"), m_keepSpin);
    m_retentionSpin = new QSpinBox(captureGroup);
    m_retentionSpin->setRange(1, 3650);
    m_retentionSpin->setSuffix(tr("analysis_settings_page.days_suffix"));
    captureForm->addRow(tr("analysis_settings_page.retention_label"), m_retentionSpin);
    captureForm->addRow(QString(), createHint(tr("analysis_settings_page.capture_hint"), captureGroup));
    m_captureStatus = new QLabel("-", captureGroup);
    captureForm->addRow(tr("analysis_settings_page.status_label"), m_captureStatus);
    layout->addWidget(captureGroup);

    // --- Analyzer ---
    QGroupBox* analyzerGroup = createGroup(tr("analysis_settings_page.analyzer_group"), this);
    auto* analyzerForm = new QFormLayout(analyzerGroup);
    analyzerForm->setContentsMargins(15, 20, 15, 15);
    analyzerForm->setSpacing(10);

    m_analyzerEdit = new QLineEdit(analyzerGroup);
    m_analyzerEdit->setPlaceholderText("http://127.0.0.1:8700");
    analyzerForm->addRow(tr("analysis_settings_page.analyzer_url_label"), m_analyzerEdit);
    analyzerForm->addRow(QString(), createHint(tr("analysis_settings_page.analyzer_hint"), analyzerGroup));
    // 같은 카메라의 같은 AI 이벤트가 이 시간 안에 다시 나오면 한 상황으로 본다 (0 = 모두 남긴다).
    m_eventRepeatSpin = new QSpinBox(analyzerGroup);
    m_eventRepeatSpin->setRange(0, 3600);
    m_eventRepeatSpin->setSingleStep(30);
    m_eventRepeatSpin->setSuffix(tr("analysis_settings_page.seconds_suffix"));
    m_eventRepeatSpin->setSpecialValueText(tr("analysis_settings_page.event_repeat_off"));
    analyzerForm->addRow(tr("analysis_settings_page.event_repeat_label"), m_eventRepeatSpin);
    analyzerForm->addRow(QString(), createHint(tr("analysis_settings_page.event_repeat_hint"), analyzerGroup));
    m_analyzerStatus = new QLabel("-", analyzerGroup);
    m_analyzerStatus->setWordWrap(true);
    analyzerForm->addRow(tr("analysis_settings_page.status_label"), m_analyzerStatus);
    // Analyzer 서비스가 스스로 알려 주는 상태 (GET /v1/health: 모델이 준비됐는지 등). 엔진이 30초마다 읽는다.
    m_analyzerHealth = new QLabel("-", analyzerGroup);
    m_analyzerHealth->setWordWrap(true);
    analyzerForm->addRow(tr("analysis_settings_page.health_label"), m_analyzerHealth);
    layout->addWidget(analyzerGroup);
    layout->addStretch();

    connect(m_captureCheck, &QCheckBox::toggled, this, &SettingsPage::changed);
    connect(m_intervalSpin, &QSpinBox::valueChanged, this, &SettingsPage::changed);
    connect(m_retentionSpin, &QSpinBox::valueChanged, this, &SettingsPage::changed);
    connect(m_skipCheck, &QCheckBox::toggled, this, &SettingsPage::changed);
    connect(m_skipCheck, &QCheckBox::toggled, m_keepSpin, &QSpinBox::setEnabled);
    connect(m_keepSpin, &QSpinBox::valueChanged, this, &SettingsPage::changed);
    connect(m_analyzerEdit, &QLineEdit::textEdited, this, &SettingsPage::changed);
    connect(m_eventRepeatSpin, &QSpinBox::valueChanged, this, &SettingsPage::changed);

    m_statusTimer.setInterval(5000);
    connect(&m_statusTimer, &QTimer::timeout, this, &AnalysisSettingsPage::refreshStatus);
}

void AnalysisSettingsPage::setEngineClient(EngineClient* client) {
    m_client = client;
    if (client) {
        connect(client, &EngineClient::connected, this, &AnalysisSettingsPage::refreshStatus);
    }
}

void AnalysisSettingsPage::load(const AppSettings& settings) {
    m_captureCheck->setChecked(settings.captureEnabled());
    m_intervalSpin->setValue(settings.captureIntervalSeconds());
    m_retentionSpin->setValue(settings.captureRetentionDays());
    m_skipCheck->setChecked(settings.skipUnchanged());
    m_keepSpin->setValue(qMax(1, settings.unchangedKeepSeconds() / 60));
    m_keepSpin->setEnabled(settings.skipUnchanged());
    m_analyzerEdit->setText(settings.analyzerUrl());
    m_eventRepeatSpin->setValue(settings.eventRepeatSeconds());
}

bool AnalysisSettingsPage::validate(QString* error) {
    const QString text = m_analyzerEdit->text().trimmed();
    if (!text.isEmpty()) {
        const QUrl url(text);
        if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "http" && url.scheme() != "https")) {
            *error = tr("analysis_settings_page.invalid_analyzer_url");
            return false;
        }
    }
    return true;
}

void AnalysisSettingsPage::save(AppSettings& settings) {
    settings.setCaptureEnabled(m_captureCheck->isChecked());
    settings.setCaptureIntervalSeconds(m_intervalSpin->value());
    settings.setCaptureRetentionDays(m_retentionSpin->value());
    settings.setSkipUnchanged(m_skipCheck->isChecked());
    // 화면은 분 단위다. 분으로 나타낼 수 없는 값(API 로 넣은 90초 등)을 건드리지 않았으면 그대로 둔다.
    if (m_keepSpin->value() != qMax(1, settings.unchangedKeepSeconds() / 60)) {
        settings.setUnchangedKeepSeconds(m_keepSpin->value() * 60);
    }
    settings.setAnalyzerUrl(m_analyzerEdit->text().trimmed());
    settings.setEventRepeatSeconds(m_eventRepeatSpin->value());
}

void AnalysisSettingsPage::showEvent(QShowEvent* event) {
    SettingsPage::showEvent(event);
    refreshStatus();
    m_statusTimer.start();
}

void AnalysisSettingsPage::hideEvent(QHideEvent* event) {
    m_statusTimer.stop();
    SettingsPage::hideEvent(event);
}

void AnalysisSettingsPage::refreshStatus() {
    if (!m_client || !m_client->isConnected() || !isVisible()) {
        return;
    }
    m_client->get("/system/status", QUrlQuery(), this, [this](const ApiResult& result) {
        if (!result.ok) {
            return;
        }
        const QJsonObject capture = result.body.value("capture").toObject();
        m_captureStatus->setText(capture.value("enabled").toBool()
            ? tr("analysis_settings_page.capture_status_on")
                  .arg(capture.value("intervalSeconds").toInt())
                  .arg(capture.value("stored").toInt())
                  .arg(capture.value("failed").toInt())
                  .arg(capture.value("unchanged").toInt())
            : tr("analysis_settings_page.capture_status_off").arg(capture.value("stored").toInt()));

        const QJsonObject analyzer = result.body.value("analyzer").toObject();
        const QString state = analyzer.value("state").toString();
        QString text;
        if (state == "off") {
            text = tr("analysis_settings_page.analyzer_status_off");
        } else if (state == "unreachable") {
            text = tr("analysis_settings_page.analyzer_status_unreachable").arg(analyzer.value("lastError").toString());
        } else if (state == "idle") {
            // 주소는 있지만 아직 한 번도 보내지 않았다: 연결되는지는 모른다.
            text = tr("analysis_settings_page.analyzer_status_idle");
        } else {
            text = tr("analysis_settings_page.analyzer_status_ok");
        }
        text += "  " + tr("analysis_settings_page.analyzer_counts")
                           .arg(analyzer.value("queued").toInt())
                           .arg(analyzer.value("analyzed").toInt())
                           .arg(analyzer.value("failed").toInt());
        m_analyzerStatus->setText(text);

        const QJsonObject health = analyzer.value("health").toObject();
        const QString status = health.value("status").toString();
        QString healthText = "-";
        if (state == "off") {
            healthText = "-";
        } else if (status.isEmpty()) {
            healthText = tr("analysis_settings_page.health_checking");
        } else if (status == "ok") {
            healthText = tr("analysis_settings_page.health_ok").arg(health.value("vlm").toString());
        } else if (status == "model_missing") {
            QStringList missing;
            const QJsonArray names = health.value("missing").toArray();
            for (const QJsonValue& name : names) {
                missing << name.toString();
            }
            healthText = tr("analysis_settings_page.health_model_missing").arg(missing.join(", "));
        } else if (status == "ollama_unreachable") {
            healthText = tr("analysis_settings_page.health_ollama_unreachable");
        } else if (status == "unreachable") {
            healthText = tr("analysis_settings_page.health_unreachable").arg(health.value("error").toString());
        } else {
            healthText = status;   // Analyzer 가 준, 이 화면이 모르는 상태
        }
        m_analyzerHealth->setText(healthText);
    });
}
