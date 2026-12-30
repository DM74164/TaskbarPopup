cmake_minimum_required(VERSION 3.16)
project(TaskbarPopup LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(TP_SOURCES
    src/main.cpp
    src/hook.cpp
    src/fullscreen.cpp
    src/taskbar_anim.cpp
    src/desktop_icons.cpp
    src/windows.cpp
    src/popup.cpp
    src/glass.cpp
    src/levels.cpp
    src/settings_dialog.cpp
    src/pinned.cpp
    src/util.cpp
    src/diagnostics.cpp
    src/features.cpp
    src/window_tools.cpp
    src/catalog.cpp
    src/elevation.cpp
    src/apps.cpp
    src/search.cpp
    src/app_menu.cpp
    src/thumbnail.cpp
    src/update.cpp
    src/float_windows.cpp
    src/hotkeys.cpp
    src/tray.cpp
    src/tray_drag.cpp
    src/lang.cpp
    src/radios.cpp
    src/attention.cpp
    src/indicators.cpp
    src/media.cpp
)
add_executable(TaskbarPopup WIN32 ${TP_SOURCES} src/app.rc)

set(TP_WIN_DEFINITIONS UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_compile_definitions(TaskbarPopup PRIVATE ${TP_WIN_DEFINITIONS})

if(NOT DEFINED TP_VERSION AND DEFINED ENV{TP_VERSION})
    set(TP_VERSION "$ENV{TP_VERSION}")
endif()
if(DEFINED TP_VERSION)
    string(REGEX REPLACE "^[vV]" "" TP_VER_CLEAN "${TP_VERSION}")
    string(REPLACE "." ";" TP_VER_LIST "${TP_VER_CLEAN}")
    list(LENGTH TP_VER_LIST TP_VER_COUNT)
    if(TP_VER_COUNT EQUAL 3)
        list(GET TP_VER_LIST 0 TP_VER_MAJOR)
        list(GET TP_VER_LIST 1 TP_VER_MINOR)
        list(GET TP_VER_LIST 2 TP_VER_PATCH)
        target_compile_definitions(TaskbarPopup PRIVATE
            TP_VERSION_MAJOR=${TP_VER_MAJOR}
            TP_VERSION_MINOR=${TP_VER_MINOR}
            TP_VERSION_PATCH=${TP_VER_PATCH})
        set_property(SOURCE src/app.rc APPEND PROPERTY COMPILE_DEFINITIONS
            TP_VERSION_MAJOR=${TP_VER_MAJOR}
            TP_VERSION_MINOR=${TP_VER_MINOR}
            TP_VERSION_PATCH=${TP_VER_PATCH})
    endif()
endif()

set(TP_WIN_LIBRARIES
    user32 gdi32 gdiplus shell32 comctl32 dwmapi shcore advapi32 ole32 uuid
    oleaut32 dxva2 winhttp iphlpapi imm32 comdlg32 psapi)
target_link_libraries(TaskbarPopup PRIVATE ${TP_WIN_LIBRARIES})

if(MSVC)
    # 源文件和路径可能含中文，资源编译器也要按 UTF-8 读取。
    string(APPEND CMAKE_RC_FLAGS " /c65001")
    target_compile_options(TaskbarPopup PRIVATE /utf-8 /W4)
    # 清单由 app.rc 嵌入，关掉链接器自动生成的那份
    target_link_options(TaskbarPopup PRIVATE /MANIFEST:NO)
    set_property(TARGET TaskbarPopup PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
    target_compile_options(TaskbarPopup PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
    target_link_options(TaskbarPopup PRIVATE -municode -static -static-libgcc -static-libstdc++)
endif()

option(BUILD_TESTING "Build Windows regression checks" OFF)
if(BUILD_TESTING)
    enable_testing()
    set(TP_CHECK_SOURCES ${TP_SOURCES})
    # 这些模块在测试的翻译单元里编译，该处替换涉及桌面或 Explorer 的 Win32 调用。
    list(REMOVE_ITEM TP_CHECK_SOURCES src/apps.cpp src/search.cpp src/catalog.cpp src/window_tools.cpp
        src/desktop_icons.cpp src/elevation.cpp src/float_windows.cpp src/fullscreen.cpp
        src/hook.cpp src/indicators.cpp src/levels.cpp src/popup.cpp src/taskbar_anim.cpp
        src/settings_dialog.cpp src/thumbnail.cpp src/tray.cpp src/tray_drag.cpp)
    add_executable(TaskbarPopupChecks ${TP_CHECK_SOURCES}
        tests/checks.cpp tests/desktop_check.cpp tests/elevation_check.cpp tests/float_windows_check.cpp tests/fullscreen_check.cpp
        tests/hook_check.cpp tests/ime_check.cpp tests/levels_check.cpp tests/popup_check.cpp tests/recovery_check.cpp
        tests/search_check.cpp tests/settings_check.cpp tests/taskbar_anim_check.cpp tests/thumbnail_check.cpp tests/tray_check.cpp tests/tray_visual_check.cpp)
    target_compile_definitions(TaskbarPopupChecks PRIVATE ${TP_WIN_DEFINITIONS})
    target_link_libraries(TaskbarPopupChecks PRIVATE ${TP_WIN_LIBRARIES})
    if(MSVC)
        target_compile_options(TaskbarPopupChecks PRIVATE /utf-8 /W4)
        set_property(TARGET TaskbarPopupChecks PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    endif()
    foreach(check IN ITEMS tray-icons tray-legacy-settings tray-drag tray-animation tray-cursor glass-live settings-pages settings-transfer
                           desktop-restore host-settings panel-status ime edge-filter popup-dismiss diagnostic-summary
                           fullscreen win-key mixed-dpi elevation float-windows brightness smart-search window-management tray-management
                           enhancements panel-stress recovery)
        add_test(NAME ${check} COMMAND TaskbarPopupChecks ${check})
        set_tests_properties(${check} PROPERTIES TIMEOUT 30)
    endforeach()
endif()
