#include "ptz_service.h"

#include <QDebug>
#include <QTimer>

#include "api_json.h"
#include "camera_directory.h"
#include "device_registry.h"
#include "onvif_client.h"
#include "onvif_json.h"

PtzService::PtzService(DeviceRegistry* registry, QObject* parent)
    : QObject(parent)
    , m_registry(registry)
{
    // 주소나 계정이 바뀌었을 수 있다. 다음 요청에서 다시 묻는다.
    connect(m_registry, &CameraDirectory::cameraUpdated, this, &PtzService::forget);
    connect(m_registry, &CameraDirectory::cameraRemoved, this, &PtzService::forget);
}

QJsonObject PtzService::statusBody(const Entry& entry) {
    return QJsonObject{
        {"supported", entry.state == State::Ready},
        {"reason", entry.reason},
    };
}

// 그 카메라의 항목을 돌려준다. 없으면 만들고 카메라에 묻기 시작한다. 카메라가 없으면 nullptr 과 오류.
PtzService::Entry* PtzService::entryFor(const QString& cameraId, int* errorStatus, QJsonObject* errorBody) {
    if (!m_registry->contains(cameraId)) {
        *errorStatus = 404;
        *errorBody = ApiJson::error("camera_not_found", QString("Camera %1 does not exist").arg(cameraId));
        return nullptr;
    }
    Entry* entry = m_entries.value(cameraId);
    if (entry) {
        return entry;
    }

    entry = new Entry;
    m_entries.insert(cameraId, entry);
    entry->client = new OnvifClient(this);
    entry->stopTimer = new QTimer(entry->client);
    entry->stopTimer->setSingleShot(true);
    entry->stopTimer->setInterval(AUTO_STOP_MS);
    connect(entry->stopTimer, &QTimer::timeout, this, [this, cameraId]() {
        Entry* current = m_entries.value(cameraId);
        if (current && current->moving) {
            qWarning().noquote() << QString("PTZ: no command for %1 s while camera %2 was moving - sending Stop")
                                        .arg(AUTO_STOP_MS / 1000).arg(cameraId);
            send(cameraId, current, PtzAction::Stop, 0.0f);
        }
    });

    if (m_registry->getCamera(cameraId).type != CameraType::ONVIF) {
        entry->state = State::Unsupported;
        entry->reason = "not_onvif";
    } else {
        resolve(cameraId);
    }
    return entry;
}

// GetCapabilities 로 PTZ 서비스 주소를, GetProfiles 로 PTZ 설정이 붙은 프로파일을 찾는다.
void PtzService::resolve(const QString& cameraId) {
    Entry* entry = m_entries.value(cameraId);
    const CameraInfo camera = m_registry->getCamera(cameraId);
    OnvifClient* client = entry->client;
    client->setCredentials(camera.username, camera.password);

    connect(client, &OnvifClient::capabilitiesReceived, this, [this, cameraId, client](const OnvifCapabilities& value) {
        Entry* current = m_entries.value(cameraId);
        if (!current || current->client != client || current->state != State::Resolving) {
            return;
        }
        if (value.ptzServiceUrl.isEmpty()) {
            resolved(cameraId, State::Unsupported, "no_ptz_service");
            return;
        }
        if (value.mediaServiceUrl.isEmpty()) {
            resolveFailed(cameraId, 502, ApiJson::error("onvif_error", "The camera did not tell its media service address"));
            return;
        }
        current->ptzUrl = value.ptzServiceUrl;
        client->getProfiles(value.mediaServiceUrl);
    });
    connect(client, &OnvifClient::profilesReceived, this, [this, cameraId, client](const QList<OnvifProfile>& profiles) {
        Entry* current = m_entries.value(cameraId);
        if (!current || current->client != client || current->state != State::Resolving) {
            return;
        }
        for (const OnvifProfile& profile : profiles) {
            if (profile.hasPtz) {
                current->profileToken = profile.token;
                resolved(cameraId, State::Ready, QString());
                return;
            }
        }
        resolved(cameraId, State::Unsupported, "no_ptz_profile");
    });
    connect(client, &OnvifClient::error, this, [this, cameraId, client](const QString& message) {
        Entry* current = m_entries.value(cameraId);
        if (!current || current->client != client) {
            return;
        }
        if (current->state == State::Resolving) {
            resolveFailed(cameraId, 502, ApiJson::error("onvif_error", message));
        } else {
            // 움직이라는 요청에는 이미 답했다. 로그로만 남긴다.
            qWarning().noquote() << QString("PTZ: camera %1 refused a command: %2").arg(cameraId, message);
        }
    });
    QTimer::singleShot(TIMEOUT_MS, client, [this, cameraId, client]() {
        Entry* current = m_entries.value(cameraId);
        if (current && current->client == client && current->state == State::Resolving) {
            resolveFailed(cameraId, 504, ApiJson::error("camera_timeout", "The camera did not answer in time"));
        }
    });

    client->getCapabilities(camera.getOnvifUrl());
}

