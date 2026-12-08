// system_settings.exe: 시스템 설정 모듈만 단독으로 띄운다.
// "Sys. Settings" 탭의 화면(일반, 사용자·로그인, 저장 공간, 네트워크/ONVIF)을 VMS.exe 없이 실행하고 디버깅할 수 있다.
// VMS.exe 와 같은 설정 파일(%APPDATA%/VMS/VMS/settings.ini)과 같은 DB(vms.db 의 users 테이블)를 쓴다.
// DB 는 WAL 이고 여기서는 users 테이블만 쓰므로 VMS.exe 나 엔진과 함께 띄워도 된다. 다만 실행 중인 VMS.exe 는
// 여기서 바꾼 설정을 자기 설정 탭을 다시 열거나 다음 동작(검색, 스트림 열기) 때에야 읽는다.
//
// 로그인을 요구하도록 설정되어 있으면 여기서도 관리자 로그인을 묻는다.
//   --no-login    로그인을 건너뛴다. 디버깅과, 관리자 비밀번호를 잃었을 때의 복구용이다.
//   --page <n>    처음 보여 줄 페이지 번호(0 부터). 한 페이지를 반복해서 볼 때 쓴다.

#include <QApplication>
#include <QCommandLineParser>
#include <QDebug>
#include <QListWidget>
#include <QMainWindow>
#include <QMessageBox>
#include <QStatusBar>

#include "app_language.h"
#include "app_log.h"
#include "app_settings.h"
#include "app_theme.h"
#include "database.h"
#include "device_registry.h"
#include "login_dialog.h"
#include "system_settings_widget.h"

int main(int argc, char* argv[]) {
    // 설정 파일과 DB 위치를 VMS.exe 와 맞추기 위해 조직/앱 이름을 똑같이 둔다. 로그 파일만 따로 쓴다.
    QCoreApplication::setOrganizationName("VMS");
    QCoreApplication::setOrganizationDomain("vms.local");
    QCoreApplication::setApplicationName("VMS");
    QCoreApplication::setApplicationVersion("1.0.0");

    installAppLog("system_settings_debug.log");
    qInfo() << "Starting System Settings...";

    QApplication app(argc, argv);

    QCommandLineParser parser;
    parser.setApplicationDescription("VMS system settings (standalone).");
    parser.addHelpOption();
    QCommandLineOption noLoginOpt("no-login", "Skip the login even when login is required (debugging / recovery).");
    QCommandLineOption pageOpt("page", "Page to show first (0 = General).", "index", "0");
    parser.addOptions({noLoginOpt, pageOpt});
    parser.process(app);

    installAppLanguage();
    applyDarkTheme();

    Database database;
    const QString dbPath = DeviceRegistry::defaultDatabasePath();
    const bool dbOpen = database.open(dbPath);
    if (!dbOpen) {
        qCritical() << "Failed to open database:" << dbPath;
        QMessageBox::warning(nullptr, QObject::tr("System Settings"),
                             QObject::tr("Failed to open the database:\n%1\n\n"
                                         "Users cannot be managed; the other settings still work.").arg(dbPath));
    }

    UserAccount currentUser;
    if (AppSettings().requireLogin()) {
        if (parser.isSet(noLoginOpt)) {
            qWarning() << "Login skipped by --no-login";
        } else {
            LoginDialog login(&database);
            login.setAdministratorOnly(true);
            if (login.exec() != QDialog::Accepted) {
                qInfo() << "Login cancelled.";
                return 0;
            }
            currentUser = login.user();
        }
    }

    QMainWindow window;
    window.setWindowTitle("VMS System Settings");
    window.resize(1000, 760);

    auto* widget = new SystemSettingsWidget(&window);
    widget->setDatabase(&database);
    widget->setCurrentUser(currentUser);
    window.setCentralWidget(widget);

    // 왼쪽 페이지 목록은 위젯 안에 하나뿐인 QListWidget 이다.
    if (auto* pageList = widget->findChild<QListWidget*>()) {
        pageList->setCurrentRow(qBound(0, parser.value(pageOpt).toInt(), pageList->count() - 1));
    }

    window.statusBar()->showMessage(QObject::tr("Settings file: %1").arg(AppSettings::filePath()));
    QObject::connect(widget, &SystemSettingsWidget::settingsApplied, &window, [&window]() {
        qInfo() << "Settings applied.";
        window.statusBar()->showMessage(QObject::tr("Saved: %1").arg(AppSettings::filePath()), 5000);
    });

    window.show();
    const int result = app.exec();

    qInfo() << "System Settings closed.";
    return result;
}
