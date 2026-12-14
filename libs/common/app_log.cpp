#include "app_log.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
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

QString g_logPath;
AppLogOptions g_options;
qint64 g_bytesWritten = 0;

// <path>.(n-1) → <path>.n, ..., <path> → <path>.1. 가장 오래된 것은 지운다. 파일은 닫혀 있어야 한다.
void rotateFiles() {
    const int keep = qMax(1, g_options.keepFiles);
    QFile::remove(QString("%1.%2").arg(g_logPath).arg(keep));
    for (int i = keep - 1; i >= 1; --i) {
        QFile::rename(QString("%1.%2").arg(g_logPath).arg(i), QString("%1.%2").arg(g_logPath).arg(i + 1));
    }
    QFile::rename(g_logPath, g_logPath + ".1");
}

void openFile() {
    g_logFile.open(std::filesystem::path(g_logPath.toStdWString()), std::ios::out | std::ios::trunc);
    g_bytesWritten = 0;
}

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

    std::string line;
    if (g_options.timestamps) {
        line = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss.zzz ").toStdString();
    }
    line += std::string(prefix) + " " + msg.toStdString();

    std::lock_guard<std::mutex> lock(g_logMutex);
    std::cerr << line << std::endl;
    if (g_logFile.is_open()) {
        g_logFile << line << std::endl;
        g_bytesWritten += static_cast<qint64>(line.size()) + 1;
        if (g_options.maxBytes > 0 && g_bytesWritten > g_options.maxBytes) {
            g_logFile.close();
            rotateFiles();
            openFile();
        }
    }
}

} // namespace

void installAppLog(const QString& fileName, const AppLogOptions& options) {
    g_options = options;

    // 로그는 실행 디렉터리가 아니라 앱 데이터 폴더에 쓴다.
    // Program Files 에 배포하면 실행 디렉터리에는 쓰기 권한이 없다.
    QString dir = options.directory;
    if (dir.isEmpty()) {
        dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    }
    g_logPath = fileName;   // 폴더를 만들지 못하면 실행 디렉터리에 쓴다
    if (!dir.isEmpty() && QDir().mkpath(dir)) {
        g_logPath = QDir(dir).filePath(fileName);
    }

    // 회전을 쓰면 지난 실행의 로그를 남긴다. 죽었다가 다시 뜬 엔진이 죽기 전의 기록을 지우면 안 된다.
    if (options.maxBytes > 0 && QFile::exists(g_logPath) && QFile(g_logPath).size() > 0) {
        rotateFiles();
    }
    openFile();
    if (!g_logFile.is_open() && g_logPath != fileName) {
        g_logPath = fileName;
        openFile();
    }

    qInstallMessageHandler(messageHandler);
}

QString appLogFilePath() {
    return QFileInfo(g_logPath).absoluteFilePath();
}
