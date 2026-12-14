#ifndef APP_LANGUAGE_H
#define APP_LANGUAGE_H

#include <QString>

// 지원 언어: 영어("en"), 한국어("ko"), 중국어 간체("zh").
//
// 화면 글은 키/값 JSON 으로 관리한다. 소스에는 tr("그룹.키") 처럼 키만 쓰고,
// 값은 언어별 파일 translations/en.json, ko.json, zh.json 에 같은 키로 들어 있다.
//
//     { "main_window": { "playback": "Playback" } }      <- en.json,  소스: tr("main_window.playback")
//
// 세 파일은 실행 파일 안에 리소스(:/i18n/)로 들어가고, <실행 폴더>/translations/<언어>.json 이 있으면
// 그 파일의 값이 우선한다(다시 빌드하지 않고 문구를 고칠 수 있다).
// 선택한 언어에 키가 없으면 영어 값이, 영어에도 없으면 키 자체가 화면에 나온다.

// AppSettings::language() 에 맞춰 번역을 qApp 에 설치한다. QCoreApplication 생성 뒤, 창을 만들기 전에 부른다.
// 실제로 적용한 언어 코드("en", "ko", "zh")를 돌려준다.
QString installAppLanguage();

// "system" 을 OS 언어로 풀어 "en", "ko", "zh" 중 하나로 돌려준다.
QString resolveLanguageCode(const QString& code);

// 그 언어의 외부 JSON 파일 경로 (<실행 폴더>/translations/<언어>.json). 파일이 없어도 내장 리소스로 동작한다.
QString translationFilePath(const QString& resolvedCode);

#endif // APP_LANGUAGE_H
