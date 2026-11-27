cmake_minimum_required(VERSION 3.20)
project(ComboPadPC LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(ComboPad WIN32
    src/main.cpp
    src/session.cpp
    src/usbmux.cpp
    src/plist.cpp
    src/net.cpp
    src/pen_injector.cpp
    src/keys.cpp
    src/monitors.cpp
    src/tray_icon.cpp
    src/log.cpp
    src/video.cpp
    src/capture.cpp
    src/convert.cpp
    src/cursor.cpp
    src/encoder.cpp
    src/vdisplay.cpp
    src/touch_injector.cpp
    src/crypto.cpp
    src/mdns.cpp
    src/webview.cpp
    src/json.cpp
    src/updater.cpp
    src/lang.cpp
    res/ComboPad.rc
    res/ComboPad.manifest
)

# Ресурсы зависят от страницы окна и загрузчика WebView2 — пересобирать .rc при их изменении.
set_source_files_properties(res/ComboPad.rc PROPERTIES OBJECT_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/ui/app.html;${CMAKE_CURRENT_SOURCE_DIR}/res/ComboPad.ico;${CMAKE_CURRENT_SOURCE_DIR}/third_party/webview2/WebView2Loader.dll;${CMAKE_CURRENT_SOURCE_DIR}/src/version.h")

# Windows 10 1809+ (нужно для виртуального пера InjectSyntheticPointerInput).
target_compile_definitions(ComboPad PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
    _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=0x0A000006
)

if(MSVC)
    target_compile_options(ComboPad PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8 /W4 /permissive->)
    # Статическая библиотека C++: на другом ПК не нужен «Visual C++ Redistributable».
    set_property(TARGET ComboPad PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

target_link_libraries(ComboPad PRIVATE
    ws2_32 user32 shell32 gdi32 advapi32 ole32 oleaut32 winmm
    d3d11 dxgi mfplat mfuuid setupapi cfgmgr32 bcrypt crypt32
    winhttp shlwapi dwmapi
)
