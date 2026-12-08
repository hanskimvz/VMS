// vms_engine.exe: 화면 없이 상시 도는 엔진.
//   - vms.db 의 카메라 목록을 읽어 카메라마다 메인 스트림을 디코드 없이 세그먼트 파일로 녹화한다.
//   - 같은 RTSP 세션의 메타데이터 트랙에서 카메라 이벤트를 꺼내 camera_events 테이블에 쓴다.
//   - 목록은 주기적으로 다시 읽으므로 VMS.exe 에서 카메라를 추가·수정·삭제하면 따라간다.
// VMS.exe 와 동시에 실행해도 된다(DB 는 WAL). 카메라 목록은 VMS.exe 가, 녹화 인덱스와 이벤트는 엔진이 쓴다.
// Ctrl+C 로 끝내면 열려 있던 세그먼트를 닫고 종료한다.

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QStandardPaths>
#include <QTimer>

#include "app_log.h"
#include "app_settings.h"
#include "device_registry.h"
#include "record_manager.h"
#include "storage_cleaner.h"

extern "C" {
#include <libavformat/avformat.h>
}

#ifdef Q_OS_WIN
#include <windows.h>

// 콘솔 제어 스레드에서 불린다. 이벤트 루프에 종료를 부탁만 한다.
static BOOL WINAPI consoleCtrlHandler(DWORD type) {
    if (QCoreApplication::instance()) {
        QMetaObject::invokeMethod(QCoreApplication::instance(), "quit", Qt::QueuedConnection);
    }
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT) {
        return TRUE;
    }
    // 창 닫기·로그오프·종료: 이 함수가 돌아가면 프로세스가 곧 죽는다. 세그먼트를 닫을 시간을 번다.
    Sleep(4000);
    return TRUE;
}
#endif

int main(int argc, char* argv[]) {
    // DB 위치를 VMS.exe 와 맞추기 위해 조직/앱 이름을 똑같이 둔다. 로그 파일만 따로 쓴다.
    QCoreApplication::setOrganizationName("VMS");
    QCoreApplication::setOrganizationDomain("vms.local");
    QCoreApplication::setApplicationName("VMS");
    QCoreApplication::setApplicationVersion("1.0.0");

    QCoreApplication app(argc, argv);

    QCommandLineParser parser;
    parser.setApplicationDescription("VMS engine: records every registered camera and stores camera events.");
    parser.addHelpOption();
    // 저장 폴더와 세그먼트 길이의 기본값은 시스템 설정(Storage)에서 온다. 명령줄에 주면 그쪽이 이긴다.
    const AppSettings settings;
    QCommandLineOption storageOpt("storage", "Folder for recorded segments (default: System Settings).", "dir",
        settings.storageRoot());
    QCommandLineOption segmentOpt("segment", "Segment length in seconds (default: System Settings).", "seconds",
        QString::number(settings.segmentSeconds()));
    QCommandLineOption cameraOpt("camera", "Record only this camera (id or name). Repeatable.", "id|name");
    QCommandLineOption rescanOpt("rescan", "Re-read the camera list every N seconds (0 = never).", "seconds", "10");
    QCommandLineOption durationOpt("duration", "Exit after N seconds (for testing).", "seconds", "0");
    QCommandLineOption dumpOpt("dump-metadata", "Save the raw metadata track next to each segment (.meta) for analysis.");
    parser.addOptions({storageOpt, segmentOpt, cameraOpt, rescanOpt, durationOpt, dumpOpt});
    parser.process(app);

    installAppLog("vms_engine_debug.log");
    qInfo() << "Starting VMS engine...";

    RecordManager::Options options;
    options.storageRoot = QDir(parser.value(storageOpt)).absolutePath();
    options.segmentSeconds = qMax(10, parser.value(segmentOpt).toInt());
    options.cameraFilter = parser.values(cameraOpt);
    options.dumpMetadata = parser.isSet(dumpOpt);
    const int rescanSeconds = qMax(0, parser.value(rescanOpt).toInt());
    const int durationSeconds = qMax(0, parser.value(durationOpt).toInt());

    avformat_network_init();

    int result = 1;
    {
        DeviceRegistry registry;
        const QString dbPath = DeviceRegistry::defaultDatabasePath();
        if (!registry.initialize(dbPath)) {
            qCritical() << "Failed to open device database:" << dbPath;
        } else {
            qInfo() << "Database:" << dbPath << "cameras:" << registry.cameraCount();

            RecordManager recorder(&registry, options);
            recorder.start();

            // 시스템 설정의 디스크 할당(보관 기간, 최대 용량, 남길 여유 공간)을 1분마다 집행한다.
            // --camera 로 일부만 녹화하는 디버깅 실행에서도 한도는 전체 녹화에 적용된다.
            StorageCleaner cleaner(registry.database(), options.storageRoot);
            cleaner.start(60);

            QTimer rescanTimer;
            if (rescanSeconds > 0) {
                QObject::connect(&rescanTimer, &QTimer::timeout, &registry, [&registry]() {
                    if (registry.reload()) {
                        qInfo() << "Camera list changed, cameras:" << registry.cameraCount();
                    }
                });
                rescanTimer.start(rescanSeconds * 1000);
            }
            if (durationSeconds > 0) {
                QTimer::singleShot(durationSeconds * 1000, &app, &QCoreApplication::quit);
            }

#ifdef Q_OS_WIN
            SetConsoleCtrlHandler(consoleCtrlHandler, TRUE);
#endif
            result = app.exec();

            qInfo() << "Stopping record sessions...";
            recorder.stopAll();
        }
    }

    avformat_network_deinit();
    qInfo() << "VMS engine stopped.";
    return result;
}
