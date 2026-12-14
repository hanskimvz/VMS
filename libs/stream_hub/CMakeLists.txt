# vms_stream_hub: 엔진 안에서 카메라 세션(녹화 스레드)이 받은 패킷을 라이브 구독자에게 나눠 주는 StreamHub.
# 녹화 쪽(vms_record)이 넣고 API 쪽(vms_engine_api 의 LiveChannel)이 꺼낸다. 두 라이브러리가 서로를 모르게
# 하려고 따로 두었다. Qt Core 와 vms_model 만 쓴다 (FFmpeg 없음). 엔진 전용이다.
add_library(vms_stream_hub STATIC
    stream_hub.cpp
    stream_hub.h
    playback_feed.h
)
target_include_directories(vms_stream_hub PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vms_stream_hub PUBLIC
    vms_model
    Qt6::Core
)
