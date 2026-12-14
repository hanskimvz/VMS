# vms_device: 장치 등록부(SQLite), ONVIF 클라이언트, 장치 검색.
# FFmpeg 와 Qt Widgets 에 의존하지 않는다. 이 경계를 유지할 것.
# 값 타입(CameraInfo, RecordingInfo, CameraEvent, UserAccount)은 vms_model 에 있다.
add_library(vms_device STATIC
    database.cpp
    database.h
    camera_store.cpp
    camera_store.h
    user_store.cpp
    user_store.h
    recording_store.cpp
    recording_store.h
    capture_store.cpp
    capture_store.h
    event_store.cpp
    event_store.h
    device_registry.cpp
    device_registry.h
    onvif_client.cpp
    onvif_client.h
    device_discovery.cpp
    device_discovery.h
    local_interfaces.cpp
    local_interfaces.h
)
target_include_directories(vms_device PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vms_device PUBLIC
    vms_common
    vms_model
    Qt6::Core
    Qt6::Network
    Qt6::Sql
)
