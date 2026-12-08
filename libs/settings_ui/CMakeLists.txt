# vms_settings_ui: 시스템 설정 화면(일반, 사용자·로그인, 저장 공간, 네트워크/ONVIF)과 로그인 대화상자.
# 설정 값은 vms_common 의 AppSettings(settings.ini), 사용자는 vms_device 의 Database(users 테이블)에 있다.
# FFmpeg 에 의존하지 않는다.
add_library(vms_settings_ui STATIC
    system_settings_widget.cpp
    system_settings_widget.h
    settings_page.cpp
    settings_page.h
    general_settings_page.cpp
    general_settings_page.h
    user_settings_page.cpp
    user_settings_page.h
    user_edit_dialog.cpp
    user_edit_dialog.h
    storage_settings_page.cpp
    storage_settings_page.h
    protocol_settings_page.cpp
    protocol_settings_page.h
    login_dialog.cpp
    login_dialog.h
)
target_include_directories(vms_settings_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vms_settings_ui PUBLIC
    vms_common
    vms_device
    Qt6::Widgets
)
