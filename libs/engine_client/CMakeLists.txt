# vms_engine_client: 클라이언트(VMS.exe 등)가 엔진 API 에 접속하는 쪽.
# 스펙은 doc/engine-architecture.md 5절(클라이언트 구조)과 6절(API).
# vms_device(DB, ONVIF), vms_record, FFmpeg 를 링크하지 않는다. 엔진과 함께 쓰는 것은 vms_model 뿐이다.
add_library(vms_engine_client STATIC
    engine_client.cpp
    engine_client.h
    remote_device_registry.cpp
    remote_device_registry.h
    engine_camera_editor.cpp
    engine_camera_editor.h
    remote_onvif_client.cpp
    remote_onvif_client.h
    remote_device_discovery.cpp
    remote_device_discovery.h
    media_stream.cpp
    media_stream.h
    engine_settings_mirror.cpp
    engine_settings_mirror.h
)
target_include_directories(vms_engine_client PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vms_engine_client PUBLIC
    vms_model
    vms_common
    Qt6::Core
    Qt6::Network
    Qt6::WebSockets
)
