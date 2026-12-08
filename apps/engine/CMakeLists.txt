# vms_engine.exe: 화면 없이 상시 도는 엔진(콘솔). 등록된 카메라를 녹화하고 카메라 이벤트를 저장한다.
# Qt Gui/Widgets 를 링크하지 않는다.
add_executable(vms_engine
    main.cpp
)
target_link_libraries(vms_engine PRIVATE
    vms_common
    vms_record
)
