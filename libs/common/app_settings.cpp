#include "app_settings.h"

#include <QDir>
#include <QMutex>
#include <QMutexLocker>
#include <QStandardPaths>
#include <QUrl>

namespace {

// 그룹 이름으로 "general" 은 쓰지 않는다. Qt 의 INI 형식에서 [General] 은 그룹 없는 키의 자리라 [%General] 로 기록되어 손으로 고치기 헷갈린다.
const char kSystemName[]      = "app/systemName";
const char kLanguage[]        = "app/language";
const char kStartMaximized[]  = "app/startMaximized";
const char kRequireLogin[]    = "app/requireLogin";

const char kStorageRoot[]     = "storage/root";
const char kSegmentSeconds[]  = "storage/segmentSeconds";
const char kQuotaGb[]         = "storage/quotaGb";
const char kMinFreeGb[]       = "storage/minFreeGb";
const char kRetentionDays[]   = "storage/retentionDays";
const char kOverwriteOldest[] = "storage/overwriteOldest";

const char kCaptureEnabled[]  = "analysis/captureEnabled";
const char kCaptureInterval[] = "analysis/captureIntervalSeconds";
const char kCaptureRetention[] = "analysis/retentionDays";
const char kSkipUnchanged[]   = "analysis/skipUnchanged";
const char kUnchangedKeep[]   = "analysis/unchangedKeepSeconds";
const char kAnalyzerUrl[]     = "analysis/analyzerUrl";
const char kEventRepeat[]     = "analysis/eventRepeatSeconds";
const char kWebhookUrl[]      = "notify/webhookUrl";
const char kWebhookLevel[]    = "notify/webhookLevel";
const char kWebhookSecret[]   = "notify/webhookSecret";

const char kOnvifDiscovery[]  = "network/onvifDiscovery";
const char kMdnsDiscovery[]   = "network/mdnsDiscovery";
const char kSsdpDiscovery[]   = "network/ssdpDiscovery";
const char kDiscoveryTimeout[] = "network/discoveryTimeoutMs";
const char kCameraUsername[]  = "network/defaultCameraUsername";
const char kOnvifPort[]       = "network/defaultOnvifPort";
const char kRtspTransport[]   = "network/rtspTransport";
const char kRtspTimeout[]     = "network/rtspTimeoutMs";

const char kApiPort[]         = "api/port";
const char kApiAllowRemote[]  = "api/allowRemote";
const char kFirewallRulePort[] = "api/firewallRulePort";

const char kEngineUrl[]       = "client/engineUrl";

} // namespace

AppSettings::AppSettings(Mode mode)
    : m_settings(filePath(), QSettings::IniFormat)
    , m_detached(mode == Detached)
{
    if (m_detached) {
        const QStringList keys = m_settings.allKeys();
        for (const QString& key : keys) {
            m_values.insert(key, m_settings.value(key));
        }
    }
}

namespace {
// 엔진에서 받은 값 (클라이언트 프로세스에서만 채워진다). 키는 settings.ini 의 키("network/rtspTransport").
QMutex g_engineValuesMutex;
QHash<QString, QVariant> g_engineValues;
}

QVariant AppSettings::read(const char* key, const QVariant& fallback) const {
    if (m_detached) {
        return m_values.value(QLatin1String(key), fallback);
    }
    {
        QMutexLocker locker(&g_engineValuesMutex);
        if (!g_engineValues.isEmpty()) {
            const auto found = g_engineValues.constFind(QLatin1String(key));
            if (found != g_engineValues.constEnd()) {
                return found.value();
            }
        }
    }
    return m_settings.value(key, fallback);
}

void AppSettings::setEngineValues(const QJsonObject& engineSettings) {
    QHash<QString, QVariant> values;
    if (!engineSettings.isEmpty()) {
        // 빈 사본에 엔진의 값을 적용하면 엔진이 보낸 항목만 남는다.
        AppSettings scratch(Detached);
        scratch.m_values.clear();
        QString problem;
        scratch.applyEngineJson(engineSettings, nullptr, &problem);
        for (auto it = scratch.m_values.constBegin(); it != scratch.m_values.constEnd(); ++it) {
            if (!it.key().startsWith(QLatin1String("api/"))) {
                values.insert(it.key(), it.value());
            }
        }
    }
    QMutexLocker locker(&g_engineValuesMutex);
    g_engineValues = values;
}

