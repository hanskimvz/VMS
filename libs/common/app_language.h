#ifndef APP_LANGUAGE_H
#define APP_LANGUAGE_H

#include <QString>

// AppSettings::language() 에 맞춰 번역 파일을 qApp 에 설치한다. QCoreApplication 생성 뒤, 창을 만들기 전에 부른다.
// 번역 파일은 <실행 폴더>/translations/vms_<코드>.qm 에서 찾는다. 없으면 영어(소스 문자열) 그대로 뜬다.
// 실제로 적용한 언어 코드("en", "ko")를 돌려준다.
QString installAppLanguage();

// "system" 을 OS 언어로 풀어 "en" 또는 "ko" 로 돌려준다.
QString resolveLanguageCode(const QString& code);

// 그 언어의 번역 파일 경로. 영어는 번역 파일이 필요 없다.
QString translationFilePath(const QString& resolvedCode);

#endif // APP_LANGUAGE_H
