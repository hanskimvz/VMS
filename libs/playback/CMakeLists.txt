# vms_playback: 엔진의 녹화 재생. 세그먼트 파일(MKV)을 읽어 라이브와 같은 형식의 패킷으로 내보낸다.
# API 쪽(vms_engine_api 의 PlaybackChannel)은 vms_stream_hub 의 PlaybackFeed 인터페이스로만 이것을 쓴다.
# 엔진 전용이다. Qt Gui 에 의존하지 않는다.
add_library(vms_playback STATIC
    clip_exporter.cpp
    clip_exporter.h
    playback_service.cpp
    playback_service.h
    playback_session.cpp
    playback_session.h
)
target_include_directories(vms_playback PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vms_playback PUBLIC
    vms_device
    vms_stream_hub
    Qt6::Core
    PkgConfig::FFMPEG
)
