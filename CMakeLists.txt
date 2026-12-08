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
