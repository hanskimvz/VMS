// event_monitor.exe: 엔진(vms_engine.exe)에 접속해서 보이는 것을 콘솔에 찍는다.
//   - 접속 상태 변화 (끊기면 자동으로 다시 붙는 과정 포함)
//   - 카메라 목록과 그 변화 (RemoteDeviceRegistry 의 시그널)
//   - 이벤트 채널로 오는 모든 알림의 원문
// 엔진 API 와 engine_client 라이브러리를 화면 없이 확인하는 용도다. Ctrl+C 로 끝낸다.
//
//   event_monitor.exe                                   같은 PC 의 엔진, 계정 없이
//   event_monitor.exe --url http://192.168.0.10:8600 --user admin --password ****
//   event_monitor.exe --topics camera.*,system.alert    받을 알림 종류를 줄인다

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QJsonDocument>
#include <QMetaEnum>
#include <QTextStream>
#include <QTimer>

#include "api_json.h"
#include "engine_client.h"
#include "remote_device_registry.h"

#ifdef Q_OS_WIN
#include <windows.h>

static BOOL WINAPI consoleCtrlHandler(DWORD) {
    if (QCoreApplication::instance()) {
        QMetaObject::invokeMethod(QCoreApplication::instance(), "quit", Qt::QueuedConnection);
    }
    return TRUE;
}
#endif

static void print(const QString& line) {
    static QTextStream out(stdout);
    out << QDateTime::currentDateTime().toString("HH:mm:ss.zzz") << "  " << line << Qt::endl;
}

static QString describe(const CameraInfo& info) {
    return QString("%1 \"%2\" %3 [%4, main %5, sub %6]%7")
        .arg(info.id, info.name, info.model,
             ApiJson::statusName(info.status),
             ApiJson::streamStateName(info.mainStreamState),
             ApiJson::streamStateName(info.subStreamState),
             info.recording ? " REC" : "");
}

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName("event_monitor");

    QCommandLineParser parser;
    parser.setApplicationDescription("Connects to the VMS engine and prints the camera list and every pushed event.");
    parser.addHelpOption();
    QCommandLineOption urlOpt("url", "Engine address.", "url", EngineClient::defaultServerUrl().toString());
    QCommandLineOption userOpt("user", "Login name (omit for the local no-account login).", "name");
    QCommandLineOption passwordOpt("password", "Password.", "password");
    QCommandLineOption topicsOpt("topics", "Comma separated event filter, e.g. camera.*,event.camera.", "list");
    QCommandLineOption durationOpt("duration", "Exit after N seconds (for testing).", "seconds", "0");
    parser.addOptions({urlOpt, userOpt, passwordOpt, topicsOpt, durationOpt});
    parser.process(app);

    EngineClient client;
    client.setServerUrl(QUrl(parser.value(urlOpt)));
    if (parser.isSet(topicsOpt)) {
        client.setEventTopics(parser.value(topicsOpt).split(',', Qt::SkipEmptyParts));
    }
    RemoteDeviceRegistry registry(&client);

    QObject::connect(&client, &EngineClient::stateChanged, &app, [](EngineClient::State state) {
        print(QString("state: %1").arg(QMetaEnum::fromType<EngineClient::State>().valueToKey(static_cast<int>(state))));
    });
    QObject::connect(&client, &EngineClient::connected, &app, [&client]() {
        const EngineInfo info = client.engineInfo();
        const UserAccount user = client.currentUser();
        print(QString("connected: engine \"%1\" version %2, api v%3, user %4 (%5)")
            .arg(info.name, info.version).arg(info.apiVersion)
            .arg(user.username, ApiJson::roleName(user.role)));
    });
    QObject::connect(&client, &EngineClient::connectionLost, &app, [](const QString& reason) {
        print(QString("connection lost: %1 (retrying)").arg(reason));
    });
    QObject::connect(&client, &EngineClient::connectFailed, &app, [&app](const ApiResult& error) {
        print(QString("cannot connect: %1 - %2").arg(error.errorCode, error.errorMessage));
        app.exit(2);
    });
    QObject::connect(&client, &EngineClient::eventReceived, &app,
        [](const QString& type, const QJsonObject& data, const QDateTime&) {
            print(QString("event %1 %2").arg(type,
                QString::fromUtf8(QJsonDocument(data).toJson(QJsonDocument::Compact))));
        });

    QObject::connect(&registry, &RemoteDeviceRegistry::loaded, &app, [&registry]() {
        print(QString("cameras: %1").arg(registry.cameraCount()));
    });
    QObject::connect(&registry, &RemoteDeviceRegistry::cameraAdded, &app, [&registry](const QString& id) {
        print("  + " + describe(registry.getCamera(id)));
    });
    QObject::connect(&registry, &RemoteDeviceRegistry::cameraUpdated, &app, [&registry](const QString& id) {
        print("  ~ " + describe(registry.getCamera(id)));
    });
    QObject::connect(&registry, &RemoteDeviceRegistry::cameraRemoved, &app, [](const QString& id) {
        print("  - " + id);
    });
    QObject::connect(&registry, &RemoteDeviceRegistry::cameraStatusChanged, &app, [&registry](const QString& id, CameraStatus) {
        print("  s " + describe(registry.getCamera(id)));
    });
    QObject::connect(&registry, &RemoteDeviceRegistry::loadFailed, &app, [](const QString& code, const QString& message) {
        print(QString("cannot load cameras: %1 - %2").arg(code, message));
    });

    const int durationSeconds = qMax(0, parser.value(durationOpt).toInt());
    if (durationSeconds > 0) {
        QTimer::singleShot(durationSeconds * 1000, &app, &QCoreApplication::quit);
    }
#ifdef Q_OS_WIN
    SetConsoleCtrlHandler(consoleCtrlHandler, TRUE);
#endif

    client.connectToEngine(parser.value(userOpt), parser.value(passwordOpt));
    const int result = app.exec();
    client.disconnectFromEngine();
    return result;
}
