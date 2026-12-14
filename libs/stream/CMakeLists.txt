# vms_stream: RTSP 수신/디코드, 라이브 세션, 파일 재생. 헬스 체크의 프로브는 vms_stream_probe 에 있다.
add_library(vms_stream STATIC
    stream_receiver.cpp
    stream_receiver.h
    stream_manager.cpp
    stream_manager.h
)
target_include_directories(vms_stream PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vms_stream PUBLIC
    vms_common
    vms_engine_client
    Qt6::Core
    Qt6::Gui
    PkgConfig::FFMPEG
)
if(WIN32)
    target_link_libraries(vms_stream PUBLIC ws2_32)
endif()