void PtzService::resolved(const QString& cameraId, State state, const QString& reason) {
    Entry* entry = m_entries.value(cameraId);
    entry->state = state;
    entry->reason = reason;
    if (state == State::Ready) {
        qInfo().noquote() << QString("PTZ: camera %1 can be moved (profile %2)").arg(cameraId, entry->profileToken);
    } else {
        qInfo().noquote() << QString("PTZ: camera %1 has no PTZ (%2)").arg(cameraId, reason);
    }

    const QList<Reply> statusWaiters = entry->statusWaiters;
    const QList<Reply> moveWaiters = entry->moveWaiters;
    entry->statusWaiters.clear();
    entry->moveWaiters.clear();

    if (state == State::Ready && entry->hasPending) {
        send(cameraId, entry, entry->pendingAction, entry->pendingSpeed);
    }
    entry->hasPending = false;

    const QJsonObject body = statusBody(*entry);
    for (const Reply& reply : statusWaiters) {
        reply(200, body);
    }
    for (const Reply& reply : moveWaiters) {
        if (state == State::Ready) {
            reply(200, QJsonObject());
        } else {
            reply(409, ApiJson::error("ptz_not_supported", QString("This camera has no PTZ (%1)").arg(reason)));
        }
    }
}

// 카메라가 답하지 않았다. 기다리던 요청에 오류를 돌려주고 항목을 버린다 (다음 요청에서 다시 묻는다).
void PtzService::resolveFailed(const QString& cameraId, int httpStatus, const QJsonObject& body) {
    Entry* entry = m_entries.take(cameraId);
    if (!entry) {
        return;
    }
    qWarning().noquote() << QString("PTZ: could not ask camera %1: %2")
                                .arg(cameraId, body.value("error").toObject().value("message").toString());
    const QList<Reply> waiters = entry->statusWaiters + entry->moveWaiters;
    entry->client->deleteLater();
    delete entry;
    for (const Reply& reply : waiters) {
        reply(httpStatus, body);
    }
}

void PtzService::status(const QString& cameraId, Reply reply) {
    int errorStatus = 0;
    QJsonObject errorBody;
    Entry* entry = entryFor(cameraId, &errorStatus, &errorBody);
    if (!entry) {
        reply(errorStatus, errorBody);
        return;
    }
    if (entry->state == State::Resolving) {
        entry->statusWaiters.append(reply);
        return;
    }
    reply(200, statusBody(*entry));
}

void PtzService::move(const QString& cameraId, PtzAction action, float speed, Reply reply) {
    int errorStatus = 0;
    QJsonObject errorBody;
    Entry* entry = entryFor(cameraId, &errorStatus, &errorBody);
    if (!entry) {
        reply(errorStatus, errorBody);
        return;
    }
    speed = qBound(0.05f, speed, 1.0f);

    switch (entry->state) {
    case State::Resolving:
        entry->hasPending = true;
        entry->pendingAction = action;
        entry->pendingSpeed = speed;
        entry->moveWaiters.append(reply);
        return;
    case State::Unsupported:
        reply(409, ApiJson::error("ptz_not_supported", QString("This camera has no PTZ (%1)").arg(entry->reason)));
        return;
    case State::Ready:
        send(cameraId, entry, action, speed);
        // 누르는 동안 연달아 온다. 카메라의 응답을 기다리지 않고 바로 답한다.
        reply(200, QJsonObject());
        return;
    }
}

void PtzService::send(const QString& cameraId, Entry* entry, PtzAction action, float speed) {
    const CameraInfo camera = m_registry->getCamera(cameraId);
    entry->client->setCredentials(camera.username, camera.password);
    entry->client->ptzMove(entry->ptzUrl, entry->profileToken, action, speed);

    const bool moving = action != PtzAction::Stop;
    if (moving != entry->moving) {
        qInfo().noquote() << QString("PTZ: camera %1 %2").arg(cameraId, moving
            ? QString("moving (%1, speed %2)").arg(OnvifJson::ptzActionName(action)).arg(speed, 0, 'f', 2)
            : QString("stopped"));
    }
    entry->moving = moving;
    if (moving) {
        entry->stopTimer->start();
    } else {
        entry->stopTimer->stop();
    }
}

void PtzService::forget(const QString& cameraId) {
    Entry* entry = m_entries.take(cameraId);
    if (!entry) {
        return;
    }
    if (entry->moving) {
        // 움직이는 채로 잊으면 멈출 길이 없다. 알고 있는 주소와 마지막에 쓴 계정으로 Stop 을 보내 둔다
        // (삭제된 카메라는 등록부에 이미 없다).
        entry->client->ptzMove(entry->ptzUrl, entry->profileToken, PtzAction::Stop, 0.0f);
    }
    const QList<Reply> waiters = entry->statusWaiters + entry->moveWaiters;
    // 방금 보낸 요청이 나갈 시간을 준다.
    QTimer::singleShot(10 * 1000, entry->client, &QObject::deleteLater);
    entry->stopTimer->stop();
    entry->client->disconnect(this);
    delete entry;
    for (const Reply& reply : waiters) {
        reply(409, ApiJson::error("camera_changed", "The camera was changed while it was being asked; try again"));
    }
}
