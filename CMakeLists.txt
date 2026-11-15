cmake_minimum_required(VERSION 3.20)
project(actxaablur LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# fxc comes with the Windows SDK. Outside a developer prompt, take the newest
# SDK installed in the default place.
file(GLOB SDK_BIN LIST_DIRECTORIES true "C:/Program Files (x86)/Windows Kits/10/bin/10.*/x64")
list(SORT SDK_BIN)
list(REVERSE SDK_BIN)
find_program(FXC fxc REQUIRED HINTS "$ENV{WindowsSdkVerBinPath}x64" ${SDK_BIN})

set(header ${CMAKE_CURRENT_BINARY_DIR}/shaders/motionblur.h)
add_custom_command(
    OUTPUT ${header}
    COMMAND ${FXC} /nologo /T cs_5_0 /E main /O3 /Vn motionblur_cs /Fh ${header} ${CMAKE_CURRENT_SOURCE_DIR}/shaders/motionblur.hlsl
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/motionblur.hlsl
    COMMENT "Compiling motionblur.hlsl")

# One source, one add-on per game. The leading 00- makes ReShade load the
# add-on first.
function(add_txaablur target output game mask)
    add_library(${target} SHARED src/txaablur.cpp ${header})
    target_include_directories(${target} PRIVATE
        deps/reshade/include
        deps/imgui
        ${CMAKE_CURRENT_BINARY_DIR}/shaders)
    target_link_libraries(${target} PRIVATE d3d11 dxgi d3dcompiler)
    target_compile_definitions(${target} PRIVATE UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS "ACMB_GAME=\"${game}\"" ACMB_MASK_DEFAULT=${mask})
    target_compile_options(${target} PRIVATE /W3 /utf-8)
    set_target_properties(${target} PROPERTIES OUTPUT_NAME ${output} SUFFIX ".addon64")
endfunction()

# The stencil bits that mark characters were found in Syndicate. Unity is
# left off until its own are found with "Show the mask".
add_txaablur(mb_syndicate "00-ACSyndicate-MotionBlur" "Syndicate" 154)
add_txaablur(mb_unity "00-ACUnity-MotionBlur" "Unity" 0)
