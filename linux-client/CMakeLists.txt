cmake_minimum_required(VERSION 3.16)
project(freakdisplay-client CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED sdl2)
pkg_check_modules(AVCODEC REQUIRED libavcodec)
pkg_check_modules(AVUTIL REQUIRED libavutil)
pkg_check_modules(AVFORMAT REQUIRED libavformat)
pkg_check_modules(SWSCALE REQUIRED libswscale)
pkg_check_modules(PULSE_SIMPLE REQUIRED libpulse-simple)

set(IMGUI_DIR ${CMAKE_SOURCE_DIR}/../third_party/imgui)

add_executable(freakdisplay-client
    src/main.cpp
    src/NetworkClient.cpp
    src/Discovery.cpp
    src/VideoDecoder.cpp
    src/Renderer.cpp
    src/AudioPlayback.cpp

    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/imgui_demo.cpp
    ${IMGUI_DIR}/backends/imgui_impl_sdl2.cpp
    ${IMGUI_DIR}/backends/imgui_impl_sdlrenderer2.cpp
)

target_include_directories(freakdisplay-client PRIVATE
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends
    ${SDL2_INCLUDE_DIRS}
    ${AVCODEC_INCLUDE_DIRS}
    ${AVUTIL_INCLUDE_DIRS}
    ${AVFORMAT_INCLUDE_DIRS}
    ${SWSCALE_INCLUDE_DIRS}
    ${PULSE_SIMPLE_INCLUDE_DIRS}
)

target_link_libraries(freakdisplay-client PRIVATE
    ${SDL2_LIBRARIES}
    ${AVCODEC_LIBRARIES}
    ${AVUTIL_LIBRARIES}
    ${AVFORMAT_LIBRARIES}
    ${SWSCALE_LIBRARIES}
    ${PULSE_SIMPLE_LIBRARIES}
    pthread
)

target_link_directories(freakdisplay-client PRIVATE
    ${SDL2_LIBRARY_DIRS}
    ${AVCODEC_LIBRARY_DIRS}
    ${AVUTIL_LIBRARY_DIRS}
    ${SWSCALE_LIBRARY_DIRS}
    ${PULSE_SIMPLE_LIBRARY_DIRS}
)

install(TARGETS freakdisplay-client RUNTIME DESTINATION bin)

# Development-only self-test (see src/test_decode.cpp) -- not packaged.
add_executable(test_decode EXCLUDE_FROM_ALL src/test_decode.cpp src/VideoDecoder.cpp)
target_include_directories(test_decode PRIVATE ${AVCODEC_INCLUDE_DIRS} ${AVUTIL_INCLUDE_DIRS})
target_link_libraries(test_decode PRIVATE ${AVCODEC_LIBRARIES} ${AVUTIL_LIBRARIES})
target_link_directories(test_decode PRIVATE ${AVCODEC_LIBRARY_DIRS} ${AVUTIL_LIBRARY_DIRS})

