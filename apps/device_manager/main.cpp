// device_manager.exe: 장치 관리 모듈만 단독으로 띄운다.
// 카메라 검색, 추가(미리보기 포함), 수정, 삭제, IP 변경을 VMS.exe 없이 실행하고 디버깅할 수 있다.
// VMS.exe 와 같은 DB(%APPDATA%/VMS/VMS/vms.db)를 쓴다. 두 프로그램은 서로의 변경을 실행 중에 알지 못하므로
// 동시에 띄우지 않는다.

#include <QApplication>
#include <QDebug>
#include <QMainWindow>
#include <QMessageBox>
#include <QStatusBar>

#include "app_language.h"
#include "app_log.h"
#include "app_theme.h"
#include "device_manage_widget.h"
#include "device_registry.h"
#include "onvif_client.h"
#include "stream_manager.h"

extern "C" {
#include <libavformat/avformat.h>
}

int main(int argc, char* argv[]) {
    // DB 위치를 VMS.exe 와 맞추기 위해 조직/앱 이름을 똑같이 둔다. 로그 파일만 따로 쓴다.
    QCoreApplication::setOrganizationName("VMS");
    QCoreApplication::setOrganizationDomain("vms.local");
    QCoreApplication::setApplicationName("VMS");
    QCoreApplication::setApplicationVersion("1.0.0");

    installAppLog("device_manager_debug.log");
    qInfo() << "Starting Device Manager...";

    avformat_network_init();   // 미리보기와 스트림 헬스 체크가 RTSP 를 연다.

    QApplication app(argc, argv);
    installAppLanguage();   // 시스템 설정(General)의 언어
    applyDarkTheme();

    int result;
    {
        DeviceRegistry registry;
        StreamManager streams(&registry);   // 라이브 세션은 쓰지 않고 "Connect State" 열을 채우는 헬스 체크만 쓴다.
        OnvifClient onvifClient;

        QMainWindow window;
        window.setWindowTitle("VMS Device Manager");
        window.resize(1200, 800);

        auto* widget = new DeviceManageWidget(&window);
        widget->setDeviceRegistry(&registry);
        widget->setOnvifClient(&onvifClient);
        window.setCentralWidget(widget);

        QObject::connect(&onvifClient, &OnvifClient::deviceDiscovered, &window,
                         [&window](const OnvifDevice& device) {
                             window.statusBar()->showMessage(
                                 QObject::tr("Found: %1 (%2)").arg(device.name, device.address), 3000);
                         });

        const QString dbPath = DeviceRegistry::defaultDatabasePath();
        if (registry.initialize(dbPath)) {
            widget->refreshAddedDevices();
            streams.startHealthMonitoring();
            window.statusBar()->showMessage(QObject::tr("Database: %1").arg(dbPath));
        } else {
            qCritical() << "Failed to open device database:" << dbPath;
            QMessageBox::critical(nullptr, QObject::tr("Device Manager"),
                                  QObject::tr("Failed to open the device database:\n%1").arg(dbPath));
        }

        window.show();
        result = app.exec();
    }

    qInfo() << "Cleaning up...";
    avformat_network_deinit();

    return result;
}