void AppSettings::write(const char* key, const QVariant& value) {
    if (m_detached) {
        m_values.insert(QLatin1String(key), value);
    } else {
        m_settings.setValue(key, value);
    }
}

namespace {
QString g_filePathOverride;
}

void AppSettings::setFilePath(const QString& path) {
    g_filePathOverride = path;
}

QString AppSettings::filePath() {
    if (!g_filePathOverride.isEmpty()) {
        return g_filePathOverride;
    }
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath("settings.ini");
}

QString AppSettings::defaultStorageRoot() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::MoviesLocation)).filePath("VMS");
}

void AppSettings::sync() {
    if (!m_detached) {
        m_settings.sync();
    }
}

QJsonObject AppSettings::engineJson() const {
    return QJsonObject{
        {"system", QJsonObject{
            {"name", systemName()},
            {"requireLogin", requireLogin()},
        }},
        {"storage", QJsonObject{
            {"root", storageRoot()},
            {"segmentSeconds", segmentSeconds()},
            {"quotaGb", quotaGb()},
            {"minFreeGb", minFreeGb()},
            {"retentionDays", retentionDays()},
            {"overwriteOldest", overwriteOldest()},
        }},
        {"network", QJsonObject{
            {"onvifDiscovery", onvifDiscoveryEnabled()},
            {"mdnsDiscovery", mdnsDiscoveryEnabled()},
            {"ssdpDiscovery", ssdpDiscoveryEnabled()},
            {"discoveryTimeoutMs", discoveryTimeoutMs()},
            {"defaultCameraUsername", defaultCameraUsername()},
            {"defaultOnvifPort", defaultOnvifPort()},
            {"rtspTransport", rtspTransport()},
            {"rtspTimeoutMs", rtspTimeoutMs()},
        }},
        {"analysis", QJsonObject{
            {"captureEnabled", captureEnabled()},
            {"captureIntervalSeconds", captureIntervalSeconds()},
            {"retentionDays", captureRetentionDays()},
            {"skipUnchanged", skipUnchanged()},
            {"unchangedKeepSeconds", unchangedKeepSeconds()},
            {"eventRepeatSeconds", eventRepeatSeconds()},
            {"analyzerUrl", analyzerUrl()},
        }},
        {"notify", QJsonObject{
            {"webhookUrl", webhookUrl()},
            {"webhookLevel", webhookLevel()},
            {"webhookSecret", webhookSecret()},
        }},
        {"api", QJsonObject{
            {"port", apiPort()},
            {"allowRemote", apiAllowRemote()},
        }},
    };
}

namespace {

enum class FieldType { Text, Number, Flag };

struct EngineField {
    const char* group;
    const char* name;
    FieldType type;
    int minimum;   // Number 일 때만
    int maximum;
};

// engineJson() 의 항목과 같은 순서. 범위는 각 getter 가 보정하는 범위와 같거나 좁다.
const EngineField kEngineFields[] = {
    {"system", "name", FieldType::Text, 0, 0},
    {"system", "requireLogin", FieldType::Flag, 0, 0},
    {"storage", "root", FieldType::Text, 0, 0},
    {"storage", "segmentSeconds", FieldType::Number, 10, 3600},
    {"storage", "quotaGb", FieldType::Number, 0, 1000000},
    {"storage", "minFreeGb", FieldType::Number, 0, 1000000},
    {"storage", "retentionDays", FieldType::Number, 0, 36500},
    {"storage", "overwriteOldest", FieldType::Flag, 0, 0},
    {"network", "onvifDiscovery", FieldType::Flag, 0, 0},
    {"network", "mdnsDiscovery", FieldType::Flag, 0, 0},
    {"network", "ssdpDiscovery", FieldType::Flag, 0, 0},
    {"network", "discoveryTimeoutMs", FieldType::Number, 1000, 60000},
    {"network", "defaultCameraUsername", FieldType::Text, 0, 0},
    {"network", "defaultOnvifPort", FieldType::Number, 1, 65535},
    {"network", "rtspTransport", FieldType::Text, 0, 0},
    {"network", "rtspTimeoutMs", FieldType::Number, 1000, 60000},
    {"analysis", "captureEnabled", FieldType::Flag, 0, 0},
    {"analysis", "captureIntervalSeconds", FieldType::Number, 5, 3600},
    {"analysis", "retentionDays", FieldType::Number, 1, 3650},
    {"analysis", "skipUnchanged", FieldType::Flag, 0, 0},
    {"analysis", "unchangedKeepSeconds", FieldType::Number, 30, 86400},
    {"analysis", "eventRepeatSeconds", FieldType::Number, 0, 3600},
    {"analysis", "analyzerUrl", FieldType::Text, 0, 0},
    {"notify", "webhookUrl", FieldType::Text, 0, 0},
    {"notify", "webhookLevel", FieldType::Text, 0, 0},
    {"notify", "webhookSecret", FieldType::Text, 0, 0},
    {"api", "port", FieldType::Number, 1, 65535},
    {"api", "allowRemote", FieldType::Flag, 0, 0},
};

} // namespace

