// vms_engine.exe: 화면 없이 상시 도는 엔진.
//   - vms.db 의 카메라 목록을 읽어 카메라마다 메인 스트림을 디코드 없이 세그먼트 파일로 녹화한다.
//   - 같은 RTSP 세션의 메타데이터 트랙에서 카메라 이벤트를 꺼내 camera_events 테이블에 쓴다.
//   - 카메라의 메인·서브 스트림이 살아 있는지 확인해 상태를 클라이언트에 알린다 (StreamHealthMonitor).
//   - 카메라 추가·수정·삭제는 API 로 들어온다. DB 를 직접 고치는 프로그램이 있으면 --rescan <초> 로 목록을 다시 읽게 한다.
//   - API 서버(HTTP + WebSocket, 기본 127.0.0.1:8600)를 연다. 클라이언트가 접속해 목록을 읽고 알림을 받는다.
//     스펙과 앞으로 옮겨 올 기능은 doc/engine-architecture.md.
// DB 는 엔진만 쓴다(WAL). VMS.exe 등 클라이언트는 API 로만 접근한다.
// Ctrl+C 로 끝내면 열려 있던 세그먼트를 닫고 종료한다.
//
// Windows 서비스로도 돈다 (engine_service.h): --install 로 등록하면 부팅할 때(로그인 전에) 시작하고,
// 죽으면 5초 뒤 다시 뜬다. 서비스는 다른 계정으로 돌기 때문에 데이터 폴더를 --data-dir 로 받는다.

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>

#include "api_json.h"
#include "api_server.h"
#include "app_log.h"
#include "app_settings.h"
#include "database.h"
#include "device_registry.h"
#include "event_channel.h"
#include "live_session_manager.h"
#include "main_loop_watch.h"
#include "playback_service.h"
#include "clip_exporter.h"
#include "capture_scheduler.h"
#include "analysis_queue.h"
#include "query_parser.h"
#include "link_event_logger.h"
#include "webhook_notifier.h"
#include "record_manager.h"
#include "storage_cleaner.h"
#include "stream_hub.h"
#include "stream_health_monitor.h"

#include <memory>

extern "C" {
#include <libavformat/avformat.h>
}

