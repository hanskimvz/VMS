# vms_engine.exe: 화면 없이 상시 도는 엔진(콘솔). 등록된 카메라를 녹화하고 카메라 이벤트를 저장하며,
# 클라이언트(VMS.exe, 웹)가 접속하는 API 서버(HTTP + WebSocket)를 연다.
# Qt Gui/Widgets 를 링크하지 않는다.
add_executable(vms_engine
    main.cpp
    main_loop_watch.cpp
    main_loop_watch.h
)
if(WIN32)
    # 서비스 등록과 SCM 연결 (--install, --uninstall, --service)
    target_sources(vms_engine PRIVATE engine_service.cpp engine_service.h)
    # "다른 PC 의 접속 허용"을 켰을 때 Windows 방화벽 규칙을 넣고 뺀다
    target_sources(vms_engine PRIVATE engine_firewall.cpp engine_firewall.h)
endif()
target_link_libraries(vms_engine PRIVATE
    vms_common
    vms_record
    vms_playback
    vms_analysis
    vms_engine_api
)
