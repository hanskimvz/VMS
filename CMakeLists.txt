cmake_minimum_required(VERSION 3.21)
project(VMS VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra)
endif()

# 모든 실행 파일을 build/ 바로 아래에 둔다 (deploy.bat 이 build/VMS.exe 를 찾는다).
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

find_package(Qt6 REQUIRED COMPONENTS
    Core
    Gui
    Widgets
    Network
    Sql
)

find_package(PkgConfig REQUIRED)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET GLOBAL
    libavcodec
    libavformat
    libavutil
    libswscale
    libswresample
)

# 모듈(정적 라이브러리). 의존 방향: common <- device <- stream <- ui_common <- device_ui
add_subdirectory(libs/common)
add_subdirectory(libs/device)
add_subdirectory(libs/stream)
add_subdirectory(libs/event)
add_subdirectory(libs/record)
add_subdirectory(libs/ui_common)
add_subdirectory(libs/device_ui)
add_subdirectory(libs/settings_ui)

# 실행 파일
add_subdirectory(apps/vms)
add_subdirectory(apps/device_manager)
add_subdirectory(apps/system_settings)
add_subdirectory(apps/engine)

# 번역(i18n). 소스의 tr() 문자열은 영어이고, translations/vms_<언어>.ts 가 한국어·중국어 번역이다.
#   cmake --build build --target update_translations   # 소스에서 문자열을 다시 뽑아 .ts 갱신 (lupdate)
#   cmake --build build                                # .ts -> build/translations/*.qm (lrelease, 기본 빌드에 포함)
# 실행 파일은 <실행 폴더>/translations/vms_<언어>.qm 을 읽는다 (libs/common/app_language.cpp).
# qt6-tools 가 없으면 번역 없이(영어로만) 빌드된다.
find_package(Qt6 QUIET COMPONENTS LinguistTools)
if(Qt6LinguistTools_FOUND)
    set(VMS_TS_FILES
        ${CMAKE_SOURCE_DIR}/translations/vms_ko.ts
        ${CMAKE_SOURCE_DIR}/translations/vms_zh_CN.ts
    )
    set_source_files_properties(${VMS_TS_FILES} PROPERTIES
        OUTPUT_LOCATION "${CMAKE_BINARY_DIR}/translations")
    qt_add_lupdate(
        TS_FILES ${VMS_TS_FILES}
        SOURCE_TARGETS
            vms_common vms_device vms_stream vms_event vms_record
            vms_ui_common vms_device_ui vms_settings_ui
            VMS device_manager system_settings
        OPTIONS -no-obsolete -locations none
    )
    qt_add_lrelease(
        TS_FILES ${VMS_TS_FILES}
        QM_FILES_OUTPUT_VARIABLE VMS_QM_FILES
    )
else()
    message(WARNING "Qt6 LinguistTools not found (pacman -S mingw-w64-x86_64-qt6-tools). "
                    "Building without translations: the UI will be English only.")
endif()
