# stream_tester.exe: 엔진의 라이브 중계(/ws/live)를 받아 디코드해 보여 주고 지연·누락을 재는 시험 프로그램.
# 계획 0-3(중계 시제품)의 확인 도구다. 카메라에 직접 붙지 않으며 vms_device 를 링크하지 않는다.
add_executable(stream_tester
    main.cpp
)
target_link_libraries(stream_tester PRIVATE
    vms_engine_client
    Qt6::Widgets
    PkgConfig::FFMPEG
)
