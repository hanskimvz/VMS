#ifndef APP_LANGUAGE_H
#define APP_LANGUAGE_H

#include <QString>

// 지원 언어: 영어("en", 소스 문자열), 한국어("ko"), 중국어 간체("zh").
// 번역 원본은 translations/vms_ko.ts, vms_zh_CN.ts 이고 빌드가 build/translations/*.qm 으로 만든다(최상위 CMakeLists.txt).
//
// AppSettings::language() 에 맞춰 번역 파일을 qApp 에 설치한다. QCoreApplication 생성 뒤, 창을 만들기 전에 부른다.
// 번역 파일은 <실행 폴더>/translations/vms_<ko|zh_CN>.qm 에서 찾는다. 없으면 영어(소스 문자열) 그대로 뜬다.
// 실제로 적용한 언어 코드("en", "ko", "zh")를 돌려준다.
QString installAppLanguage();

// "system" 을 OS 언어로 풀어 "en", "ko", "zh" 중 하나로 돌려준다.
QString resolveLanguageCode(const QString& code);

// 그 언어의 번역 파일 경로. 영어는 번역 파일이 필요 없다.
QString translationFilePath(const QString& resolvedCode);

#endif // APP_LANGUAGE_H
