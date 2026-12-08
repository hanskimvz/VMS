#include "app_settings.h"

#include <QDir>
#include <QStandardPaths>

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

const char kOnvifDiscovery[]  = "network/onvifDiscovery";
const char kMdnsDiscovery[]   = "network/mdnsDiscovery";
const char kSsdpDiscovery[]   = "network/ssdpDiscovery";
const char kDiscoveryTimeout[] = "network/discoveryTimeoutMs";
const char kCameraUsername[]  = "network/defaultCameraUsername";
const char kOnvifPort[]       = "network/defaultOnvifPort";
const char kRtspTransport[]   = "network/rtspTransport";
const char kRtspTimeout[]     = "network/rtspTimeoutMs";

} // namespace

AppSettings::AppSettings()
    : m_settings(filePath(), QSettings::IniFormat)
{
}

QString AppSettings::filePath() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath("settings.ini");
}

QString AppSettings::defaultStorageRoot() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::MoviesLocation)).filePath("VMS");
}

void AppSettings::sync() {
    m_settings.sync();
}

// --- General ---

QString AppSettings::systemName() const {
    return m_settings.value(kSystemName).toString().trimmed();
}

void AppSettings::setSystemName(const QString& name) {
    m_settings.setValue(kSystemName, name.trimmed());
}

QString AppSettings::language() const {
    const QString code = m_settings.value(kLanguage, "system").toString();
    return (code == "en" || code == "ko" || code == "zh") ? code : QStringLiteral("system");
}

void AppSettings::setLanguage(const QString& code) {
    m_settings.setValue(kLanguage, code);
}

bool AppSettings::startMaximized() const {
    return m_settings.value(kStartMaximized, false).toBool();
}

void AppSettings::setStartMaximized(bool on) {
    m_settings.setValue(kStartMaximized, on);
}

bool AppSettings::requireLogin() const {
    return m_settings.value(kRequireLogin, false).toBool();
}

void AppSettings::setRequireLogin(bool on) {
    m_settings.setValue(kRequireLogin, on);
}

// --- Storage ---

QString AppSettings::storageRoot() const {
    const QString dir = m_settings.value(kStorageRoot).toString().trimmed();
    return dir.isEmpty() ? defaultStorageRoot() : dir;
}

void AppSettings::setStorageRoot(const QString& dir) {
    m_settings.setValue(kStorageRoot, dir.trimmed());
}

int AppSettings::segmentSeconds() const {
    return qBound(10, m_settings.value(kSegmentSeconds, 600).toInt(), 3600);
}

void AppSettings::setSegmentSeconds(int seconds) {
    m_settings.setValue(kSegmentSeconds, seconds);
}

int AppSettings::quotaGb() const {
    return qMax(0, m_settings.value(kQuotaGb, 0).toInt());
}

void AppSettings::setQuotaGb(int gb) {
    m_settings.setValue(kQuotaGb, gb);
}

int AppSettings::minFreeGb() const {
    return qMax(0, m_settings.value(kMinFreeGb, 10).toInt());
}

void AppSettings::setMinFreeGb(int gb) {
    m_settings.setValue(kMinFreeGb, gb);
}

int AppSettings::retentionDays() const {
    return qMax(0, m_settings.value(kRetentionDays, 0).toInt());
}

void AppSettings::setRetentionDays(int days) {
    m_settings.setValue(kRetentionDays, days);
}

bool AppSettings::overwriteOldest() const {
    return m_settings.value(kOverwriteOldest, false).toBool();
}

void AppSettings::setOverwriteOldest(bool on) {
    m_settings.setValue(kOverwriteOldest, on);
}

// --- Network / ONVIF ---

bool AppSettings::onvifDiscoveryEnabled() const {
    return m_settings.value(kOnvifDiscovery, true).toBool();
}

void AppSettings::setOnvifDiscoveryEnabled(bool on) {
    m_settings.setValue(kOnvifDiscovery, on);
}

bool AppSettings::mdnsDiscoveryEnabled() const {
    return m_settings.value(kMdnsDiscovery, true).toBool();
}

void AppSettings::setMdnsDiscoveryEnabled(bool on) {
    m_settings.setValue(kMdnsDiscovery, on);
}

bool AppSettings::ssdpDiscoveryEnabled() const {
    return m_settings.value(kSsdpDiscovery, true).toBool();
}

void AppSettings::setSsdpDiscoveryEnabled(bool on) {
    m_settings.setValue(kSsdpDiscovery, on);
}

int AppSettings::discoveryTimeoutMs() const {
    return qBound(1000, m_settings.value(kDiscoveryTimeout, 5000).toInt(), 60000);
}

void AppSettings::setDiscoveryTimeoutMs(int ms) {
    m_settings.setValue(kDiscoveryTimeout, ms);
}

QString AppSettings::defaultCameraUsername() const {
    return m_settings.value(kCameraUsername, "root").toString();
}

void AppSettings::setDefaultCameraUsername(const QString& name) {
    m_settings.setValue(kCameraUsername, name.trimmed());
}

int AppSettings::defaultOnvifPort() const {
    return qBound(1, m_settings.value(kOnvifPort, 80).toInt(), 65535);
}

void AppSettings::setDefaultOnvifPort(int port) {
    m_settings.setValue(kOnvifPort, port);
}

QString AppSettings::rtspTransport() const {
    return m_settings.value(kRtspTransport, "tcp").toString() == "udp" ? QStringLiteral("udp")
                                                                        : QStringLiteral("tcp");
}

void AppSettings::setRtspTransport(const QString& transport) {
    m_settings.setValue(kRtspTransport, transport);
}

int AppSettings::rtspTimeoutMs() const {
    return qBound(1000, m_settings.value(kRtspTimeout, 5000).toInt(), 60000);
}

void AppSettings::setRtspTimeoutMs(int ms) {
    m_settings.setValue(kRtspTimeout, ms);
}
