# vms_device: 장치 등록부(SQLite), ONVIF 클라이언트, 장치 검색.
# FFmpeg 와 Qt Widgets 에 의존하지 않는다. 이 경계를 유지할 것.
add_library(vms_device STATIC
    camera.h
    recording_info.h
    camera_event.h
    database.cpp
    database.h
    device_registry.cpp
    device_registry.h
    onvif_client.cpp
    onvif_client.h
    device_discovery.cpp
    device_discovery.h
    local_interfaces.cpp
    local_interfaces.h
    user_account.cpp
    user_account.h
)
target_include_directories(vms_device PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vms_device PUBLIC
    vms_common
    Qt6::Core
    Qt6::Network
    Qt6::Sql
)
