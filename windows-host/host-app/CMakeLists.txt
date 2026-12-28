# FreakDisplayHost.exe
#
# Build (from a "x64 Native Tools Command Prompt for VS" or any shell with
# MSVC on PATH), with SDL2 available via vcpkg:
#
#   vcpkg install sdl2:x64-windows
#   cmake -B build -S . -DCMAKE_TOOLCHAIN_FILE=<vcpkg_root>/scripts/buildsystems/vcpkg.cmake
#   cmake --build build --config Release
#
# See docs/BUILD_WINDOWS.md for the full walkthrough, including the
# separate IddCx driver project (which is NOT built by this CMakeLists --
# the driver needs a real WDK-templated Visual Studio project, see that
# doc for why).

cmake_minimum_required(VERSION 3.20)
project(FreakDisplayHost CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(SDL2 CONFIG REQUIRED)

set(IMGUI_DIR ${CMAKE_SOURCE_DIR}/../../third_party/imgui)

add_executable(FreakDisplayHost WIN32
    main.cpp
    Encoder.cpp
    NetworkServer.cpp
    AudioCapture.cpp
    app.manifest

    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/imgui_demo.cpp
    ${IMGUI_DIR}/backends/imgui_impl_sdl2.cpp
    ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp
)

target_include_directories(FreakDisplayHost PRIVATE
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends
)

target_link_libraries(FreakDisplayHost PRIVATE
    SDL2::SDL2 SDL2::SDL2main
    opengl32
)

# Console-visible errors during early bring-up: comment the WIN32 keyword
# above (add_executable) out temporarily if you want a console window for
# printf-debugging instead of pure GUI-subsystem behavior.