bool AppSettings::applyEngineJson(const QJsonObject& json, QStringList* changed, QString* error) {
    const QJsonObject before = engineJson();

    // 먼저 전부 검사한다. 하나라도 틀리면 아무것도 바꾸지 않는다.
    for (auto group = json.constBegin(); group != json.constEnd(); ++group) {
        if (!before.contains(group.key()) || !group.value().isObject()) {
            *error = QString("Unknown settings group '%1'").arg(group.key());
            return false;
        }
        const QJsonObject values = group.value().toObject();
        for (auto item = values.constBegin(); item != values.constEnd(); ++item) {
            const QString path = group.key() + '.' + item.key();
            const EngineField* field = nullptr;
            for (const EngineField& candidate : kEngineFields) {
                if (group.key() == QLatin1String(candidate.group) && item.key() == QLatin1String(candidate.name)) {
                    field = &candidate;
                    break;
                }
            }
            if (!field) {
                *error = QString("Unknown setting '%1'").arg(path);
                return false;
            }
            const QJsonValue value = item.value();
            switch (field->type) {
            case FieldType::Text:
                if (!value.isString()) {
                    *error = QString("'%1' must be a string").arg(path);
                    return false;
                }
                break;
            case FieldType::Flag:
                if (!value.isBool()) {
                    *error = QString("'%1' must be true or false").arg(path);
                    return false;
                }
                break;
            case FieldType::Number: {
                const double number = value.toDouble(-1);
                if (!value.isDouble() || number != static_cast<int>(number)
                    || number < field->minimum || number > field->maximum) {
                    *error = QString("'%1' must be a whole number from %2 to %3")
                                 .arg(path).arg(field->minimum).arg(field->maximum);
                    return false;
                }
                break;
            }
            }
            if (path == "network.rtspTransport" && value.toString() != "tcp" && value.toString() != "udp") {
                *error = "'network.rtspTransport' must be 'tcp' or 'udp'";
                return false;
            }
            if (path == "analysis.analyzerUrl" && !value.toString().trimmed().isEmpty()) {
                const QUrl url(value.toString().trimmed());
                if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "http" && url.scheme() != "https")) {
                    *error = "'analysis.analyzerUrl' must be empty or an http(s) address such as http://127.0.0.1:8700";
                    return false;
                }
            }
            if (path == "notify.webhookUrl" && !value.toString().trimmed().isEmpty()) {
                const QUrl url(value.toString().trimmed());
                if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "http" && url.scheme() != "https")) {
                    *error = "'notify.webhookUrl' must be empty or an http(s) address";
                    return false;
                }
            }
            if (path == "notify.webhookSecret" && value.toString().trimmed().size() > 200) {
                *error = "'notify.webhookSecret' must be at most 200 characters";
                return false;
            }
            if (path == "notify.webhookLevel" && value.toString() != "alerts" && value.toString() != "all") {
                *error = "'notify.webhookLevel' must be 'alerts' or 'all'";
                return false;
            }
            if (path == "storage.root" && value.toString().trimmed().isEmpty()) {
                *error = "'storage.root' must not be empty";
                return false;
            }
        }
    }

    const auto has = [&json](const char* group, const char* name) {
        return json.value(QLatin1String(group)).toObject().contains(QLatin1String(name));
    };
    const auto val = [&json](const char* group, const char* name) {
        return json.value(QLatin1String(group)).toObject().value(QLatin1String(name));
    };
    if (has("system", "name")) setSystemName(val("system", "name").toString());
    if (has("system", "requireLogin")) setRequireLogin(val("system", "requireLogin").toBool());
    if (has("storage", "root")) setStorageRoot(QDir::fromNativeSeparators(val("storage", "root").toString()));
    if (has("storage", "segmentSeconds")) setSegmentSeconds(val("storage", "segmentSeconds").toInt());
    if (has("storage", "quotaGb")) setQuotaGb(val("storage", "quotaGb").toInt());
    if (has("storage", "minFreeGb")) setMinFreeGb(val("storage", "minFreeGb").toInt());
    if (has("storage", "retentionDays")) setRetentionDays(val("storage", "retentionDays").toInt());
    if (has("storage", "overwriteOldest")) setOverwriteOldest(val("storage", "overwriteOldest").toBool());
    if (has("network", "onvifDiscovery")) setOnvifDiscoveryEnabled(val("network", "onvifDiscovery").toBool());
    if (has("network", "mdnsDiscovery")) setMdnsDiscoveryEnabled(val("network", "mdnsDiscovery").toBool());
    if (has("network", "ssdpDiscovery")) setSsdpDiscoveryEnabled(val("network", "ssdpDiscovery").toBool());
    if (has("network", "discoveryTimeoutMs")) setDiscoveryTimeoutMs(val("network", "discoveryTimeoutMs").toInt());
    if (has("network", "defaultCameraUsername")) setDefaultCameraUsername(val("network", "defaultCameraUsername").toString());
    if (has("network", "defaultOnvifPort")) setDefaultOnvifPort(val("network", "defaultOnvifPort").toInt());
    if (has("network", "rtspTransport")) setRtspTransport(val("network", "rtspTransport").toString());
    if (has("network", "rtspTimeoutMs")) setRtspTimeoutMs(val("network", "rtspTimeoutMs").toInt());
    if (has("analysis", "captureEnabled")) setCaptureEnabled(val("analysis", "captureEnabled").toBool());
    if (has("analysis", "captureIntervalSeconds")) setCaptureIntervalSeconds(val("analysis", "captureIntervalSeconds").toInt());
    if (has("analysis", "retentionDays")) setCaptureRetentionDays(val("analysis", "retentionDays").toInt());
    if (has("analysis", "skipUnchanged")) setSkipUnchanged(val("analysis", "skipUnchanged").toBool());
    if (has("analysis", "unchangedKeepSeconds")) setUnchangedKeepSeconds(val("analysis", "unchangedKeepSeconds").toInt());
    if (has("analysis", "eventRepeatSeconds")) setEventRepeatSeconds(val("analysis", "eventRepeatSeconds").toInt());
    if (has("analysis", "analyzerUrl")) setAnalyzerUrl(val("analysis", "analyzerUrl").toString());
    if (has("notify", "webhookUrl")) setWebhookUrl(val("notify", "webhookUrl").toString());
    if (has("notify", "webhookLevel")) setWebhookLevel(val("notify", "webhookLevel").toString());
    if (has("notify", "webhookSecret")) setWebhookSecret(val("notify", "webhookSecret").toString());
    if (has("api", "port")) setApiPort(val("api", "port").toInt());
    if (has("api", "allowRemote")) setApiAllowRemote(val("api", "allowRemote").toBool());

    if (changed) {
        const QJsonObject after = engineJson();
        for (const EngineField& field : kEngineFields) {
            const QLatin1String group(field.group);
            const QLatin1String name(field.name);
            if (before.value(group).toObject().value(name) != after.value(group).toObject().value(name)) {
                changed->append(QString("%1.%2").arg(group, name));
            }
        }
    }
    return true;
}