#ifdef Q_OS_WIN
#include <windows.h>
#include "engine_firewall.h"
#include "engine_service.h"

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

    // 데이터 폴더와 설정 파일을 바꾸는 옵션은 다른 옵션의 기본값(AppSettings)을 읽기 전에 적용해야 한다.
    // --data-dir <폴더>: vms.db, settings.ini, 로그를 이 폴더에 둔다 (기본: %APPDATA%/VMS/VMS).
    QString dataDir;
    {
        const QStringList arguments = app.arguments();
        const auto valueOf = [&arguments](const QString& option) {
            const int index = arguments.indexOf(option);
            return (index > 0 && index + 1 < arguments.size()) ? arguments.at(index + 1) : QString();
        };
        if (!valueOf("--data-dir").isEmpty()) {
            dataDir = QDir(valueOf("--data-dir")).absolutePath();
            QDir().mkpath(dataDir);
            AppSettings::setFilePath(QDir(dataDir).filePath("settings.ini"));
        }
        if (!valueOf("--settings").isEmpty()) {
            AppSettings::setFilePath(QDir(valueOf("--settings")).absolutePath());
        }
    }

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
    QCommandLineOption rescanOpt("rescan", "Re-read the camera list every N seconds (0 = never).", "seconds", "0");
    QCommandLineOption healthOpt("health", "Check stream reachability every N seconds (0 = never).", "seconds",
        QString::number(StreamHealthMonitor::DEFAULT_INTERVAL_SECONDS));
    QCommandLineOption captureOpt("capture", "Save one frame per camera every N seconds, whatever the settings say (for testing; 0 = follow the settings).", "seconds", "0");
    QCommandLineOption durationOpt("duration", "Exit after N seconds (for testing).", "seconds", "0");
    QCommandLineOption dumpOpt("dump-metadata", "Save the raw metadata track next to each segment (.meta) for analysis.");
    QCommandLineOption portOpt("port", "API server port (default: System Settings).", "port",
        QString::number(settings.apiPort()));
    QCommandLineOption remoteOpt("allow-remote", "Accept API connections from other PCs (default: local only).");
    QCommandLineOption webDirOpt("web-dir", "Folder with the web UI files (index.html). Default: the 'web' folder next to the engine. Use 'none' to turn the web UI off.", "dir");
    QCommandLineOption tlsCertOpt("tls-cert", "Also serve the API and the web UI over HTTPS with this certificate (PEM, or .pfx/.p12 with the key inside). The key password, if any, is read from the environment variable VMS_TLS_KEY_PASSWORD.", "file");
    QCommandLineOption tlsKeyOpt("tls-key", "Private key for --tls-cert (PEM).", "file");
    QCommandLineOption tlsPortOpt("tls-port", "HTTPS port (default 8643). Used only with --tls-cert.", "port", "8643");
    QCommandLineOption dbOpt("db", "Database name (default: vms.db in the data folder, stored as config.db + index.db). A scratch name x.db is stored as x.config.db + x.index.db.", "file");
    QCommandLineOption authOpt("require-auth", "Clients must log in with an account (default: no authentication yet).");
    QCommandLineOption noApiOpt("no-api", "Do not start the API server.");
    QCommandLineOption noRecordOpt("no-record", "Do not record (API server only, for testing).");
    QCommandLineOption settingsOpt("settings", "Use this settings file instead of settings.ini (for testing; write as '--settings <file>').", "file");
    QCommandLineOption dataDirOpt("data-dir", "Folder for vms.db, settings.ini and the log (default: %APPDATA%/VMS/VMS; write as '--data-dir <dir>').", "dir");
    QCommandLineOption installOpt("install", "Register the engine as a Windows service (administrator). Other options given with it become the service's options.");
    QCommandLineOption uninstallOpt("uninstall", "Stop and remove the Windows service (administrator).");
    QCommandLineOption serviceOpt("service", "Run as a Windows service. Used by the service control manager, not by hand.");
    QCommandLineOption serviceNameOpt("service-name", "Service name for --install / --uninstall.", "name", "VMSEngine");
    parser.addOptions({settingsOpt, dataDirOpt, installOpt, uninstallOpt, serviceOpt, serviceNameOpt});
    parser.addOptions({storageOpt, segmentOpt, cameraOpt, rescanOpt, healthOpt, durationOpt, dumpOpt, captureOpt,
                       portOpt, remoteOpt, authOpt, noApiOpt, noRecordOpt, dbOpt, webDirOpt,
                       tlsCertOpt, tlsKeyOpt, tlsPortOpt});
    parser.process(app);

#ifdef Q_OS_WIN
    const QString serviceName = parser.value(serviceNameOpt);
    if (parser.isSet(uninstallOpt)) {
        const int removed = EngineService::uninstall(serviceName);
        if (removed == 0) {
            EngineFirewall::removeOwnRule();   // 엔진이 넣은 방화벽 규칙도 같이 지운다
        }
        return removed;
    }
    if (parser.isSet(installOpt)) {
        // 서비스는 LocalSystem 으로 돈다. 그 계정의 %APPDATA% 와 동영상 폴더는 지금 사용자의 것과 다르므로
        // 지금의 데이터 폴더를 명령줄에 박고, 녹화 폴더가 기본값(사용자의 동영상 폴더)이면 설정에 적어 둔다.
        if (dataDir.isEmpty()) {
            dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        }
        QStringList serviceArguments{"--data-dir", QDir::toNativeSeparators(dataDir)};
        const QStringList arguments = app.arguments().mid(1);
        for (int i = 0; i < arguments.size(); ++i) {
            const QString& argument = arguments.at(i);
            if (argument == "--install" || argument == "--service") {
                continue;
            }
            if (argument == "--data-dir" || argument == "--service-name") {
                ++i;   // 값도 건너뛴다. 데이터 폴더는 위에서 이미 넣었다
                continue;
            }
            serviceArguments << argument;
        }
        const int installed = EngineService::install(serviceName, serviceArguments);
        if (installed == 0) {
            AppSettings fixed;
            fixed.setStorageRoot(fixed.storageRoot());
            fixed.sync();
        }
        return installed;
    }
