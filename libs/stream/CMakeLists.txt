# vms_stream: RTSP 수신/디코드, 스트림 세션과 헬스 체크, 녹화, 파일 재생. FFmpeg 를 쓰는 유일한 모듈.
add_library(vms_stream STATIC
    stream_receiver.cpp
    stream_receiver.h
    stream_health_checker.cpp
    stream_health_checker.h
    stream_manager.cpp
    stream_manager.h
    video_decoder.cpp
    video_decoder.h
    playback_controller.cpp
    playback_controller.h
)
target_include_directories(vms_stream PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vms_stream PUBLIC
    vms_device
    Qt6::Core
    Qt6::Gui
    PkgConfig::FFMPEG
)
if(WIN32)
    target_link_libraries(vms_stream PUBLIC ws2_32)
endif()
