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
    HttpServer
    WebSockets
)

find_package(PkgConfig REQUIRED)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET GLOBAL
    libavcodec
    libavformat
    libavutil
    libswscale
    libswresample
)

# 모듈(정적 라이브러리). 의존 방향: common, model <- device <- stream <- ui_common <- device_ui
# 엔진 쪽: device <- record, engine_api.  클라이언트 쪽: model <- engine_client (device 를 링크하지 않는다)
add_subdirectory(libs/common)
add_subdirectory(libs/model)
add_subdirectory(libs/device)
add_subdirectory(libs/stream_probe)
add_subdirectory(libs/stream_hub)
add_subdirectory(libs/stream)
add_subdirectory(libs/event)
add_subdirectory(libs/record)
add_subdirectory(libs/playback)
add_subdirectory(libs/analysis)
add_subdirectory(libs/engine_api)
add_subdirectory(libs/engine_client)
add_subdirectory(libs/ui_common)
add_subdirectory(libs/device_ui)
add_subdirectory(libs/settings_ui)

# 실행 파일
add_subdirectory(apps/vms)
add_subdirectory(apps/device_manager)
add_subdirectory(apps/system_settings)
add_subdirectory(apps/engine)
add_subdirectory(apps/event_monitor)
add_subdirectory(apps/stream_tester)

# 번역(i18n). 소스에는 tr("그룹.키") 처럼 키만 쓰고, 값은 언어별 JSON 에 둔다:
#   translations/en.json (기준, 모든 키) · ko.json · zh.json
# JSON 은 실행 파일에 리소스로 내장되고(libs/common/CMakeLists.txt), 여기서는 build/translations/ 로도 복사한다.
# 실행 폴더의 translations/<언어>.json 이 내장 값보다 우선하므로 문구만 고칠 때는 다시 빌드하지 않아도 된다.
set(VMS_LANGUAGE_FILES
    ${CMAKE_SOURCE_DIR}/translations/en.json
    ${CMAKE_SOURCE_DIR}/translations/ko.json
    ${CMAKE_SOURCE_DIR}/translations/zh.json
)
# 웹 화면. frontend/ (Vue + Vite)를 `npm run build` 하면 frontend/dist 가 생긴다. CMake 는 npm 을 돌리지 않고,
# 이미 만들어진 dist 를 build/web/ 으로 복사만 한다. 엔진은 실행 파일 옆의 web/ 을 API 와 같은 포트로 내려준다.
# dist 가 없으면 건너뛴다(웹 화면 없이 엔진은 그대로 돈다). 빌드할 때마다 확인하므로 다시 configure 할 필요는 없다.
file(WRITE "${CMAKE_BINARY_DIR}/copy_web.cmake" [=[
if(EXISTS "${SRC}/index.html")
    file(REMOVE_RECURSE "${DST}")
    file(COPY "${SRC}/" DESTINATION "${DST}")
    message(STATUS "Web UI copied to ${DST}")
else()
    message(STATUS "No frontend/dist (run `npm run build` in frontend/): web UI not copied")
endif()
]=])
add_custom_target(copy_web ALL
    COMMAND ${CMAKE_COMMAND} "-DSRC=${CMAKE_SOURCE_DIR}/frontend/dist" "-DDST=${CMAKE_BINARY_DIR}/web"
            -P "${CMAKE_BINARY_DIR}/copy_web.cmake"
    COMMENT "Copying the web UI (frontend/dist)"
)

add_custom_target(copy_translations ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/translations"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${VMS_LANGUAGE_FILES} "${CMAKE_BINARY_DIR}/translations"
    SOURCES ${VMS_LANGUAGE_FILES}
    COMMENT "Copying language files"
)