void AppSettings::copyClientValuesTo(AppSettings& other) const {
    other.setLanguage(language());
    other.setStartMaximized(startMaximized());
    // 엔진 주소는 어느 페이지도 고치지 않는다. 여기서 쓰면 기본값이 파일에 박혀 포트 설정을 따라가지 않게 된다.
}

// --- General ---

QString AppSettings::systemName() const {
    return read(kSystemName).toString().trimmed();
}

void AppSettings::setSystemName(const QString& name) {
    write(kSystemName, name.trimmed());
}

QString AppSettings::language() const {
    const QString code = read(kLanguage, "system").toString();
    return (code == "en" || code == "ko" || code == "zh") ? code : QStringLiteral("system");
}

void AppSettings::setLanguage(const QString& code) {
    write(kLanguage, code);
}

bool AppSettings::startMaximized() const {
    return read(kStartMaximized, false).toBool();
}

void AppSettings::setStartMaximized(bool on) {
    write(kStartMaximized, on);
}

bool AppSettings::requireLogin() const {
    return read(kRequireLogin, false).toBool();
}

void AppSettings::setRequireLogin(bool on) {
    write(kRequireLogin, on);
}

// --- Storage ---

QString AppSettings::storageRoot() const {
    const QString dir = read(kStorageRoot).toString().trimmed();
    return dir.isEmpty() ? defaultStorageRoot() : dir;
}

