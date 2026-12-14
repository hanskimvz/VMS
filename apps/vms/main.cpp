#include <QApplication>
#include <QCommandLineParser>
#include <QDebug>
#include <QMessageBox>
#include <QTimer>
#include "app_language.h"
#include "app_log.h"
#include "app_settings.h"
#include "database.h"
#include "device_registry.h"
#include "login_dialog.h"
#include "main_window.h"
#include "test_script.h"
#include "snapshot.h"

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

    QCommandLineParser parser;
    parser.addHelpOption();
    // 시작하자마자 라이브에 올릴 카메라. 화면을 누르지 않고 라이브 경로를 확인할 때 쓴다.
    QCommandLineOption liveOpt("live", "Open this camera in the live view at startup (id or name). Repeatable.", "id|name");
    parser.addOption(liveOpt);
    QCommandLineOption liveGroupOpt("live-group", "Fill the live view with the cameras of this group at startup (\"\" = the default group; testing).", "group");
    parser.addOption(liveGroupOpt);
    // 시험용: 이번 실행 동안 라이브 페이지를 N초마다 넘긴다 (화면의 "순환" 버튼과 같고, 저장하지 않는다).
    QCommandLineOption liveSequenceOpt("live-sequence", "Turn the live pages every N seconds in this run (testing).", "seconds");
    parser.addOption(liveSequenceOpt);
    // 시험용: 창을 띄우자마자 전체 화면(F11 과 같다)으로 바꾼다.
    QCommandLineOption fullScreenOpt("fullscreen", "Start in the full screen view (same as F11; testing).");
    parser.addOption(fullScreenOpt);
    // 시험용: 4초 뒤에 보이는 라이브 칸마다 휠을 N칸 굴려 디지털 확대를 건다 (칸의 왼쪽 위 1/4 지점 기준).
    QCommandLineOption liveZoomOpt("live-zoom", "Turn the wheel N notches on every visible live cell 4 seconds after start (digital zoom; testing).", "notches");
    parser.addOption(liveZoomOpt);
    // 시험용: 설정의 엔진 주소 대신 이 주소에 붙는다 (예: 임시 DB 로 띄운 엔진).
    QCommandLineOption engineOpt("engine", "Engine URL to use instead of the configured one.", "url");
    parser.addOption(engineOpt);
    // 시험용: 시작하자마자 Playback 탭에서 이 카메라를 이 시각부터 재생한다.
    QCommandLineOption playbackOpt("playback", "Play this camera's recording at startup: <id|name>@<ISO time>.", "camera@time");
    parser.addOption(playbackOpt);
    // 시험용: --playback 과 함께 주면 이 카메라도 같은 시각부터 함께 재생한다 (많아야 3대).
    QCommandLineOption playbackWithOpt("playback-with", "With --playback: also play this camera in step (id or name). Repeatable, at most 3.", "id|name");
    parser.addOption(playbackWithOpt);
    // 시험용: --playback 과 함께 주면 4초 뒤에 그때의 재생 위치에 이 글로 북마크를 남긴다.
    QCommandLineOption bookmarkOpt("bookmark", "With --playback: add a bookmark with this text at the play position 4 seconds after start (testing).", "text");
    parser.addOption(bookmarkOpt);
    // 시험용: --playback 과 함께 주면 재생 대신 그 시각의 세그먼트를 이 파일로 내려받는다.
    QCommandLineOption exportOpt("export", "With --playback: save the recorded segment at that time to this file instead of playing.", "file");
    parser.addOption(exportOpt);
    // 시험용: --export 와 함께 주면 세그먼트 하나가 아니라 그 시각부터 이 길이의 구간을 저장한다(화면의 Save Clip 과 같은 길).
    QCommandLineOption exportSecondsOpt("export-seconds", "With --export: save a clip of this length starting at that time.", "seconds", "0");
    parser.addOption(exportSecondsOpt);
    // 시험용: 시작하자마자 AI 검색 탭에서 최근 30일을 이 키워드로 찾는다 (키워드 없이 전부 보려면 "").
    QCommandLineOption timelineMinutesOpt("timeline-minutes", "With --playback: show this many minutes on the timeline (default: the whole day).", "minutes", "0");
    parser.addOption(timelineMinutesOpt);
    QCommandLineOption aiSearchOpt("ai-search", "Open the AI Search tab at startup and search the last 30 days for this keyword (\"\" = everything).", "keyword");
    parser.addOption(aiSearchOpt);
    QCommandLineOption aiQueryOpt("ai-query", "Open the AI Search tab at startup and ask this question (natural-language search; needs an Analyzer).", "question");
    parser.addOption(aiQueryOpt);
    QCommandLineOption aiSortOpt("ai-sort", "With --ai-search / --ai-query: order of the results, time (default) or relevance.", "order");
    parser.addOption(aiSortOpt);
    QCommandLineOption aiCaptureOpt("ai-capture", "With --ai-search / --ai-query: show the n-th capture of the first result in the detail pane (testing).", "n");
    parser.addOption(aiCaptureOpt);
    QCommandLineOption aiAlertsOpt("ai-alerts", "Open the list of AI alerts (anomalies of the last 24 hours) at startup (testing).");
    parser.addOption(aiAlertsOpt);
    QCommandLineOption eventsOpt("events", "Open the Events tab at startup with this period (0: 1 hour, 1: 24 hours, 2: 7 days, 3: 30 days; testing).", "period");
    parser.addOption(eventsOpt);
    // 시험용: --events 와 함께 주면 읽은 목록을 이 CSV 파일로 저장한다 (화면의 "CSV 저장"과 같은 길).
    QCommandLineOption eventsCsvOpt("events-csv", "With --events: save the loaded list to this CSV file.", "file");
    parser.addOption(eventsCsvOpt);
    QCommandLineOption recordScheduleOpt("record-schedule", "Open the Record Schedule tab at startup (testing).");
    parser.addOption(recordScheduleOpt);
    QCommandLineOption ptzOpt("ptz", "Show this camera in the live view at startup and open its PTZ panel (testing).", "id|name");
    parser.addOption(ptzOpt);
    QCommandLineOption ptzHoldOpt("ptz-hold", "With --ptz: hold the \"right\" button for this many seconds (testing).", "seconds", "0");
    parser.addOption(ptzHoldOpt);
    QCommandLineOption treeFilterOpt("tree-filter", "Put this text in the search box of the camera tree at startup (testing).", "text");
    parser.addOption(treeFilterOpt);
    // 시험용: 창을 띄우고 N초 뒤 창 그림을 PNG 로 저장하고 끝낸다 (화면을 눌러 볼 수 없을 때 눈으로 확인하는 용도).
    QCommandLineOption screenshotOpt("screenshot", "Save a picture of the main window to this PNG file, then exit.", "file");
    QCommandLineOption screenshotDelayOpt("screenshot-delay", "Seconds to wait before --screenshot (default 6).", "seconds", "6");
    parser.addOption(screenshotOpt);
    QCommandLineOption snapshotDirOpt("snapshot-dir", "Save snapshots to this folder in this run instead of Pictures/VMS (testing).", "folder");
    QCommandLineOption snapshotAtOpt("snapshot-at", "Save a snapshot of every visible live cell (or of the playback picture) this many seconds after start (testing).", "seconds");
    parser.addOption(snapshotDirOpt);
    parser.addOption(snapshotAtOpt);
    parser.addOption(screenshotDelayOpt);
    // 시험용: 화면을 스크립트로 눌러 본다 (버튼, 콤보, 목록, 메뉴, 단축키). 명령은 test_script.h 에 있다.
    QCommandLineOption uiScriptOpt("ui-script", "Run the UI test script in this file (see test_script.h).", "file");
    parser.addOption(uiScriptOpt);
    parser.process(app);

    int result = 0;
    {
        // 창(과 그 안의 스트림 세션)이 avformat_network_deinit() 전에 정리되도록 범위를 둔다.
        if (parser.isSet(snapshotDirOpt)) {
            Snapshot::setFolderForThisRun(parser.value(snapshotDirOpt));
        }
        MainWindow mainWindow(parser.value(engineOpt));

        // 시스템 설정(Users & Login)에서 로그인을 요구하면 창을 보여 주기 전에 묻는다.
        // 사용자는 vms.db 에 있으므로 DB 를 열지 못하면 확인할 방법이 없다. 그때는 들여보내지 않는다.
        bool proceed = true;
        if (AppSettings().requireLogin()) {
            // 로그인은 아직 엔진이 아니라 이 PC 의 DB 로 확인한다(엔진 인증은 뒤로 미뤘다). 이때만 DB 를 연다.
            Database database;
            // 읽기 전용: 클라이언트는 DB 파일을 만들지도 스키마를 올리지도 않는다.
            if (!database.openReadOnly(DeviceRegistry::defaultDatabasePath(), Database::Config)) {
                qCritical() << "Failed to open the user database:" << DeviceRegistry::defaultDatabasePath();
            }
            LoginDialog login(database.users());
            if (login.exec() == QDialog::Accepted) {
                mainWindow.setCurrentUser(login.user());
            } else {
                qInfo() << "Login cancelled, exiting.";
                proceed = false;
            }
        }

        if (proceed) {
            mainWindow.openLiveAtStartup(parser.values(liveOpt));
            if (parser.isSet(liveGroupOpt)) {
                mainWindow.openLiveGroupAtStartup(parser.value(liveGroupOpt));
            }
            mainWindow.setAiSearchSortAtStartup(parser.value(aiSortOpt) == "relevance");
            mainWindow.setAiSearchCaptureAtStartup(parser.value(aiCaptureOpt).toInt());
            if (parser.isSet(aiSearchOpt)) {
                mainWindow.openAiSearchAtStartup(parser.value(aiSearchOpt));
            }
            if (parser.isSet(aiQueryOpt)) {
                mainWindow.openAiQueryAtStartup(parser.value(aiQueryOpt));
            }
            if (parser.isSet(recordScheduleOpt)) {
                mainWindow.openRecordScheduleAtStartup();
            }
            if (parser.isSet(treeFilterOpt)) {
                mainWindow.setTreeFilterAtStartup(parser.value(treeFilterOpt));
            }
            if (parser.isSet(ptzOpt)) {
                mainWindow.openPtzAtStartup(parser.value(ptzOpt), parser.value(ptzHoldOpt).toInt());
            }
            if (parser.isSet(liveSequenceOpt)) {
                mainWindow.startLiveSequenceForThisRun(parser.value(liveSequenceOpt).toInt());
            }
            if (parser.isSet(liveZoomOpt)) {
                mainWindow.zoomLiveAtStartup(parser.value(liveZoomOpt).toInt());
            }
            if (parser.isSet(snapshotAtOpt)) {
                mainWindow.snapshotAtStartup(parser.value(snapshotAtOpt).toInt());
            }
            if (parser.isSet(eventsOpt)) {
                mainWindow.openEventsAtStartup(parser.value(eventsOpt).toInt(), parser.value(eventsCsvOpt));
            }
            if (parser.isSet(aiAlertsOpt)) {
                mainWindow.openAiAlertsAtStartup();
            }
            mainWindow.openPlaybackAtStartup(parser.value(playbackOpt), parser.value(exportOpt),
                                              parser.value(exportSecondsOpt).toInt());
            if (parser.isSet(bookmarkOpt)) {
                mainWindow.addBookmarkAtStartup(parser.value(bookmarkOpt));
            }
            mainWindow.setPlaybackCompanionsAtStartup(parser.values(playbackWithOpt));
            mainWindow.setTimelineMinutesAtStartup(parser.value(timelineMinutesOpt).toInt());
            if (AppSettings().startMaximized()) {
                mainWindow.showMaximized();
            } else {
                mainWindow.show();
            }
            if (parser.isSet(fullScreenOpt)) {
                mainWindow.setFullScreenView(true);
            }
            if (parser.isSet(screenshotOpt)) {
                const QString file = parser.value(screenshotOpt);
                const int delayMs = qMax(1, parser.value(screenshotDelayOpt).toInt()) * 1000;
                QTimer::singleShot(delayMs, &mainWindow, [&mainWindow, &app, file]() {
                    const bool saved = mainWindow.grab().save(file, "PNG");
                    qInfo().noquote() << (saved ? "Screenshot saved to" : "Cannot save the screenshot to") << file;
                    app.quit();
                });
            }
            if (parser.isSet(uiScriptOpt)) {
                auto* script = new UiScript(&mainWindow, &mainWindow);
                if (script->load(parser.value(uiScriptOpt))) {
                    script->start();
                }
            }
            result = app.exec();
        }
    }

    qInfo() << "Cleaning up...";
    avformat_network_deinit();

    return result;
}
