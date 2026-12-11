cmake_minimum_required(VERSION 3.20)
project(FrameGen CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# WIN32 = app de janela (sem console). Use "FrameGen.exe --console" para ver o log.
add_executable(FrameGen WIN32 src/main.cpp src/ui.cpp res/framegen.rc)
target_compile_definitions(FrameGen PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00 UNICODE _UNICODE)
target_link_libraries(FrameGen PRIVATE d3d11 dxgi dcomp d3dcompiler user32
                                       d2d1 dwrite dwmapi windowscodecs ole32 avrt)

if(MSVC)
    # Mantem "int main()" como ponto de entrada mesmo no subsistema WINDOWS
    target_link_options(FrameGen PRIVATE /ENTRY:mainCRTStartup)
    target_compile_options(FrameGen PRIVATE /utf-8)
endif()

# Copia os shaders para junto do .exe
add_custom_command(TARGET FrameGen POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/shaders $<TARGET_FILE_DIR:FrameGen>/shaders)
