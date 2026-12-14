# vms_common: 모든 실행 파일이 공유하는 기반 코드 (로그, 시스템 설정, 언어). Qt Core 만 쓴다.
add_library(vms_common STATIC
    app_log.cpp
    app_log.h
    app_settings.cpp
    app_settings.h
    app_language.cpp
    app_language.h
)
target_include_directories(vms_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vms_common PUBLIC Qt6::Core)

# 언어별 키/값 JSON 을 :/i18n/<언어>.json 으로 내장한다 (app_language.cpp 가 읽는다).
qt_add_resources(vms_common "vms_i18n"
    PREFIX "/i18n"
    BASE "${CMAKE_SOURCE_DIR}/translations"
    FILES
        "${CMAKE_SOURCE_DIR}/translations/en.json"
        "${CMAKE_SOURCE_DIR}/translations/ko.json"
        "${CMAKE_SOURCE_DIR}/translations/zh.json"
)
