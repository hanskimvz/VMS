#include "discovery_service.h"

#include <QDebug>
#include <QHostAddress>
#include <QTimer>
#include <QUuid>

#include "app_settings.h"
#include "device_discovery.h"
#include "event_channel.h"
#include "onvif_client.h"
#include "onvif_json.h"

DiscoveryService::DiscoveryService(EventChannel* events, QObject* parent)
    : QObject(parent)
    , m_events(events)
{
}

DiscoveryService::~DiscoveryService() {
    // 검색 객체는 이 객체의 자식이라 함께 지워진다. 끝났다는 알림은 보내지 않는다(엔진이 멈추는 중이다).
    m_jobs.clear();
}

QString DiscoveryService::start(const QJsonObject& request, QString* errorCode, QString* errorMessage) {
    int running = 0;
    for (const Job& job : std::as_const(m_jobs)) {
        running += job.finished ? 0 : 1;
    }
    if (running >= MAX_JOBS) {
        *errorCode = "too_many_requests";
        *errorMessage = "Too many discovery jobs are running";
        return QString();
    }

    QString jobId = request.value("jobId").toString().trimmed();
    if (jobId.isEmpty()) {
        jobId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    } else if (m_jobs.contains(jobId)) {
        *errorCode = "invalid_request";
        *errorMessage = "jobId is already in use";
        return QString();
    }

    const AppSettings settings;
    bool onvif = settings.onvifDiscoveryEnabled();
    bool mdns = settings.mdnsDiscoveryEnabled();
    bool ssdp = settings.ssdpDiscoveryEnabled();
    if (request.contains("protocols")) {
        onvif = mdns = ssdp = false;
        const QJsonArray protocols = request.value("protocols").toArray();
        for (const QJsonValue& value : protocols) {
            const QString name = value.toString().toLower();
            onvif = onvif || name == "onvif";
            mdns = mdns || name == "mdns";
            ssdp = ssdp || name == "ssdp";
        }
    }

    QList<QHostAddress> interfaces;
    const QJsonArray interfaceArray = request.value("interfaces").toArray();
    for (const QJsonValue& value : interfaceArray) {
        const QHostAddress address(value.toString());
        if (address.isNull()) {
            *errorCode = "invalid_request";
            *errorMessage = QString("Not an IP address: %1").arg(value.toString());
            return QString();
        }
        interfaces.append(address);
    }

    const int timeoutMs = qBound(1000, request.value("timeoutMs").toInt(settings.discoveryTimeoutMs()), 60000);

    Job job;
    if (onvif) {
        job.onvif = new OnvifClient(this);
        connect(job.onvif, &OnvifClient::deviceDiscovered, this, [this, jobId](const OnvifDevice& device) {
            addDevice(jobId, "onvif", OnvifJson::device(device));
        });
        connect(job.onvif, &OnvifClient::discoveryInfo, this, [this, jobId](const QString& message) {
            m_events->publish("discovery.info", QJsonObject{{"jobId", jobId}, {"message", message}}, UserRole::Administrator);
        });
        connect(job.onvif, &OnvifClient::error, this, [this, jobId](const QString& message) {
            m_events->publish("discovery.error", QJsonObject{{"jobId", jobId}, {"message", message}}, UserRole::Administrator);
        });
        connect(job.onvif, &OnvifClient::discoveryFinished, this, [this, jobId]() { partFinished(jobId, true); });
    }
    if (mdns || ssdp) {
        job.other = new DeviceDiscovery(this);
        job.other->setProtocols(mdns, ssdp);
        connect(job.other, &DeviceDiscovery::deviceDiscovered, this, [this, jobId](const DiscoveredDevice& device) {
            addDevice(jobId, "other", OnvifJson::discoveredDevice(device));
        });
        connect(job.other, &DeviceDiscovery::info, this, [this, jobId](const QString& message) {
            m_events->publish("discovery.info", QJsonObject{{"jobId", jobId}, {"message", message}}, UserRole::Administrator);
        });
        connect(job.other, &DeviceDiscovery::error, this, [this, jobId](const QString& message) {
            m_events->publish("discovery.error", QJsonObject{{"jobId", jobId}, {"message", message}}, UserRole::Administrator);
        });
        connect(job.other, &DeviceDiscovery::discoveryFinished, this, [this, jobId]() { partFinished(jobId, false); });
    }
    OnvifClient* onvifClient = job.onvif;
    DeviceDiscovery* otherDiscovery = job.other;
    m_jobs.insert(jobId, job);

    qInfo().noquote() << QString("Discovery %1 started: onvif=%2 mdns=%3 ssdp=%4 timeout=%5ms interfaces=%6")
        .arg(jobId).arg(onvif).arg(mdns).arg(ssdp).arg(timeoutMs)
        .arg(interfaces.isEmpty() ? QString("all") : QString::number(interfaces.size()));

    // 응답(jobId)이 먼저 나가도록 실제 시작은 이벤트 루프로 돌아간 뒤에 한다.
    // 시작하자마자 끝나는 경우(쓸 인터페이스가 없음)에도 순서가 "응답 → 이벤트"로 유지된다.
    QTimer::singleShot(0, this, [this, jobId, onvifClient, otherDiscovery, timeoutMs, interfaces]() {
        const auto it = m_jobs.constFind(jobId);
        if (it == m_jobs.constEnd() || it->finished) {
            return;
        }
        if (!onvifClient && !otherDiscovery) {
            finish(jobId);   // 고른 프로토콜이 없다
            return;
        }
        if (onvifClient) {
            onvifClient->discover(timeoutMs, interfaces);
        }
        // 위의 discover 가 곧바로 끝나면서 작업 전체가 끝났을 수도 있다. 그때 other 는 이미 지워졌다.
        const auto again = m_jobs.constFind(jobId);
        if (otherDiscovery && again != m_jobs.constEnd() && again->other == otherDiscovery) {
            otherDiscovery->startDiscovery(timeoutMs, interfaces);
        }
    });
    return jobId;
}

