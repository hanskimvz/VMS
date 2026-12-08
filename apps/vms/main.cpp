#include <QApplication>
#include <QDebug>
#include <QMessageBox>
#include "app_language.h"
#include "app_log.h"
#include "app_settings.h"
#include "database.h"
#include "login_dialog.h"
#include "main_window.h"

extern "C" {
#include <libavformat/avformat.h>
}

int main(int argc, char *argv[]) {
    // QStandardPaths 가 앱 이름을 알아야 하므로 QApplication 생성 전에 정적으로 설정한다.
    QCoreApplication::setOrganizationName("VMS");
    QCoreApplication::setOrganizationDomain("vms.local");
    QCoreApplication::setApplicationName("VMS");
    QCoreApplication::setApplicationVersion("1.0.0");

    installAppLog("vms_debug.log");

    qInfo() << "Starting VMS...";

    avformat_network_init();

    QApplication app(argc, argv);

    // 시스템 설정(General)의 언어. 창을 만들기 전에 번역을 설치해야 tr() 이 그 언어로 나온다.
    installAppLanguage();

    int result = 0;
    {
        // 창(과 그 안의 스트림 세션)이 avformat_network_deinit() 전에 정리되도록 범위를 둔다.
        MainWindow mainWindow;

        // 시스템 설정(Users & Login)에서 로그인을 요구하면 창을 보여 주기 전에 묻는다.
        // 사용자는 vms.db 에 있으므로 DB 를 열지 못하면 확인할 방법이 없다. 그때는 들여보내지 않는다.
        bool proceed = true;
        if (AppSettings().requireLogin()) {
            LoginDialog login(mainWindow.database());
            if (login.exec() == QDialog::Accepted) {
                mainWindow.setCurrentUser(login.user());
            } else {
                qInfo() << "Login cancelled, exiting.";
                proceed = false;
            }
        }

        if (proceed) {
            if (AppSettings().startMaximized()) {
                mainWindow.showMaximized();
            } else {
                mainWindow.show();
            }
            result = app.exec();
        }
    }

    qInfo() << "Cleaning up...";
    avformat_network_deinit();

    return result;
}
