// device_manager.exe: 장치 관리 모듈만 단독으로 띄운다.
// 카메라 검색, 추가(미리보기 포함), 수정, 삭제, IP 변경을 VMS.exe 없이 실행하고 디버깅할 수 있다.
// VMS.exe 와 마찬가지로 엔진(vms_engine.exe)의 클라이언트다: DB 와 카메라는 엔진이 다루고 이 프로그램은
// 엔진 API 로 요청만 한다. 그래서 VMS.exe 와 동시에 띄워도 된다. 엔진이 떠 있어야 동작한다.

#include <QApplication>
#include <QCommandLineParser>
#include <QDebug>
#include <QLabel>
#include <QMainWindow>
#include <QStatusBar>

#include "add_camera_dialog.h"
#include "app_language.h"
#include "app_log.h"
#include "app_settings.h"
#include "app_theme.h"
#include "device_manage_widget.h"
#include "engine_camera_editor.h"
#include "engine_client.h"
#include "engine_settings_mirror.h"
#include "remote_device_discovery.h"
#include "remote_device_registry.h"
#include "remote_onvif_client.h"

extern "C" {
#include <libavformat/avformat.h>
}

int main(int argc, char* argv[]) {
    // 설정 파일 위치를 VMS.exe 와 맞추기 위해 조직/앱 이름을 똑같이 둔다. 로그 파일만 따로 쓴다.
    QCoreApplication::setOrganizationName("VMS");
    QCoreApplication::setOrganizationDomain("vms.local");
    QCoreApplication::setApplicationName("VMS");
    QCoreApplication::setApplicationVersion("1.0.0");

    installAppLog("device_manager_debug.log");
    qInfo() << "Starting Device Manager...";

    avformat_network_init();   // 장치 추가 대화상자의 미리보기가 RTSP 를 연다.

    QApplication app(argc, argv);

    QCommandLineParser parser;
    parser.setApplicationDescription("VMS device manager (standalone client of the engine).");
    parser.addHelpOption();
    QCommandLineOption engineOpt("engine", "Engine URL to use instead of the configured one.", "url");
    parser.addOption(engineOpt);
    parser.process(app);

    installAppLanguage();   // 시스템 설정(General)의 언어
    applyDarkTheme();

    int result;
    {
        EngineClient engine;
        RemoteDeviceRegistry cameras(&engine);
        EngineCameraEditor editor(&engine);
        RemoteOnvifClient onvifClient(&engine);
        RemoteDeviceDiscovery discovery(&engine);
        AddCameraDialog::setPreviewEngine(&engine);
        AddCameraDialog::setGroupDirectory(&cameras);

        const QString engineUrl = parser.value(engineOpt);
        engine.setServerUrl(QUrl(engineUrl.isEmpty() ? AppSettings().engineUrl() : engineUrl));
        engine.setRetryFirstConnect(true);   // 엔진이 아직 안 떠 있으면 뜰 때까지 시도한다
        engine.setEventTopics({"camera.*", "discovery.*", "settings.*"});
        // 검색 프로토콜, 카메라 기본 계정 같은 값은 엔진의 설정을 쓴다 (엔진이 다른 PC 여도 맞게).
        EngineSettingsMirror engineSettings(&engine);

        QMainWindow window;
        window.setWindowTitle("VMS Device Manager");
        window.resize(1200, 800);

        auto* widget = new DeviceManageWidget(&window);
        widget->setCameraDirectory(&cameras);
        widget->setCameraEditor(&editor);
        widget->setOnvifClient(&onvifClient);
        widget->setDiscoveryGateway(&discovery);
        window.setCentralWidget(widget);

        auto* engineLabel = new QLabel(&window);
        window.statusBar()->addPermanentWidget(engineLabel);
        const auto showEngineState = [&engine, engineLabel]() {
            const QString address = engine.serverUrl().toString();
            engineLabel->setText(engine.isConnected() ? QObject::tr("app.status_engine").arg(address)
                                                      : QObject::tr("app.status_engine_connecting").arg(address));
        };
        QObject::connect(&engine, &EngineClient::stateChanged, &window, showEngineState);
        showEngineState();

        QObject::connect(&cameras, &RemoteDeviceRegistry::loaded, &window, [&cameras]() {
            qInfo() << "Device Manager: camera list received from the engine:" << cameras.cameraCount();
        });
        QObject::connect(&editor, &CameraEditor::failed, &window, [&window](const QString& code, const QString& message) {
            window.statusBar()->showMessage(QString("%1: %2").arg(code, message), 8000);
        });
        QObject::connect(&onvifClient, &OnvifGateway::deviceDiscovered, &window,
                         [&window](const OnvifDevice& device) {
                             window.statusBar()->showMessage(
                                 QObject::tr("common.found_device").arg(device.name, device.address), 3000);
                         });

        engine.connectToEngine();
        window.show();
        result = app.exec();

        AddCameraDialog::setPreviewEngine(nullptr);
        AddCameraDialog::setGroupDirectory(nullptr);
        engine.disconnectFromEngine();
    }

    qInfo() << "Cleaning up...";
    avformat_network_deinit();

    return result;
}
