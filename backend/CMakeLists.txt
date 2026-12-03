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

set(IMGUI_PATH imgui)
file(GLOB IMGUI_SOURCES
    ${IMGUI_PATH}/*.cpp
    ${IMGUI_PATH}/backends/imgui_impl_glfw.cpp
    ${IMGUI_PATH}/backends/imgui_impl_opengl3.cpp
)

add_library(imgui STATIC ${IMGUI_SOURCES})
target_include_directories(imgui PUBLIC ${IMGUI_PATH} ${IMGUI_PATH}/backends)
target_link_libraries(imgui PRIVATE glfw)

add_executable(SteamDeckMotionCues main.cpp)
target_link_libraries(SteamDeckMotionCues PRIVATE
    imgui glfw OpenGL::OpenGL X11::X11 ${CMAKE_DL_LIBS} Threads::Threads
)
