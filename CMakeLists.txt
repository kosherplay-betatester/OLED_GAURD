cmake_minimum_required(VERSION 3.20)

project(OLEDGuard LANGUAGES CXX RC)  # the version lives in res/version.h

if(NOT MSVC)
    message(FATAL_ERROR "OLED Guard builds with MSVC only.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static CRT (/MT) so the exe has no runtime dependencies.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
# /GL + /LTCG in Release.
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)

add_executable(OLEDGuard WIN32
    src/main.cpp
    src/App.cpp
    src/Effects.cpp
    src/Graphics.cpp
    src/Log.cpp
    src/Overlay.cpp
    src/PointerShield.cpp
    src/Settings.cpp
    src/SettingsWindow.cpp
    src/Theme.cpp
    src/Tray.cpp
    src/Update.cpp
    res/OLEDGuard.rc
    res/OLEDGuard.manifest
)

target_compile_definitions(OLEDGuard PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)

target_compile_options(OLEDGuard PRIVATE
    /W4 /permissive- /utf-8 /EHsc
    $<$<CONFIG:Release>:/O2 /Gy /Gw>)

target_link_options(OLEDGuard PRIVATE
    $<$<CONFIG:Release>:/OPT:REF /OPT:ICF>)

target_link_libraries(OLEDGuard PRIVATE
    user32 shell32 advapi32 dwmapi wtsapi32 powrprof comdlg32 comctl32 winhttp bcrypt version d3d11 d2d1 dwrite dcomp)

# The portable exe lands in bin/ (Release) or bin/Debug.
set_target_properties(OLEDGuard PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_SOURCE_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_SOURCE_DIR}/bin/Debug")
