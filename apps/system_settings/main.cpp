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
#include <QStatusBar>
#include <QTimer>

#include "app_language.h"
#include "app_log.h"
#include "app_settings.h"
#include "app_theme.h"
#include "database.h"
#include "device_registry.h"
#include "engine_client.h"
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
    QCommandLineOption engineOpt("engine", "Engine URL to use instead of the configured one.", "url");
    // 시험용: 엔진에서 설정을 받으면 고치지 않고 그대로 한 번 Apply 한다 (화면을 누르지 않고 저장 경로를 확인).
    QCommandLineOption applyOpt("apply-once", "Apply the settings once, unchanged, as soon as they are loaded (testing).");
    // 시험용: N 초 뒤 창을 PNG 로 저장하고 끝낸다 (VMS.exe 의 --screenshot 과 같다).
    QCommandLineOption screenshotOpt("screenshot", "Save a picture of the window to this PNG file, then exit.", "file");
    QCommandLineOption screenshotDelayOpt("screenshot-delay", "Seconds to wait before --screenshot (default 4).", "seconds", "4");
    parser.addOptions({noLoginOpt, pageOpt, engineOpt, applyOpt, screenshotOpt, screenshotDelayOpt});
    parser.process(app);

    installAppLanguage();
    applyDarkTheme();

    UserAccount currentUser;
    if (AppSettings().requireLogin()) {
        if (parser.isSet(noLoginOpt)) {
            qWarning() << "Login skipped by --no-login";
        } else {
            // 로그인은 아직 이 PC 의 DB 로 확인한다. 이때만, 읽기 전용으로 연다: 설정과 사용자는 엔진이 관리하고
            // 이 프로그램은 DB 파일을 만들지도 스키마를 올리지도 않는다. 열지 못하면 대화상자가 그 사실을 알린다.
            Database database;
            const QString dbPath = DeviceRegistry::defaultDatabasePath();
            if (!database.openReadOnly(dbPath, Database::Config)) {
                qCritical() << "Failed to open the user database:" << dbPath;
            }
            LoginDialog login(database.users());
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

    // 설정과 사용자는 엔진에 있다. 엔진이 뜰 때까지 계속 시도하고, 그동안 화면은 잠겨 있다.
    EngineClient engine;
    const QString engineUrl = parser.value(engineOpt);
    engine.setServerUrl(QUrl(engineUrl.isEmpty() ? AppSettings().engineUrl() : engineUrl));
    engine.setRetryFirstConnect(true);
    engine.setEventTopics({"settings.*"});
    QObject::connect(&engine, &EngineClient::connected, &window, [&engine]() {
        qInfo().noquote() << "Engine: connected to" << engine.serverUrl().toString();
    });

    auto* widget = new SystemSettingsWidget(&window);
    widget->setEngineClient(&engine);
    widget->setCurrentUser(currentUser);
    window.setCentralWidget(widget);

    // 왼쪽 페이지 목록은 위젯 안에 하나뿐인 QListWidget 이다.
    if (auto* pageList = widget->findChild<QListWidget*>()) {
        pageList->setCurrentRow(qBound(0, parser.value(pageOpt).toInt(), pageList->count() - 1));
    }

    window.statusBar()->showMessage(QObject::tr("app.status_engine").arg(engine.serverUrl().toString()));
    QObject::connect(widget, &SystemSettingsWidget::settingsApplied, &window, [&window, &engine]() {
        qInfo() << "Settings applied.";
        window.statusBar()->showMessage(QObject::tr("app.status_saved").arg(engine.serverUrl().toString()), 5000);
    });

    if (parser.isSet(applyOpt)) {
        QObject::connect(widget, &SystemSettingsWidget::settingsLoaded, widget, [widget]() { widget->apply(); },
                         Qt::SingleShotConnection);
    }

    engine.connectToEngine();
    window.show();

    if (parser.isSet(screenshotOpt)) {
        const QString file = parser.value(screenshotOpt);
        const int delayMs = qMax(1, parser.value(screenshotDelayOpt).toInt()) * 1000;
        QTimer::singleShot(delayMs, &window, [&window, &app, file]() {
            const bool saved = window.grab().save(file, "PNG");
            qInfo().noquote() << (saved ? "Screenshot saved to" : "Cannot save the screenshot to") << file;
            app.quit();
        });
    }
    const int result = app.exec();
    engine.disconnectFromEngine();

    qInfo() << "System Settings closed.";
    return result;
}
