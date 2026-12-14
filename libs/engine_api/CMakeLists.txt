# vms_engine_api: 엔진이 여는 API 서버 (HTTP + WebSocket, 같은 포트).
# VMS.exe 와 웹 화면이 이 API 로 엔진에 접속한다. 스펙은 doc/engine-architecture.md 6절.
# FFmpeg, Qt Gui/Widgets 에 의존하지 않는다. 녹화 쪽(vms_record)과의 연결은 apps/engine/main.cpp 가 한다.
add_library(vms_engine_api STATIC
    auth_manager.cpp
    auth_manager.h
    event_channel.cpp
    event_channel.h
    onvif_service.cpp
    onvif_service.h
    ptz_service.cpp
    ptz_service.h
    discovery_service.cpp
    discovery_service.h
    live_channel.cpp
    live_channel.h
    playback_channel.cpp
    playback_channel.h
    webhook_notifier.cpp
    webhook_notifier.h
    api_server.cpp
    api_server_admin.cpp
    api_server_search.cpp
    api_server.h
)
target_include_directories(vms_engine_api PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vms_engine_api PUBLIC
    vms_common
    vms_model
    vms_device
    vms_stream_hub
    Qt6::Core
    Qt6::Network
    Qt6::HttpServer
    Qt6::WebSockets
)