void AppSettings::setStorageRoot(const QString& dir) {
    write(kStorageRoot, dir.trimmed());
}

int AppSettings::segmentSeconds() const {
    return qBound(10, read(kSegmentSeconds, 600).toInt(), 3600);
}

void AppSettings::setSegmentSeconds(int seconds) {
    write(kSegmentSeconds, seconds);
}

int AppSettings::quotaGb() const {
    return qMax(0, read(kQuotaGb, 0).toInt());
}

void AppSettings::setQuotaGb(int gb) {
    write(kQuotaGb, gb);
}

int AppSettings::minFreeGb() const {
    return qMax(0, read(kMinFreeGb, 10).toInt());
}

void AppSettings::setMinFreeGb(int gb) {
    write(kMinFreeGb, gb);
}

int AppSettings::retentionDays() const {
    return qMax(0, read(kRetentionDays, 0).toInt());
}

void AppSettings::setRetentionDays(int days) {
    write(kRetentionDays, days);
}

bool AppSettings::captureEnabled() const {
    return read(kCaptureEnabled, false).toBool();
}

void AppSettings::setCaptureEnabled(bool on) {
    write(kCaptureEnabled, on);
}

int AppSettings::captureIntervalSeconds() const {
    return qBound(5, read(kCaptureInterval, 30).toInt(), 3600);
}

void AppSettings::setCaptureIntervalSeconds(int seconds) {
    write(kCaptureInterval, seconds);
}

bool AppSettings::skipUnchanged() const {
    return read(kSkipUnchanged, true).toBool();
}

void AppSettings::setSkipUnchanged(bool on) {
    write(kSkipUnchanged, on);
}

int AppSettings::unchangedKeepSeconds() const {
    return qBound(30, read(kUnchangedKeep, 600).toInt(), 86400);
}

void AppSettings::setUnchangedKeepSeconds(int seconds) {
    write(kUnchangedKeep, seconds);
}

int AppSettings::eventRepeatSeconds() const {
    return qBound(0, read(kEventRepeat, 120).toInt(), 3600);
}

void AppSettings::setEventRepeatSeconds(int seconds) {
    write(kEventRepeat, seconds);
}

int AppSettings::captureRetentionDays() const {
    return qBound(1, read(kCaptureRetention, 90).toInt(), 3650);
}

void AppSettings::setCaptureRetentionDays(int days) {
    write(kCaptureRetention, days);
}

QString AppSettings::analyzerUrl() const {
    QString url = read(kAnalyzerUrl).toString().trimmed();
    while (url.endsWith('/')) {
        url.chop(1);
    }
    return url;
}

void AppSettings::setAnalyzerUrl(const QString& url) {
    write(kAnalyzerUrl, url.trimmed());
}

