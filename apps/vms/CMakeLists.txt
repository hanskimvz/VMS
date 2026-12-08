# VMS.exe: 전체 프로그램.
add_executable(VMS
    main.cpp
    main_window.cpp
    main_window.h
    video_grid.cpp
    video_grid.h
    camera_tree.cpp
    camera_tree.h
    playback_view.cpp
    playback_view.h
    timeline_widget.cpp
    timeline_widget.h
    ptz_control.cpp
    ptz_control.h
    ${CMAKE_SOURCE_DIR}/resources/resources.qrc
)
target_link_libraries(VMS PRIVATE
    vms_common
    vms_device_ui
    vms_settings_ui
)
if(WIN32)
    set_target_properties(VMS PROPERTIES WIN32_EXECUTABLE TRUE)
endif()
