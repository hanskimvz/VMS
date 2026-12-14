#include "engine_status_page.h"
#include "engine_client.h"

#include <QDebug>
#include <QDir>
#include <QFormLayout>
#include <QGroupBox>
#include <QJsonObject>
#include <QLabel>
#include <QTimer>
#include <QUrlQuery>
#include <QVBoxLayout>

EngineStatusPage::EngineStatusPage(QWidget* parent)
    : SettingsPage(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(15);

    const auto makeForm = [this, layout](const QString& title) {
        QGroupBox* group = createGroup(title, this);
        auto* form = new QFormLayout(group);
        form->setContentsMargins(15, 20, 15, 15);
        form->setSpacing(10);
        layout->addWidget(group);
        return form;
    };

    QFormLayout* engineForm = makeForm(tr("engine_status_page.engine"));
    addRow(engineForm, "address", tr("engine_status_page.address_label"));
    addRow(engineForm, "state", tr("engine_status_page.state_label"));
    addRow(engineForm, "version", tr("engine_status_page.version_label"));
    addRow(engineForm, "uptime", tr("engine_status_page.uptime_label"));
    addRow(engineForm, "mode", tr("engine_status_page.mode_label"));
    addRow(engineForm, "access", tr("engine_status_page.access_label"));

    QFormLayout* workForm = makeForm(tr("engine_status_page.activity"));
    addRow(workForm, "cameras", tr("engine_status_page.cameras_label"));
    addRow(workForm, "recording", tr("engine_status_page.recording_label"));
    addRow(workForm, "live", tr("engine_status_page.live_label"));
    addRow(workForm, "playback", tr("engine_status_page.playback_label"));
    addRow(workForm, "clients", tr("engine_status_page.clients_label"));

    QFormLayout* dataForm = makeForm(tr("engine_status_page.data"));
    addRow(dataForm, "storage", tr("engine_status_page.storage_label"));
    addRow(dataForm, "database", tr("engine_status_page.database_label"));
    addRow(dataForm, "log", tr("engine_status_page.log_label"));
    dataForm->addRow(QString(), createHint(tr("engine_status_page.data_hint"), this));

    layout->addStretch();

    m_timer = new QTimer(this);
    m_timer->setInterval(2000);
    connect(m_timer, &QTimer::timeout, this, &EngineStatusPage::refresh);
    showOffline();
}

QLabel* EngineStatusPage::addRow(QFormLayout* form, const QString& key, const QString& title) {
    auto* value = new QLabel(form->parentWidget());
    value->setWordWrap(true);
    value->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addRow(title, value);
    m_values.insert(key, value);
    return value;
}

void EngineStatusPage::setValue(const QString& key, const QString& text) {
    if (QLabel* label = m_values.value(key)) {
        label->setText(text);
    }
}

void EngineStatusPage::setEngineClient(EngineClient* client) {
    m_client = client;
    connect(m_client, &EngineClient::stateChanged, this, [this]() {
        ++m_requestSerial;   // 끊기기 전에 보낸 요청의 답은 버린다
        m_waiting = false;
        refresh();
    });
    refresh();
}

void EngineStatusPage::load(const AppSettings&) {
}

void EngineStatusPage::save(AppSettings&) {
}

void EngineStatusPage::showEvent(QShowEvent* event) {
    SettingsPage::showEvent(event);
    refresh();
    m_timer->start();
}

void EngineStatusPage::hideEvent(QHideEvent* event) {
    SettingsPage::hideEvent(event);
    m_timer->stop();   // 보이지 않는 동안에는 엔진에 묻지 않는다
}

QString EngineStatusPage::uptimeText(qint64 seconds) {
    const qint64 days = seconds / 86400;
    const QString clock = QString("%1:%2:%3")
        .arg((seconds % 86400) / 3600, 2, 10, QLatin1Char('0'))
        .arg((seconds % 3600) / 60, 2, 10, QLatin1Char('0'))
        .arg(seconds % 60, 2, 10, QLatin1Char('0'));
    return days > 0 ? tr("engine_status_page.uptime_days").arg(days).arg(clock) : clock;
}

void EngineStatusPage::showOffline() {
    setValue("address", m_client ? m_client->serverUrl().toString() : QString());
    setValue("state", tr("engine_status_page.state_offline"));
    for (auto it = m_values.constBegin(); it != m_values.constEnd(); ++it) {
        if (it.key() != "address" && it.key() != "state") {
            it.value()->setText(QStringLiteral("-"));
        }
    }
}

void EngineStatusPage::refresh() {
    if (!m_client || !m_client->isConnected()) {
        showOffline();
        return;
    }
    if (m_waiting) {
        return;
    }
    m_waiting = true;
    const int serial = ++m_requestSerial;
    m_client->get("/system/status", QUrlQuery(), this, [this, serial](const ApiResult& result) {
        if (serial != m_requestSerial) {
            return;
        }
        m_waiting = false;
        if (!result.ok) {
            qWarning() << "Engine status: cannot read the status:" << result.errorCode << result.errorMessage;
            showOffline();
            setValue("state", tr("engine_status_page.state_error").arg(result.errorCode, result.errorMessage));
            return;
        }
        showStatus(result.body);
    });
}

void EngineStatusPage::showStatus(const QJsonObject& status) {
    const QJsonObject api = status.value("api").toObject();
    setValue("address", m_client->serverUrl().toString());
    setValue("state", tr("engine_status_page.state_connected"));
    setValue("version", status.value("version").toString());
    setValue("uptime", uptimeText(qint64(status.value("uptimeSec").toDouble())));
    setValue("mode", status.value("service").toBool() ? tr("engine_status_page.mode_service")
                                                      : tr("engine_status_page.mode_console"));
    setValue("access", api.value("allowRemote").toBool()
                           ? tr("engine_status_page.access_remote").arg(api.value("port").toInt())
                           : tr("engine_status_page.access_local").arg(api.value("port").toInt()));

    setValue("cameras", QString::number(status.value("cameraCount").toInt()));
    setValue("recording", status.value("recordingEnabled").toBool(true)
                              ? tr("engine_status_page.recording_value").arg(status.value("recordingSessions").toInt())
                              : tr("engine_status_page.recording_off"));
    setValue("live", tr("engine_status_page.live_value")
                         .arg(status.value("liveClients").toInt())
                         .arg(status.value("liveSessions").toInt()));
    setValue("playback", QString::number(status.value("playbackSessions").toInt()));
    setValue("clients", tr("engine_status_page.clients_value")
                            .arg(status.value("clients").toInt())
                            .arg(status.value("sessions").toInt()));

    setValue("storage", QDir::toNativeSeparators(status.value("storageRoot").toString()));
    setValue("database", QDir::toNativeSeparators(status.value("database").toString()));
    setValue("log", QDir::toNativeSeparators(status.value("logFile").toString()));

    if (!m_logged) {
        m_logged = true;
        qInfo().noquote() << QString("Engine status: version %1, up %2 s, %3 cameras, %4 recording, %5 live viewers, %6")
                                 .arg(status.value("version").toString())
                                 .arg(qint64(status.value("uptimeSec").toDouble()))
                                 .arg(status.value("cameraCount").toInt())
                                 .arg(status.value("recordingSessions").toInt())
                                 .arg(status.value("liveClients").toInt())
                                 .arg(status.value("service").toBool() ? "service" : "console");
    }
}