QString AppSettings::webhookUrl() const {
    return read(kWebhookUrl).toString().trimmed();
}

void AppSettings::setWebhookUrl(const QString& url) {
    write(kWebhookUrl, url.trimmed());
}

QString AppSettings::webhookSecret() const {
    return read(kWebhookSecret).toString().trimmed();
}

void AppSettings::setWebhookSecret(const QString& secret) {
    write(kWebhookSecret, secret.trimmed());
}

QString AppSettings::webhookLevel() const {
    return read(kWebhookLevel).toString() == "all" ? QStringLiteral("all") : QStringLiteral("alerts");
}

void AppSettings::setWebhookLevel(const QString& level) {
    write(kWebhookLevel, level == "all" ? QStringLiteral("all") : QStringLiteral("alerts"));
}

bool AppSettings::overwriteOldest() const {
    return read(kOverwriteOldest, false).toBool();
}

void AppSettings::setOverwriteOldest(bool on) {
    write(kOverwriteOldest, on);
}

// --- Network / ONVIF ---

bool AppSettings::onvifDiscoveryEnabled() const {
    return read(kOnvifDiscovery, true).toBool();
}

void AppSettings::setOnvifDiscoveryEnabled(bool on) {
    write(kOnvifDiscovery, on);
}

bool AppSettings::mdnsDiscoveryEnabled() const {
    return read(kMdnsDiscovery, true).toBool();
}

void AppSettings::setMdnsDiscoveryEnabled(bool on) {
    write(kMdnsDiscovery, on);
}

bool AppSettings::ssdpDiscoveryEnabled() const {
    return read(kSsdpDiscovery, true).toBool();
}

void AppSettings::setSsdpDiscoveryEnabled(bool on) {
    write(kSsdpDiscovery, on);
}

int AppSettings::discoveryTimeoutMs() const {
    return qBound(1000, read(kDiscoveryTimeout, 5000).toInt(), 60000);
}

void AppSettings::setDiscoveryTimeoutMs(int ms) {
    write(kDiscoveryTimeout, ms);
}

QString AppSettings::defaultCameraUsername() const {
    return read(kCameraUsername, "root").toString();
}

void AppSettings::setDefaultCameraUsername(const QString& name) {
    write(kCameraUsername, name.trimmed());
}

int AppSettings::defaultOnvifPort() const {
    return qBound(1, read(kOnvifPort, 80).toInt(), 65535);
}

void AppSettings::setDefaultOnvifPort(int port) {
    write(kOnvifPort, port);
}

QString AppSettings::rtspTransport() const {
    return read(kRtspTransport, "tcp").toString() == "udp" ? QStringLiteral("udp")
                                                                        : QStringLiteral("tcp");
}

void AppSettings::setRtspTransport(const QString& transport) {
    write(kRtspTransport, transport);
}

int AppSettings::rtspTimeoutMs() const {
    return qBound(1000, read(kRtspTimeout, 5000).toInt(), 60000);
}

void AppSettings::setRtspTimeoutMs(int ms) {
    write(kRtspTimeout, ms);
}

// --- Engine API ---

int AppSettings::apiPort() const {
    return qBound(1, read(kApiPort, 8600).toInt(), 65535);
}

void AppSettings::setApiPort(int port) {
    write(kApiPort, port);
}

bool AppSettings::apiAllowRemote() const {
    return read(kApiAllowRemote, false).toBool();
}

void AppSettings::setApiAllowRemote(bool on) {
    write(kApiAllowRemote, on);
}

int AppSettings::firewallRulePort() const {
    return qBound(0, read(kFirewallRulePort, 0).toInt(), 65535);
}

void AppSettings::setFirewallRulePort(int port) {
    write(kFirewallRulePort, port);
}

// --- Client ---

QString AppSettings::engineUrl() const {
    const QString url = read(kEngineUrl).toString().trimmed();
    return url.isEmpty() ? defaultEngineUrl() : url;
}

QString AppSettings::defaultEngineUrl() const {
    return QString("http://127.0.0.1:%1").arg(apiPort());
}

void AppSettings::setEngineUrl(const QString& url) {
    write(kEngineUrl, url.trimmed());
}
