# system_settings.exe: 시스템 설정 모듈 단독 실행 파일.
add_executable(system_settings
    main.cpp
)
target_link_libraries(system_settings PRIVATE
    vms_common
    vms_ui_common
    vms_settings_ui
)
if(WIN32)
    set_target_properties(system_settings PROPERTIES WIN32_EXECUTABLE TRUE)
endif()
