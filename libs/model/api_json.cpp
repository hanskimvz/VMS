#include "api_json.h"
#include "record_schedule.h"

#include <QTimeZone>

namespace ApiJson {

QJsonValue time(const QDateTime& value) {
    if (!value.isValid()) {
        return QJsonValue(QJsonValue::Null);
    }
    return value.toUTC().toString(Qt::ISODateWithMs);
}

QDateTime parseTime(const QString& text) {
    QDateTime value = QDateTime::fromString(text, Qt::ISODateWithMs);
    if (!value.isValid()) {
        value = QDateTime::fromString(text, Qt::ISODate);
    }
    if (value.isValid() && value.timeSpec() == Qt::LocalTime) {
        // 시간대 표시가 없으면 UTC 로 본다 (API 의 시각은 모두 UTC).
        value.setTimeZone(QTimeZone::UTC);
    }
    return value.isValid() ? value.toUTC() : QDateTime();
}

const char* roleName(UserRole role) {
    switch (role) {
    case UserRole::Administrator: return "administrator";
    case UserRole::Operator:      return "operator";
    case UserRole::Viewer:        return "viewer";
    }
    return "viewer";
}

const char* statusName(CameraStatus status) {
    switch (status) {
    case CameraStatus::Offline:    return "offline";
    case CameraStatus::Online:     return "online";
    case CameraStatus::Connecting: return "connecting";
    case CameraStatus::Error:      return "error";
    }
    return "error";
}

const char* streamStateName(StreamState state) {
    switch (state) {
    case StreamState::Unknown: return "unknown";
    case StreamState::Ok:      return "ok";
    case StreamState::Failed:  return "failed";
    }
    return "unknown";
}

const char* cameraTypeName(CameraType type) {
    switch (type) {
    case CameraType::ONVIF: return "onvif";
    case CameraType::RTSP:  return "rtsp";
    case CameraType::MJPEG: return "mjpeg";
    case CameraType::File:  return "file";
    }
    return "onvif";
}

static QJsonObject streamState(StreamState state, const QString& error) {
    return QJsonObject{
        {"state", streamStateName(state)},
        {"error", error},
    };
}

QJsonObject camera(const CameraInfo& info, bool includeConnection) {
    QJsonObject json{
        {"id", info.id},
        {"name", info.name},
        {"type", cameraTypeName(info.type)},
        {"manufacturer", info.manufacturer},
        {"model", info.model},
        {"serialNumber", info.serialNumber},
        {"firmwareVersion", info.firmwareVersion},
        {"status", statusName(info.status)},
        {"mainStream", streamState(info.mainStreamState, info.mainStreamError)},
        {"subStream", streamState(info.subStreamState, info.subStreamError)},
        {"recording", info.recording},
        {"recordError", info.recordError},
        {"record", info.recordEnabled},
        {"recordSchedule", info.recordSchedule},
        {"analysis", info.analysisEnabled},
        {"captureIntervalSeconds", info.captureIntervalSeconds},
        {"group", info.group},
        {"lastSeen", time(info.lastSeen)},
    };
    if (includeConnection) {
        json["ip"] = info.ip;
        json["port"] = info.port;
        json["onvifPath"] = info.onvifPath;
        json["username"] = info.username;
        json["hasPassword"] = !info.password.isEmpty();
        json["rtspUrl"] = info.rtspUrl;
        json["rtspUrlSub"] = info.rtspUrlSub;
    }
    return json;
}

QJsonObject cameraStatus(const CameraInfo& info) {
    return QJsonObject{
        {"id", info.id},
        {"status", statusName(info.status)},
        {"mainStream", streamState(info.mainStreamState, info.mainStreamError)},
        {"subStream", streamState(info.subStreamState, info.subStreamError)},
        {"recording", info.recording},
        {"recordError", info.recordError},
    };
}

QJsonObject user(const UserAccount& account) {
    return QJsonObject{
        {"id", account.id},
        {"username", account.username},
        {"displayName", account.displayName},
        {"role", roleName(account.role)},
        {"enabled", account.enabled},
        {"createdAt", time(account.createdAt)},
        {"lastLogin", time(account.lastLogin)},
    };
}

QJsonObject recording(const RecordingInfo& info) {
    return QJsonObject{
        {"id", info.id},
        {"cameraId", info.cameraId},
        {"startTime", time(info.startTime)},
        {"endTime", time(info.endTime)},
        {"fileSize", static_cast<qint64>(info.fileSize)},
        {"hasAudio", info.hasAudio},
    };
}

QJsonObject cameraEvent(const CameraEvent& event) {
    return QJsonObject{
        {"id", event.id},
        {"cameraId", event.cameraId},
        {"time", time(event.time)},
        {"deviceTime", time(event.deviceTime)},
        {"topic", event.topic},
        {"operation", event.operation},
        {"source", event.source},
        {"data", event.data},
    };
}

QJsonObject capture(const CaptureInfo& info) {
    return QJsonObject{
        {"id", info.id},
        {"cameraId", info.cameraId},
        {"time", time(info.time)},
        {"width", info.width},
        {"height", info.height},
        {"source", info.source},
        {"status", info.status},
        {"summary", info.summary},
        {"hasImage", !info.imagePath.isEmpty()},
    };
}

QJsonObject error(const QString& code, const QString& message) {
    return QJsonObject{
        {"error", QJsonObject{
            {"code", code},
            {"message", message},
        }},
    };
}

// ---------------------------------------------------------------------------------------------
// 카메라 쓰기
// ---------------------------------------------------------------------------------------------

QJsonObject cameraWrite(const CameraInfo& info, bool includePassword) {
    QJsonObject json{
        {"name", info.name},
        {"type", cameraTypeName(info.type)},
        {"manufacturer", info.manufacturer},
        {"model", info.model},
        {"serialNumber", info.serialNumber},
        {"firmwareVersion", info.firmwareVersion},
        {"ip", info.ip},
        {"port", info.port},
        {"onvifPath", info.onvifPath},
        {"username", info.username},
        {"rtspUrl", info.rtspUrl},
        {"rtspUrlSub", info.rtspUrlSub},
        {"record", info.recordEnabled},
        {"recordSchedule", info.recordSchedule},
        {"analysis", info.analysisEnabled},
        {"captureIntervalSeconds", info.captureIntervalSeconds},
        {"group", info.group},
    };
    if (includePassword) {
        json["password"] = info.password;
    }
    return json;
}

QString applyCameraWrite(CameraInfo& info, const QJsonObject& json) {
    struct TextField {
        const char* key;
        QString CameraInfo::* member;
    };
    static const TextField textFields[] = {
        {"name", &CameraInfo::name},
        {"manufacturer", &CameraInfo::manufacturer},
        {"model", &CameraInfo::model},
        {"serialNumber", &CameraInfo::serialNumber},
        {"firmwareVersion", &CameraInfo::firmwareVersion},
        {"ip", &CameraInfo::ip},
        {"onvifPath", &CameraInfo::onvifPath},
        {"username", &CameraInfo::username},
        {"password", &CameraInfo::password},
        {"rtspUrl", &CameraInfo::rtspUrl},
        {"rtspUrlSub", &CameraInfo::rtspUrlSub},
    };
    for (const TextField& field : textFields) {
        const QJsonValue value = json.value(QLatin1String(field.key));
        if (value.isUndefined()) {
            continue;
        }
        if (!value.isString()) {
            return QString("%1 must be a string").arg(field.key);
        }
        // 비밀번호는 앞뒤 공백도 값의 일부일 수 있으므로 다듬지 않는다.
        info.*(field.member) = (field.member == &CameraInfo::password) ? value.toString() : value.toString().trimmed();
    }

    const QJsonValue port = json.value("port");
    if (!port.isUndefined()) {
        const int number = port.toInt(-1);
        if (!port.isDouble() || number < 1 || number > 65535) {
            return "port must be a number between 1 and 65535";
        }
        info.port = number;
    }

    const QJsonValue type = json.value("type");
    if (!type.isUndefined()) {
        const QString name = type.toString();
        if (name != "onvif" && name != "rtsp" && name != "mjpeg" && name != "file") {
            return "type must be one of onvif, rtsp, mjpeg, file";
        }
        info.type = cameraTypeFromName(name);
    }

    const QJsonValue record = json.value("record");
    if (!record.isUndefined()) {
        if (!record.isBool()) {
            return "record must be true or false";
        }
        info.recordEnabled = record.toBool();
    }

    // 주간 녹화 일정: "" (항상) 또는 0/1 글자 168개 (record_schedule.h).
    const QJsonValue schedule = json.value("recordSchedule");
    if (!schedule.isUndefined()) {
        if (!schedule.isString() || !RecordSchedule::isValid(schedule.toString())) {
            return "recordSchedule must be an empty string (always) or 168 characters of 0 and 1 (7 days x 24 hours, Monday 00h first)";
        }
        info.recordSchedule = RecordSchedule::normalized(schedule.toString());
    }

    const QJsonValue analysis = json.value("analysis");
    if (!analysis.isUndefined()) {
        if (!analysis.isBool()) {
            return "analysis must be true or false";
        }
        info.analysisEnabled = analysis.toBool();
    }

    // 0 = 시스템 설정의 간격. 범위는 설정(analysis.captureIntervalSeconds)과 같다.
    const QJsonValue interval = json.value("captureIntervalSeconds");
    if (!interval.isUndefined()) {
        const int seconds = interval.toInt(-1);
        if (!interval.isDouble() || (seconds != 0 && (seconds < 5 || seconds > 3600))) {
            return "captureIntervalSeconds must be 0 (system default) or a number between 5 and 3600";
        }
        info.captureIntervalSeconds = seconds;
    }

    // 카메라 트리의 그룹 이름. "" = 기본 그룹.
    const QJsonValue group = json.value("group");
    if (!group.isUndefined()) {
        const QString name = group.toString().simplified();
        if (!group.isString() || name.size() > CameraInfo::kMaxGroupLength) {
            return QString("group must be a string of at most %1 characters (empty = the default group)").arg(CameraInfo::kMaxGroupLength);
        }
        info.group = name;
    }

    if (info.name.isEmpty()) {
        return "name is required";
    }
    if (info.ip.isEmpty()) {
        return "ip is required";
    }
    return QString();
}

// ---------------------------------------------------------------------------------------------
// 읽기
// ---------------------------------------------------------------------------------------------

UserRole roleFromName(const QString& name) {
    if (name == "administrator") return UserRole::Administrator;
    if (name == "operator")      return UserRole::Operator;
    return UserRole::Viewer;   // 모르는 값은 가장 낮은 권한으로
}

CameraStatus statusFromName(const QString& name) {
    if (name == "online")     return CameraStatus::Online;
    if (name == "offline")    return CameraStatus::Offline;
    if (name == "connecting") return CameraStatus::Connecting;
    return CameraStatus::Error;
}

StreamState streamStateFromName(const QString& name) {
    if (name == "ok")     return StreamState::Ok;
    if (name == "failed") return StreamState::Failed;
    return StreamState::Unknown;
}

CameraType cameraTypeFromName(const QString& name) {
    if (name == "rtsp")  return CameraType::RTSP;
    if (name == "mjpeg") return CameraType::MJPEG;
    if (name == "file")  return CameraType::File;
    return CameraType::ONVIF;
}

void applyCameraStatus(CameraInfo& info, const QJsonObject& json) {
    info.status = statusFromName(json.value("status").toString());
    const QJsonObject mainStream = json.value("mainStream").toObject();
    const QJsonObject subStream = json.value("subStream").toObject();
    info.mainStreamState = streamStateFromName(mainStream.value("state").toString());
    info.mainStreamError = mainStream.value("error").toString();
    info.subStreamState = streamStateFromName(subStream.value("state").toString());
    info.subStreamError = subStream.value("error").toString();
    info.recording = json.value("recording").toBool();
    info.recordError = json.value("recordError").toString();
}

CameraInfo cameraFromJson(const QJsonObject& json) {
    CameraInfo info;
    info.id = json.value("id").toString();
    info.name = json.value("name").toString();
    info.type = cameraTypeFromName(json.value("type").toString());
    info.manufacturer = json.value("manufacturer").toString();
    info.model = json.value("model").toString();
    info.serialNumber = json.value("serialNumber").toString();
    info.firmwareVersion = json.value("firmwareVersion").toString();
    info.lastSeen = parseTime(json.value("lastSeen").toString());
    info.recordEnabled = json.value("record").toBool(true);       // 이 항목이 없는 예전 엔진: 모두 녹화
    info.recordSchedule = json.value("recordSchedule").toString();
    info.analysisEnabled = json.value("analysis").toBool(true);   // 이 항목이 없는 예전 엔진: 모두 분석 대상
    info.captureIntervalSeconds = json.value("captureIntervalSeconds").toInt(0);
    info.group = json.value("group").toString();
    applyCameraStatus(info, json);

    info.ip = json.value("ip").toString();
    info.port = json.value("port").toInt(info.port);
    info.onvifPath = json.value("onvifPath").toString(info.onvifPath);
    info.username = json.value("username").toString();
    info.hasPassword = json.value("hasPassword").toBool();
    info.rtspUrl = json.value("rtspUrl").toString();
    info.rtspUrlSub = json.value("rtspUrlSub").toString();
    return info;
}

UserAccount userFromJson(const QJsonObject& json) {
    UserAccount account;
    account.id = json.value("id").toString();
    account.username = json.value("username").toString();
    account.displayName = json.value("displayName").toString();
    account.role = roleFromName(json.value("role").toString());
    account.enabled = json.value("enabled").toBool(true);
    account.createdAt = parseTime(json.value("createdAt").toString());
    account.lastLogin = parseTime(json.value("lastLogin").toString());
    return account;
}

RecordingInfo recordingFromJson(const QJsonObject& json) {
    RecordingInfo info;
    info.id = json.value("id").toString();
    info.cameraId = json.value("cameraId").toString();
    info.startTime = parseTime(json.value("startTime").toString());
    info.endTime = parseTime(json.value("endTime").toString());
    info.fileSize = static_cast<int64_t>(json.value("fileSize").toDouble());
    info.hasAudio = json.value("hasAudio").toBool();
    return info;
}

CaptureInfo captureFromJson(const QJsonObject& json) {
    CaptureInfo info;
    info.id = static_cast<qint64>(json.value("id").toDouble());
    info.cameraId = json.value("cameraId").toString();
    info.time = parseTime(json.value("time").toString());
    info.width = json.value("width").toInt();
    info.height = json.value("height").toInt();
    info.source = json.value("source").toString();
    info.status = json.value("status").toString();
    info.summary = json.value("summary").toString();
    if (json.value("hasImage").toBool()) {
        info.imagePath = "1";
    }
    return info;
}

CameraEvent cameraEventFromJson(const QJsonObject& json) {
    CameraEvent event;
    event.id = json.value("id").toString();
    event.cameraId = json.value("cameraId").toString();
    event.time = parseTime(json.value("time").toString());
    event.deviceTime = parseTime(json.value("deviceTime").toString());
    event.topic = json.value("topic").toString();
    event.operation = json.value("operation").toString();
    event.source = json.value("source").toString();
    event.data = json.value("data").toString();
    return event;
}

} // namespace ApiJson
