# vms_analysis: 지능형 검색의 엔진 쪽 (doc/intelligent-vms-concept.md). 지금은 주기 캡처와 Analyzer 호출까지:
# 허브에 흐르는 스트림에서 키프레임 한 장을 디코드해 JPEG 로 남기고 analysis.db 에 기록하고(CaptureScheduler),
# 그것을 Analyzer 서비스(HTTP)에 보내 결과를 저장한다(AnalysisQueue). 검색은 아직 없다.
# 엔진 전용이다. Qt Gui 에 의존하지 않는다(그림은 FFmpeg 로 만든다).
add_library(vms_analysis STATIC
    frame_grabber.cpp
    frame_grabber.h
    capture_scheduler.cpp
    capture_scheduler.h
    analysis_queue.cpp
    analysis_queue.h
    analysis_result.cpp
    analysis_result.h
    query_parser.cpp
    query_parser.h
)
target_include_directories(vms_analysis PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vms_analysis PUBLIC
    vms_common
    vms_device
    vms_stream_hub
    Qt6::Core
    Qt6::Network
    PkgConfig::FFMPEG
)
