# vms_device_ui: 장치 관리 화면(검색/추가/수정/IP 변경). 미리보기 때문에 vms_stream 에 의존한다.
add_library(vms_device_ui STATIC
    device_manage_widget.cpp
    device_manage_widget.h
    add_camera_dialog.cpp
    add_camera_dialog.h
    network_settings_dialog.cpp
    network_settings_dialog.h
)
target_include_directories(vms_device_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vms_device_ui PUBLIC
    vms_device
    vms_stream
    vms_ui_common
    Qt6::Widgets
)
