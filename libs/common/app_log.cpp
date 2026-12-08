#include "app_log.h"

#include <QDir>
#include <QStandardPaths>
#include <QtGlobal>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>

namespace {

std::ofstream g_logFile;
// qWarning 등은 StreamReceiver 워커 스레드에서도 호출된다. ofstream 은 스레드 안전하지 않다.
std::mutex g_logMutex;

void messageHandler(QtMsgType type, const QMessageLogContext& context, const QString& msg) {
    Q_UNUSED(context);

    const char* prefix = "[INFO]";
    switch (type) {
    case QtDebugMsg:    prefix = "[DEBUG]"; break;
    case QtWarningMsg:  prefix = "[WARN]";  break;
    case QtCriticalMsg: prefix = "[ERROR]"; break;
    case QtFatalMsg:    prefix = "[FATAL]"; break;
    case QtInfoMsg:     prefix = "[INFO]";  break;
    }

    std::string line = std::string(prefix) + " " + msg.toStdString();

    std::lock_guard<std::mutex> lock(g_logMutex);
    std::cerr << line << std::endl;
    if (g_logFile.is_open()) {
        g_logFile << line << std::endl;
    }
}

} // namespace

void installAppLog(const QString& fileName) {
    // 로그는 실행 디렉터리가 아니라 앱 데이터 폴더에 쓴다.
    // Program Files 에 배포하면 실행 디렉터리에는 쓰기 권한이 없다.
    QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (!dir.isEmpty() && QDir().mkpath(dir)) {
        QString path = QDir(dir).filePath(fileName);
        g_logFile.open(std::filesystem::path(path.toStdWString()), std::ios::out | std::ios::trunc);
    }
    if (!g_logFile.is_open()) {
        g_logFile.open(std::filesystem::path(fileName.toStdWString()), std::ios::out | std::ios::trunc);
    }

    qInstallMessageHandler(messageHandler);
}
