#include "engine_settings_mirror.h"

#include <QDebug>
#include <QUrlQuery>

#include "app_settings.h"
#include "engine_client.h"

EngineSettingsMirror::EngineSettingsMirror(EngineClient* client, QObject* parent)
    : QObject(parent)
    , m_client(client)
{
    connect(m_client, &EngineClient::connected, this, [this]() {
        m_client->get("/settings", QUrlQuery(), this, [this](const ApiResult& result) {
            if (!result.ok) {
                qWarning() << "Engine settings: cannot read them, this PC's settings.ini is used instead:"
                           << result.errorCode << result.errorMessage;
                return;
            }
            apply(result.body);
        });
    });
    connect(m_client, &EngineClient::eventReceived, this, [this](const QString& type, const QJsonObject& data) {
        if (type == "settings.changed") {
            apply(data.value("settings").toObject());
        }
    });
}

EngineSettingsMirror::~EngineSettingsMirror() {
    AppSettings::setEngineValues(QJsonObject());
}

void EngineSettingsMirror::apply(const QJsonObject& engineSettings) {
    if (engineSettings.isEmpty()) {
        return;
    }
    AppSettings::setEngineValues(engineSettings);
    qInfo().noquote() << QString("Engine settings: using the engine's values (system name '%1', RTSP %2)")
                             .arg(AppSettings().systemName(), AppSettings().rtspTransport());
    emit updated();
}
