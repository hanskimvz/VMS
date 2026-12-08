#ifndef APP_LOG_H
#define APP_LOG_H

#include <QString>

// qDebug/qWarning/qCritical 출력을 stderr 와 %APPDATA%/VMS/VMS/<fileName> 에 함께 남긴다.
// QCoreApplication 의 조직/앱 이름을 설정한 뒤에 부른다. 실행 파일마다 다른 파일 이름을 쓴다.
void installAppLog(const QString& fileName);

#endif // APP_LOG_H
