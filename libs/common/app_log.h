#ifndef APP_LOG_H
#define APP_LOG_H

#include <QString>

struct AppLogOptions {
    QString directory;          // 비어 있으면 %APPDATA%/VMS/VMS
    bool timestamps = false;    // 줄 앞에 "yyyy-MM-dd HH:mm:ss.zzz" (지역 시각)
    // 0 이면 시작할 때 파일을 비우고 계속 쓴다(화면 프로그램의 기본 동작).
    // 0 보다 크면 시작할 때 이전 파일을 <fileName>.1 로 넘기고, 파일이 이 크기를 넘을 때마다 또 넘긴다.
    // 며칠씩 도는 엔진을 위한 것이다. <fileName>.1 이 가장 최근, keepFiles 개까지 남긴다.
    qint64 maxBytes = 0;
    int keepFiles = 5;
};

// qDebug/qWarning/qCritical 출력을 stderr 와 로그 파일에 함께 남긴다.
// QCoreApplication 의 조직/앱 이름을 설정한 뒤에 부른다. 실행 파일마다 다른 파일 이름을 쓴다.
void installAppLog(const QString& fileName, const AppLogOptions& options = AppLogOptions());
// 지금 쓰고 있는 로그 파일의 경로. installAppLog 를 부르기 전에는 비어 있다.
QString appLogFilePath();

#endif // APP_LOG_H
