cmake_minimum_required(VERSION 3.14...3.24)
project(SteamDeckMotionCues)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(OpenGL_GL_PREFERENCE GLVND)

include(FetchContent)
set(BUILD_SHARED_LIBS OFF)
set(GLFW_BUILD_EXAMPLES OFF)
set(GLFW_BUILD_TESTS OFF)
set(GLFW_BUILD_DOCS OFF)
set(GLFW_BUILD_X11 ON)
set(GLFW_BUILD_WAYLAND OFF)
set(GLFW_INSTALL OFF)
FetchContent_Declare(glfw
    URL https://github.com/glfw/glfw/releases/download/3.4/glfw-3.4.zip
    URL_HASH SHA256=b5ec004b2712fd08e8861dc271428f048775200a2df719ccf575143ba749a3e9
    TLS_VERIFY ON
)
FetchContent_MakeAvailable(glfw)

find_package(OpenGL REQUIRED COMPONENTS OpenGL)
find_package(X11 REQUIRED)
find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)

# Client bindings for gamescope's ReShade protocol.
set(RESHADE_PROTOCOL ${CMAKE_CURRENT_SOURCE_DIR}/protocol/gamescope-reshade.xml)
set(RESHADE_HEADER ${CMAKE_CURRENT_BINARY_DIR}/gamescope-reshade-client-protocol.h)
set(RESHADE_CODE ${CMAKE_CURRENT_BINARY_DIR}/gamescope-reshade-protocol.c)
add_custom_command(
    OUTPUT ${RESHADE_HEADER}
    COMMAND ${WAYLAND_SCANNER} client-header ${RESHADE_PROTOCOL} ${RESHADE_HEADER}
    DEPENDS ${RESHADE_PROTOCOL}
)
add_custom_command(
    OUTPUT ${RESHADE_CODE}
    COMMAND ${WAYLAND_SCANNER} private-code ${RESHADE_PROTOCOL} ${RESHADE_CODE}
    DEPENDS ${RESHADE_PROTOCOL}
)

set(IMGUI_PATH imgui)
file(GLOB IMGUI_SOURCES
    ${IMGUI_PATH}/*.cpp
    ${IMGUI_PATH}/backends/imgui_impl_glfw.cpp
    ${IMGUI_PATH}/backends/imgui_impl_opengl3.cpp
)

add_library(imgui STATIC ${IMGUI_SOURCES})
target_include_directories(imgui PUBLIC ${IMGUI_PATH} ${IMGUI_PATH}/backends)
target_link_libraries(imgui PRIVATE glfw)

add_executable(SteamDeckMotionCues main.cpp gamescope_reshade.cpp ${RESHADE_CODE} ${RESHADE_HEADER})
target_include_directories(SteamDeckMotionCues PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(SteamDeckMotionCues PRIVATE
    imgui glfw OpenGL::OpenGL X11::X11 PkgConfig::WAYLAND_CLIENT ${CMAKE_DL_LIBS} Threads::Threads
)