#endif

    AppLogOptions logOptions;
    logOptions.directory = dataDir;
    logOptions.timestamps = true;
    logOptions.maxBytes = 10 * 1024 * 1024;   // 며칠씩 돈다. 10 MB 마다 넘기고 5개까지 남긴다
    logOptions.keepFiles = 5;
    installAppLog("vms_engine_debug.log", logOptions);
    qInfo() << "Starting VMS engine...";

    bool runningAsService = false;
#ifdef Q_OS_WIN
    if (parser.isSet(serviceOpt)) {
        runningAsService = EngineService::begin(serviceName, []() {
            if (QCoreApplication::instance()) {
                QMetaObject::invokeMethod(QCoreApplication::instance(), "quit", Qt::QueuedConnection);
            }
        });
        if (!runningAsService) {
            qCritical().noquote() << QString("--service is for the Windows service control manager. Start the service with "
                                             "'sc start %1' or run the engine without --service.").arg(serviceName);
            return 1;
        }
        qInfo().noquote() << "Running as the Windows service" << serviceName;
    }
#endif

    RecordManager::Options options;
    options.storageRoot = QDir(parser.value(storageOpt)).absolutePath();
    options.segmentSeconds = qMax(10, parser.value(segmentOpt).toInt());
    options.cameraFilter = parser.values(cameraOpt);
    options.dumpMetadata = parser.isSet(dumpOpt);
    const int rescanSeconds = qMax(0, parser.value(rescanOpt).toInt());
    const int healthSeconds = qMax(0, parser.value(healthOpt).toInt());
    const int durationSeconds = qMax(0, parser.value(durationOpt).toInt());

    ApiServer::Options apiOptions;
    apiOptions.port = static_cast<quint16>(qBound(1, parser.value(portOpt).toInt(), 65535));
    apiOptions.allowRemote = parser.isSet(remoteOpt) || settings.apiAllowRemote();
    apiOptions.requireAuth = parser.isSet(authOpt);
    if (parser.isSet(tlsCertOpt)) {
        apiOptions.tlsCertFile = QFileInfo(parser.value(tlsCertOpt)).absoluteFilePath();
        if (parser.isSet(tlsKeyOpt)) {
            apiOptions.tlsKeyFile = QFileInfo(parser.value(tlsKeyOpt)).absoluteFilePath();
        }
        apiOptions.tlsPort = static_cast<quint16>(qBound(1, parser.value(tlsPortOpt).toInt(), 65535));
        apiOptions.tlsKeyPassword = qEnvironmentVariable("VMS_TLS_KEY_PASSWORD");
    }
    // 웹 화면: 엔진 옆의 web 폴더(frontend 를 빌드한 결과). index.html 이 없으면 내려주지 않는다.
    {
        const QString webDir = parser.isSet(webDirOpt) ? parser.value(webDirOpt)
                                                       : QDir(QCoreApplication::applicationDirPath()).filePath("web");
        if (webDir.compare("none", Qt::CaseInsensitive) != 0) {
            if (QFileInfo(QDir(webDir).filePath("index.html")).isFile()) {
                apiOptions.webRoot = QDir(webDir).absolutePath();
            } else if (parser.isSet(webDirOpt)) {
                qWarning().noquote() << "Web UI: no index.html in" << QDir::toNativeSeparators(webDir) << "- the web UI is off";
            } else {
                qInfo() << "Web UI: no 'web' folder next to the engine, the web UI is off (build frontend/ and copy dist to web)";
            }
        }
    }

    avformat_network_init();

    int result = 1;
    {
        DeviceRegistry registry;
        const QString dbPath = parser.isSet(dbOpt) ? QFileInfo(parser.value(dbOpt)).absoluteFilePath()
                             : !dataDir.isEmpty() ? QDir(dataDir).filePath("vms.db")
                                                  : DeviceRegistry::defaultDatabasePath();
        if (!registry.initialize(dbPath)) {
            qCritical() << "Failed to open device database:" << dbPath;
        } else {
            qInfo().noquote() << "Database:" << QDir::toNativeSeparators(registry.database()->configPath())
                              << "+" << QFileInfo(registry.database()->indexPath()).fileName()
                              << "cameras:" << registry.cameraCount();

            // 라이브 중계: 녹화 세션이 받은 패킷을 여기에 넣고, API 서버가 꺼내 클라이언트에 보낸다.
            // 넣는 쪽과 받는 쪽 모두보다 오래 살아야 하므로 먼저 만든다.
            StreamHub hub;
            options.hub = &hub;

            RecordManager recorder(&registry, options);
            // 메인 스트림이 끊기거나 다시 붙으면 이벤트로 남긴다 (녹화하지 않는 카메라도).
            LinkEventLogger linkEvents(&registry);
            // 저장된 이벤트를 설정한 주소로 알린다 (notify/webhookUrl 이 비어 있으면 아무것도 하지 않는다).
            WebhookNotifier webhook([&registry](const QString& id) { return registry.getCamera(id).name; });
            QObject::connect(&recorder, &RecordManager::cameraEventStored, &webhook, &WebhookNotifier::onEvent);
            QObject::connect(&linkEvents, &LinkEventLogger::cameraEventStored, &webhook, &WebhookNotifier::onEvent);
            // 녹화 재생: 세그먼트 파일을 읽어 미디어 채널로 내보내는 세션을 만든다.
            PlaybackService playback(registry.database()->recordings());
            ClipExporter clipExporter(registry.database()->recordings());
            // 서브 스트림과 녹화하지 않는 카메라의 스트림은 보는 사람이 있을 때만 연다.
            LiveSessionManager liveSessions(&registry, &recorder, &hub);

            // 주기 캡처(지능형 검색의 입력). 파일은 analysis.db 옆의 captures 폴더(시험용 --db x.db 는 x.captures).
            CaptureScheduler::Options captureOptions;
            {
                const QFileInfo analysisDb(registry.database()->analysisPath());
                const QString name = analysisDb.fileName();
                captureOptions.folder = analysisDb.absoluteDir().filePath(
                    name == "analysis.db" ? QString("captures") : name.left(name.size() - int(strlen("analysis.db"))) + "captures");
                captureOptions.forcedIntervalSeconds = qMax(0, parser.value(captureOpt).toInt());
            }
            CaptureScheduler captures(&registry, &hub, registry.database()->captures(), captureOptions);
            captures.setStreamDemand([&liveSessions](const QString& cameraId, bool subStream) {
                return liveSessions.ensureStream(cameraId, subStream);
            });
            // 캡처를 Analyzer 서비스에 보내 분석 결과를 받는다. 주소(analysis/analyzerUrl)가 비어 있으면 쉰다.
            AnalysisQueue analysis(&registry, registry.database()->captures());
            QObject::connect(&analysis, &AnalysisQueue::cameraEventStored, &webhook, &WebhookNotifier::onEvent);
            // 자연어 질의를 같은 Analyzer 에 보내 검색 조건으로 바꾼다 (POST /search/query).
            QueryParser queryParser(&registry);

            // API 서버. 녹화보다 먼저 만들어 두어야 첫 세그먼트 알림부터 클라이언트에 간다.
            // 포트를 못 열어도 녹화는 계속한다 (녹화가 우선이다).
            // 메인 스레드 감시: 이벤트 루프가 오래 응답하지 못하면 어디서 그랬는지 로그에 남긴다.
            auto mainLoopWatch = std::make_unique<MainLoopWatch>();

            std::unique_ptr<ApiServer> api;
            const bool recordingEnabled = !parser.isSet(noRecordOpt);
            // 다른 PC 가 실제로 닿을 수 있는지: "local"(같은 PC 만), "open"(방화벽 규칙 있음),
            // "missing"(원격 허용인데 규칙 없음), "unknown"(확인 못 함, Windows 가 아님)
            QString firewallState = "unknown";
            int tlsPort = 0;   // HTTPS 가 실제로 열린 포트. 0 이면 꺼져 있다
            QTimer firewallTimer;
            if (!parser.isSet(noApiOpt)) {
                api = std::make_unique<ApiServer>(&registry, apiOptions);
                api->setStreamHub(&hub);
                api->setStreamDemand([&liveSessions](const QString& cameraId, bool subStream) {
                    return liveSessions.ensureStream(cameraId, subStream);
                });
                api->setPlaybackFactory([&playback](const QString& cameraId, qint64 startMs, double speed) {
                    return playback.createFeed(cameraId, startMs, speed);
                });
                api->setClipExporter([&clipExporter](const QString& cameraId, qint64 fromMs, qint64 toMs, ClipCallback callback) {
                    clipExporter.exportClip(cameraId, fromMs, toMs, std::move(callback));
                });
                api->setWebhook(&webhook);
                api->setQueryParser([&queryParser](const QString& query, QueryParseCallback callback) {
                    queryParser.parse(query, std::move(callback));
                });
                api->setStatusProvider([&webhook, &recorder, &options, &hub, &liveSessions, &playback, &captures, &analysis, &apiOptions, &firewallState, &tlsPort, &registry, &mainLoopWatch, recordingEnabled, runningAsService]() {
                    return QJsonObject{
                        {"recordingSessions", recorder.sessionCount()},
                        {"liveClients", hub.subscriberCount()},
                        {"liveSessions", liveSessions.sessionCount()},
                        {"playbackSessions", playback.sessionCount()},
                        {"storageRoot", options.storageRoot},
                        {"recordingEnabled", recordingEnabled},
                        {"service", runningAsService},
                        {"database", registry.database()->configPath()},
                        {"indexDatabase", registry.database()->indexPath()},
                        {"analysisDatabase", registry.database()->analysisPath()},
                        {"capture", QJsonObject{{"enabled", captures.isEnabled()},
                                                {"intervalSeconds", captures.intervalSeconds()},
                                                {"folder", captures.folder()},
                                                {"captured", qint64(captures.capturedCount())},
                                                {"failed", qint64(captures.failedCount())},
                                                {"skipUnchanged", captures.skipsUnchanged()},
                                                {"unchanged", qint64(captures.unchangedCount())},
                                                {"stored", registry.database()->captures()->captureCount()},
                                                {"lastCaptureAt", ApiJson::time(captures.lastCaptureTime())}}},
                        {"webhook", webhook.status()},
                        {"analyzer", QJsonObject{{"url", analysis.url()},
                                                 {"state", analysis.state()},
                                                 {"queued", registry.database()->captures()->queuedCount()},
                                                 {"analyzed", qint64(analysis.analyzedCount())},
                                                 {"failed", qint64(analysis.failedCount())},
                                                 {"lastLatencyMs", analysis.lastLatencyMs()},
                                                 {"eventsStored", qint64(analysis.eventsStoredCount())},
                                                 {"eventsRepeated", qint64(analysis.eventsRepeatedCount())},
                                                 {"eventRepeatSeconds", analysis.eventRepeatSeconds()},
                                                 {"health", analysis.health()},
                                                 {"lastError", analysis.lastError()}}},
                        {"logFile", appLogFilePath()},
                        // 메인 스레드(API, 미디어 전송, DB 쓰기)가 가장 오래 막혀 있던 시간. 시작한 뒤의 최댓값
                        {"mainLoopMaxLagMs", mainLoopWatch->maxLagMs()},
                        // 지금 돌고 있는 값이다. 설정을 바꾸고 아직 다시 시작하지 않았으면 /settings 와 다르다.
                        {"api", QJsonObject{{"port", apiOptions.port},
                                            {"allowRemote", apiOptions.allowRemote},
                                            {"requireAuth", apiOptions.requireAuth},
                                            {"tlsPort", tlsPort},
                                            {"firewall", firewallState}}},
                    };
                });
                EventChannel* events = api->events();
                QObject::connect(&recorder, &RecordManager::segmentStarted, events, [events](const RecordingInfo& info) {
                    events->publish("recording.segment", ApiJson::recording(info), UserRole::Operator);
                });
                QObject::connect(&recorder, &RecordManager::segmentFinished, events, [events](const RecordingInfo& info) {
                    events->publish("recording.segment", ApiJson::recording(info), UserRole::Operator);
                });
                QObject::connect(&recorder, &RecordManager::cameraEventStored, events, [events](const CameraEvent& event) {
                    events->publish("event.camera", ApiJson::cameraEvent(event), UserRole::Operator);
                });
                QObject::connect(&linkEvents, &LinkEventLogger::cameraEventStored, events, [events](const CameraEvent& event) {
                    events->publish("event.camera", ApiJson::cameraEvent(event), UserRole::Operator);
                });
                QObject::connect(&captures, &CaptureScheduler::captured, events, [events](const CaptureInfo& capture) {
                    events->publish("capture.created", ApiJson::capture(capture), UserRole::Operator);
                });
                QObject::connect(&analysis, &AnalysisQueue::cameraEventStored, events, [events](const CameraEvent& event) {
                    events->publish("event.camera", ApiJson::cameraEvent(event), UserRole::Operator);
                });
                QObject::connect(&analysis, &AnalysisQueue::analyzed, events, [events](const CaptureInfo& capture) {
                    events->publish("capture.analyzed", ApiJson::capture(capture), UserRole::Operator);
                });
                if (!api->start()) {
                    qWarning() << "API server is not running. Clients cannot connect.";
                }
#ifdef Q_OS_WIN
                else {
                    const auto stateName = [](EngineFirewall::State state) {
                        return state == EngineFirewall::State::Open ? QString("open")
                             : state == EngineFirewall::State::Missing ? QString("missing") : QString("unknown");
                    };
                    const EngineFirewall::State state = EngineFirewall::applyAtStartup(apiOptions.port, apiOptions.allowRemote);
                    firewallState = apiOptions.allowRemote ? stateName(state) : QString("local");
                    // HTTPS 포트의 규칙은 엔진이 넣지 않는다(확인만 한다): 넣은 규칙을 기억하는 자리가 포트 하나뿐이다.
                    if (apiOptions.allowRemote && api->tlsPort() > 0
                            && EngineFirewall::query(api->tlsPort()) != EngineFirewall::State::Open) {
                        qWarning().noquote() << QString("Firewall: there is no rule for the HTTPS port (TCP %1). Add it from "
                                                        "an administrator prompt: %2")
                                                    .arg(api->tlsPort()).arg(EngineFirewall::manualCommand(api->tlsPort()));
                    }
                    // 규칙이 없으면 사용자가 직접 넣을 수 있다. 30초마다 다시 확인한다 (기다리지 않는다).
                    if (apiOptions.allowRemote && state != EngineFirewall::State::Open) {
                        const int port = apiOptions.port;
                        QObject::connect(&firewallTimer, &QTimer::timeout, &app, [&app, &firewallState, &firewallTimer, port, stateName]() {
                            auto* netsh = new QProcess(&app);
                            QObject::connect(netsh, &QProcess::finished, netsh, [netsh, &firewallState, &firewallTimer, stateName](int exitCode, QProcess::ExitStatus status) {
                                if (status == QProcess::NormalExit) {
                                    const QString now = stateName(exitCode == 0 ? EngineFirewall::State::Open
                                                                                : EngineFirewall::State::Missing);
                                    if (now != firewallState) {
                                        qInfo().noquote() << "Firewall: the rule is now" << now;
                                        firewallState = now;
                                    }
                                    if (exitCode == 0) {
                                        firewallTimer.stop();
                                    }
                                }
                                netsh->deleteLater();
                            });
                            QObject::connect(netsh, &QProcess::errorOccurred, netsh, [netsh](QProcess::ProcessError error) {
                                if (error == QProcess::FailedToStart) {
                                    netsh->deleteLater();
                                }
                            });
                            netsh->start(EngineFirewall::netshPath(), EngineFirewall::queryArguments(port));
                        });
                        firewallTimer.start(30000);
                    }
                }
#endif
                tlsPort = api->tlsPort();
            }

            if (!parser.isSet(noRecordOpt)) {
                recorder.start();
            }

            // 스트림 헬스 체크: 서브 스트림과, 녹화하지 않는 카메라의 메인 스트림을 주기적으로 열어 본다.
            // 녹화 세션을 먼저 시작해 두어야 녹화 중인 메인 스트림을 중복해서 열지 않는다.
            StreamHealthMonitor health(&registry, &recorder);
            health.setBusyCheck([&liveSessions](const QString& cameraId, bool subStream) {
                return liveSessions.ownsStream(cameraId, subStream);
            });
            if (healthSeconds > 0) {
                health.start(healthSeconds);
            }

            // 시스템 설정의 디스크 할당(보관 기간, 최대 용량, 남길 여유 공간)을 1분마다 집행한다.
            // --camera 로 일부만 녹화하는 디버깅 실행에서도 한도는 전체 녹화에 적용된다.
            StorageCleaner cleaner(registry.database()->recordings(), options.storageRoot);
            cleaner.setEventStore(registry.database()->events());
            // 시험용: VMS_STORAGE_CHECK_SECONDS 로 검사 간격을 줄일 수 있다 (5초 이상).
            const int storageCheckSeconds = qEnvironmentVariableIsSet("VMS_STORAGE_CHECK_SECONDS")
                ? qMax(5, qEnvironmentVariableIntValue("VMS_STORAGE_CHECK_SECONDS")) : 60;
            if (api) {
                QObject::connect(&cleaner, &StorageCleaner::systemEventStored, api->events(), [&api](const CameraEvent& event) {
                    api->events()->publish("event.camera", ApiJson::cameraEvent(event), UserRole::Operator);
                });
            }
            QObject::connect(&cleaner, &StorageCleaner::systemEventStored, &webhook, &WebhookNotifier::onEvent);
            cleaner.start(storageCheckSeconds);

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
            if (runningAsService) {
                EngineService::reportRunning();
            }
#endif
            captures.start();
            analysis.start();
            result = app.exec();
            mainLoopWatch.reset();

            // 클라이언트를 먼저 끊는다. 세션을 멈추는 동안 나오는 알림을 받을 상대가 없어야 한다.
            if (api) {
                api->stop();
            }
            analysis.stop();
            captures.stop();
            liveSessions.stopAll();
            qInfo() << "Stopping record sessions...";
            recorder.stopAll();
        }
    }

    avformat_network_deinit();
    qInfo() << "VMS engine stopped.";
#ifdef Q_OS_WIN
    if (runningAsService) {
        EngineService::end(result);
    }
#endif
    return result;
}
