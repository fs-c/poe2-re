cmake_minimum_required(VERSION 3.20)
project(poe2-re LANGUAGES C CXX)

# The overlay and its loader are Windows code and rely on MSVC structured
# exception handling (__try): MSVC or clang-cl (the win64 preset, from Linux).
if (NOT MSVC)
    message(FATAL_ERROR "poe2-re builds with clang-cl or MSVC: use the win64 preset")
endif()

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}")

include(FetchContent)

FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.91.8
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(imgui)

FetchContent_Declare(minhook
    GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
    GIT_TAG v1.3.4
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(minhook)

add_library(imgui STATIC
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_dx12.cpp"
)
target_include_directories(imgui PUBLIC
    "${imgui_SOURCE_DIR}"
    "${imgui_SOURCE_DIR}/backends"
)
target_compile_features(imgui PUBLIC cxx_std_20)
target_compile_definitions(imgui PRIVATE UNICODE _UNICODE)

function(poe2_target name)
    target_include_directories(${name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_compile_features(${name} PRIVATE cxx_std_20)
    target_compile_definitions(${name} PRIVATE UNICODE _UNICODE)
    target_compile_options(${name} PRIVATE /W4 /permissive- /utf-8)
endfunction()

# poe2::kBuildId (include/build_id.hpp), from git at every build.
set(POE2_BUILD_ID "${CMAKE_BINARY_DIR}/build_id.cpp")
add_custom_target(build-id
    COMMAND "${CMAKE_COMMAND}" "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}" "-DOUT=${POE2_BUILD_ID}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/build_id.cmake"
    BYPRODUCTS "${POE2_BUILD_ID}"
)

add_library(poe2-inproc SHARED
    src/base/event_log.cpp
    src/base/event_log_win.cpp
    src/host/dllmain.cpp
    src/host/overlay.cpp
    src/host/hooks.cpp
    src/host/present.cpp
    src/host/dx11.cpp
    src/host/dx12.cpp
    src/host/input.cpp
    src/host/crash.cpp
    src/host/render_hooks.cpp
    src/host/ui_hooks.cpp
    src/game/access.cpp
    src/game/capture.cpp
    src/game/image.cpp
    src/game/memory.cpp
    src/game/pattern.cpp
    src/game/scene.cpp
    src/game/stats.cpp
    src/game/game_map.cpp
    src/game/damage.cpp
    src/game/danger.cpp
    src/game/guard.cpp
    src/game/world_view.cpp
    src/game/ui_pen.cpp
    src/game/game_files.cpp
    src/game/ui_controls.cpp
    src/ui/panel.cpp
    src/ui/native_panel.cpp
    ${POE2_BUILD_ID}
)
set_target_properties(poe2-inproc PROPERTIES PREFIX "" OUTPUT_NAME "poe2-inproc")
poe2_target(poe2-inproc)
target_link_libraries(poe2-inproc PRIVATE imgui minhook d3d11 d3d12 dxgi d3dcompiler dbghelp shell32 ole32)
target_include_directories(poe2-inproc PRIVATE "${minhook_SOURCE_DIR}/include"
                                               "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_options(poe2-inproc PRIVATE /Zi)
target_link_options(poe2-inproc PRIVATE /DEBUG)
add_dependencies(poe2-inproc build-id)

add_executable(poe2-load src/load.cpp ${POE2_BUILD_ID})
poe2_target(poe2-load)
add_dependencies(poe2-load build-id)
