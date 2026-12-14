# vms_model: 엔진과 클라이언트가 함께 쓰는 값 타입과 그 JSON 형식.
# DB(Qt Sql), FFmpeg, Qt Gui 에 의존하지 않는다. 클라이언트가 vms_device 를 링크하지 않고도
# CameraInfo 등을 쓸 수 있게 하려고 분리했다. Qt Network 는 UserAccount 의 PBKDF2(QPasswordDigestor) 때문에 필요하다.
add_library(vms_model STATIC
    camera.h
    camera_directory.h
    camera_editor.h
    camera_event.h
    capture_info.h
    query_parse.h
    recording_info.h
    record_schedule.h
    user_account.cpp
    user_account.h
    api_json.cpp
    api_json.h
    media_frame.cpp
    media_frame.h
    onvif_types.h
    onvif_gateway.h
    discovery_gateway.h
    onvif_json.cpp
    onvif_json.h
)
target_include_directories(vms_model PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vms_model PUBLIC
    Qt6::Core
    Qt6::Network
)