bool DiscoveryService::stop(const QString& jobId) {
    auto it = m_jobs.find(jobId);
    if (it == m_jobs.end()) {
        return false;
    }
    if (!it->finished) {
        if (it->onvif) {
            it->onvif->disconnect(this);
            it->onvif->stopDiscovery();
        }
        if (it->other) {
            it->other->disconnect(this);
            it->other->stopDiscovery();
        }
        finish(jobId);
    }
    return true;
}

QJsonObject DiscoveryService::status(const QString& jobId) const {
    const auto it = m_jobs.constFind(jobId);
    if (it == m_jobs.constEnd()) {
        return QJsonObject();
    }
    return QJsonObject{
        {"jobId", jobId},
        {"finished", it->finished},
        {"devices", it->devices},
    };
}

void DiscoveryService::addDevice(const QString& jobId, const QString& kind, const QJsonObject& device) {
    auto it = m_jobs.find(jobId);
    if (it == m_jobs.end() || it->finished) {
        return;
    }
    it->devices.append(QJsonObject{{"kind", kind}, {"device", device}});
    m_events->publish("discovery.device",
        QJsonObject{{"jobId", jobId}, {"kind", kind}, {"device", device}}, UserRole::Administrator);
}

void DiscoveryService::partFinished(const QString& jobId, bool onvifPart) {
    auto it = m_jobs.find(jobId);
    if (it == m_jobs.end() || it->finished) {
        return;
    }
    // 시그널을 낸 객체를 그 슬롯 안에서 바로 지우면 안 되므로 deleteLater 로 넘긴다.
    if (onvifPart && it->onvif) {
        it->onvif->deleteLater();
        it->onvif = nullptr;
    } else if (!onvifPart && it->other) {
        it->other->deleteLater();
        it->other = nullptr;
    }
    if (!it->onvif && !it->other) {
        finish(jobId);
    }
}

void DiscoveryService::finish(const QString& jobId) {
    auto it = m_jobs.find(jobId);
    if (it == m_jobs.end() || it->finished) {
        return;
    }
    it->finished = true;
    if (it->onvif) {
        it->onvif->deleteLater();
        it->onvif = nullptr;
    }
    if (it->other) {
        it->other->deleteLater();
        it->other = nullptr;
    }
    qInfo().noquote() << QString("Discovery %1 finished: %2 device(s)").arg(jobId).arg(it->devices.size());
    m_events->publish("discovery.finished", QJsonObject{{"jobId", jobId}}, UserRole::Administrator);

    QTimer::singleShot(KEEP_FINISHED_MS, this, [this, jobId]() { m_jobs.remove(jobId); });
}
