# vms_ui_common: 여러 화면이 함께 쓰는 위젯과 테마.
add_library(vms_ui_common STATIC
    video_widget.cpp
    video_widget.h
    app_theme.cpp
    app_theme.h
)
target_include_directories(vms_ui_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vms_ui_common PUBLIC
    vms_stream
    Qt6::Widgets
)
