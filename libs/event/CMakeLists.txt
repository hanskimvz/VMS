# vms_event: 카메라 이벤트 해석. 지금은 RTSP 메타데이터 트랙(ONVIF MetadataStream XML) 파서만 있다.
# FFmpeg 에 의존하지 않는다. 바이트를 받아 CameraEvent 를 돌려줄 뿐이라 입력 경로(RTSP, PullPoint)와 무관하다.
add_library(vms_event STATIC
    onvif_metadata_parser.cpp
    onvif_metadata_parser.h
)
target_include_directories(vms_event PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vms_event PUBLIC
    vms_device
    Qt6::Core
)
