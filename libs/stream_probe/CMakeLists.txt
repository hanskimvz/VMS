# vms_stream_probe: RTSP 스트림을 실제로 열어 보고 받을 수 있는지 확인하는 StreamHealthChecker 하나.
# 엔진(vms_record 의 StreamHealthMonitor)과, 엔진 없이 혼자 도는 device_manager.exe(vms_stream 의 StreamManager)가
# 함께 쓴다. 엔진이 링크하므로 Qt Gui 에 의존하지 않는다.
add_library(vms_stream_probe STATIC
    stream_health_checker.cpp
    stream_health_checker.h
)
target_include_directories(vms_stream_probe PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vms_stream_probe PUBLIC
    vms_common
    Qt6::Core
    PkgConfig::FFMPEG
)
if(WIN32)
    target_link_libraries(vms_stream_probe PUBLIC ws2_32)
endif()
