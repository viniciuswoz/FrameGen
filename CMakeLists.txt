cmake_minimum_required(VERSION 3.20)
project(FrameGen CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(FrameGen src/main.cpp)
target_compile_definitions(FrameGen PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00 UNICODE _UNICODE)
target_link_libraries(FrameGen PRIVATE d3d11 dxgi dcomp d3dcompiler user32)

# Copia os shaders para junto do .exe
add_custom_command(TARGET FrameGen POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/shaders $<TARGET_FILE_DIR:FrameGen>/shaders)
