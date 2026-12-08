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
