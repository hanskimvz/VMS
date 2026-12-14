#ifndef API_JSON_H
#define API_JSON_H

#include <QDateTime>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include "camera.h"
#include "camera_event.h"
#include "capture_info.h"
#include "recording_info.h"
#include "user_account.h"

// 엔진 API 가 주고받는 JSON 형식 (doc/engine-architecture.md 6.4절).
// 필드 이름은 camelCase, 시각은 UTC ISO 8601(밀리초), 열거형은 소문자 문자열이다.
// 만드는 함수는 엔진(engine_api)이, 읽는 함수(...FromJson)는 클라이언트(engine_client)가 쓴다.
// 형식을 바꿀 때는 양쪽을 여기서 함께 고친다.
namespace ApiJson {

// 유효하지 않은 시각은 null 이 된다.
QJsonValue time(const QDateTime& value);
// 형식이 틀리면 invalid QDateTime.
QDateTime parseTime(const QString& text);

const char* roleName(UserRole role);
const char* statusName(CameraStatus status);
const char* streamStateName(StreamState state);
const char* cameraTypeName(CameraType type);

// includeConnection: 접속 정보(ip, 계정 이름, RTSP 주소)를 넣는다. 관리자에게만 true.
// 비밀번호는 어떤 경우에도 넣지 않는다 (hasPassword 만).
QJsonObject camera(const CameraInfo& info, bool includeConnection);
// camera.status 이벤트의 data
QJsonObject cameraStatus(const CameraInfo& info);
// 해시는 넣지 않는다.
QJsonObject user(const UserAccount& account);
// 파일 경로는 넣지 않는다. 녹화 중이면 endTime 이 null.
QJsonObject recording(const RecordingInfo& info);
QJsonObject cameraEvent(const CameraEvent& event);
// 엔진 PC 의 파일 경로는 넣지 않는다. 그림은 GET /captures/{id}/thumbnail|image 로 받는다. hasImage: 분석용 이미지가 남아 있는지.
QJsonObject capture(const CaptureInfo& info);

// --- 카메라 쓰기 (POST /cameras, PUT /cameras/{id} 의 본문) ---

// 클라이언트가 보내는 본문. 바꿀 수 있는 필드만 담는다(id 와 상태는 없다).
// 요청에서만 비밀번호가 오간다: includePassword 가 false 면 password 를 빼서 엔진이 기존 값을 유지한다.
QJsonObject cameraWrite(const CameraInfo& info, bool includePassword);
// 엔진이 받은 본문을 info 에 덮어쓴다. 본문에 없는 필드는 그대로 둔다(PUT 은 부분 수정이다).
// 형식이나 값이 틀리면 설명을 돌려주고, 그때 info 는 일부만 바뀌어 있을 수 있으니 버려야 한다. 문제없으면 빈 문자열.
QString applyCameraWrite(CameraInfo& info, const QJsonObject& json);

// --- 읽기 (클라이언트). 없는 필드는 기본값으로 둔다. ---

UserRole roleFromName(const QString& name);
CameraStatus statusFromName(const QString& name);
StreamState streamStateFromName(const QString& name);
CameraType cameraTypeFromName(const QString& name);

// 관리자가 아니면 접속 정보 필드가 오지 않는다. 비밀번호는 항상 비어 있다.
CameraInfo cameraFromJson(const QJsonObject& json);
// camera.status 이벤트의 data 를 이미 가진 카메라 정보에 덮어쓴다.
void applyCameraStatus(CameraInfo& info, const QJsonObject& json);
UserAccount userFromJson(const QJsonObject& json);
RecordingInfo recordingFromJson(const QJsonObject& json);
CameraEvent cameraEventFromJson(const QJsonObject& json);
// imagePath / thumbPath 는 채워지지 않는다. hasImage 가 true 면 imagePath 에 "1" 을 넣는다.
CaptureInfo captureFromJson(const QJsonObject& json);

// { "error": { "code": ..., "message": ... } }
QJsonObject error(const QString& code, const QString& message);

} // namespace ApiJson

#endif // API_JSON_H
