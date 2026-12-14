# device_manager.exe: 장치 관리 모듈 단독 실행 파일.
add_executable(device_manager
    main.cpp
)
target_link_libraries(device_manager PRIVATE
    vms_common
    vms_device_ui
    vms_engine_client
)
if(WIN32)
    set_target_properties(device_manager PROPERTIES WIN32_EXECUTABLE TRUE)
endif()
