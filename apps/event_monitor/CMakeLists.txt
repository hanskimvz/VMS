# event_monitor.exe: 엔진에 접속해 카메라 목록과 이벤트 채널의 알림을 콘솔에 찍는 디버깅용 클라이언트.
# engine_client 라이브러리를 화면 없이 확인하는 용도다. vms_device 를 링크하지 않는다(엔진 API 만 쓴다).
add_executable(event_monitor
    main.cpp
)
target_link_libraries(event_monitor PRIVATE
    vms_engine_client
)
