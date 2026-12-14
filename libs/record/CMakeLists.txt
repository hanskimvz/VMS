# vms_record: 카메라 메인 스트림을 디코드 없이 세그먼트 파일로 저장하고, 같은 RTSP 세션의
# 메타데이터 트랙에서 카메라 이벤트를 꺼낸다. 녹화 인덱스와 이벤트는 vms.db 에 쓴다.
# Qt Gui/Widgets 에 의존하지 않는다 (엔진은 화면 없는 프로세스다).
add_library(vms_record STATIC
    segment_writer.cpp
    segment_writer.h
    record_session.cpp
    record_session.h
    link_event_logger.cpp
    link_event_logger.h
    record_manager.cpp
    record_manager.h
    storage_cleaner.cpp
    storage_cleaner.h
    live_session_manager.cpp
    live_session_manager.h
    stream_health_monitor.cpp
    stream_health_monitor.h
)
target_include_directories(vms_record PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vms_record PUBLIC
    vms_device
    vms_event
    vms_stream_probe
    vms_stream_hub
    Qt6::Core
    PkgConfig::FFMPEG
)
if(WIN32)
    target_link_libraries(vms_record PUBLIC ws2_32)
endif()
