cmake_minimum_required(VERSION 3.15)
project(NanoCNC VERSION 1.0.0 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Configure output directories
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

if(MINGW)
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -static -static-libgcc -static-libstdc++")
endif()

# Setup third-party dependencies

# 1. GLFW
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(thirdparty/glfw)

# 2. wjwwood/serial
# The serial library has a standard CMakeLists.txt that builds the library.
add_subdirectory(thirdparty/serial)

# 3. ImGui (header + cpp only, no CMake build built-in, so we define it here)
set(IMGUI_DIR thirdparty/imgui)
add_library(imgui STATIC
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_demo.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_glfw.cpp
)

if(WIN32)
    target_sources(imgui PRIVATE ${IMGUI_DIR}/backends/imgui_sw.cpp ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp)
    target_link_libraries(imgui PUBLIC glfw gdi32 opengl32)
elseif(APPLE)
    target_sources(imgui PRIVATE ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp)
    target_link_libraries(imgui PUBLIC glfw)
else()
    target_sources(imgui PRIVATE ${IMGUI_DIR}/backends/imgui_impl_opengl2.cpp)
    target_link_libraries(imgui PUBLIC glfw)
endif()

target_include_directories(imgui PUBLIC 
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends
)

# 4. Main Application
file(GLOB_RECURSE SRC_FILES "src/*.cpp")
# Include a placeholder main.cpp if it's empty so CMake doesn't complain during the first config
if (NOT SRC_FILES)
    file(WRITE ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp "int main() { return 0; }")
    set(SRC_FILES "src/main.cpp")
endif()
add_executable(NanoCNC WIN32 MACOSX_BUNDLE ${SRC_FILES})

# Include directories
target_include_directories(NanoCNC PRIVATE 
    src
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends
    thirdparty/serial/include
)

# Link libraries
if(WIN32)
    target_link_libraries(NanoCNC PRIVATE imgui glfw serial setupapi)
elseif(APPLE)
    target_link_libraries(NanoCNC PRIVATE imgui glfw serial "-framework IOKit" "-framework CoreFoundation" "-framework OpenGL")
else()
    target_link_libraries(NanoCNC PRIVATE imgui glfw serial)
endif()

# Hide console window in release mode on Windows, keep it in debug mode for logs.
if(MSVC)
    set_target_properties(NanoCNC PROPERTIES LINK_FLAGS_RELEASE "/SUBSYSTEM:WINDOWS")
elseif(MINGW)
    target_link_options(NanoCNC PUBLIC $<$<CONFIG:Release>:-mwindows>)
endif()
