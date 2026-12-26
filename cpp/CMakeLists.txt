cmake_minimum_required(VERSION 3.20)
project(bf2142_demo_analyzer LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "This project targets 32-bit x86 BF2142.exe (sizeof(void*) must be 4). Configure with a 32-bit x86 toolchain.")
endif()

include(FetchContent)

# 1. MinHook (use vendored third_party/minhook if available, otherwise FetchContent)
set(MINHOOK_LOCAL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/minhook")
if(EXISTS "${MINHOOK_LOCAL_DIR}/include/MinHook.h")
    add_library(minhook STATIC
        "${MINHOOK_LOCAL_DIR}/src/buffer.c"
        "${MINHOOK_LOCAL_DIR}/src/hook.c"
        "${MINHOOK_LOCAL_DIR}/src/trampoline.c"
        "${MINHOOK_LOCAL_DIR}/src/hde/hde32.c"
    )
    target_include_directories(minhook PUBLIC "${MINHOOK_LOCAL_DIR}/include")
else()
    FetchContent_Declare(
        minhook
        GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
        GIT_TAG v1.3.4
    )
    FetchContent_MakeAvailable(minhook)
endif()

# 2. Dear ImGui (use vendored third_party/imgui if available, otherwise FetchContent)
set(IMGUI_LOCAL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")
if(NOT EXISTS "${IMGUI_LOCAL_DIR}/imgui.h")
    FetchContent_Declare(
        imgui_src
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG v1.91.8
    )
    FetchContent_MakeAvailable(imgui_src)
    set(IMGUI_LOCAL_DIR "${imgui_src_SOURCE_DIR}")
endif()

add_library(imgui STATIC
    "${IMGUI_LOCAL_DIR}/imgui.cpp"
    "${IMGUI_LOCAL_DIR}/imgui_draw.cpp"
    "${IMGUI_LOCAL_DIR}/imgui_tables.cpp"
    "${IMGUI_LOCAL_DIR}/imgui_widgets.cpp"
    "${IMGUI_LOCAL_DIR}/backends/imgui_impl_win32.cpp"
    "${IMGUI_LOCAL_DIR}/backends/imgui_impl_dx9.cpp"
)
target_include_directories(imgui PUBLIC
    "${IMGUI_LOCAL_DIR}"
    "${IMGUI_LOCAL_DIR}/backends"
)
target_link_libraries(imgui PUBLIC d3d9 dwmapi gdi32 imm32)

# Common compiler options for 32-bit Win32 + SEH support
set(COMMON_COMPILE_DEFS WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
set(COMMON_COMPILE_OPTS "")
set(COMMON_LINK_OPTS "")

if(MINGW OR CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        list(APPEND COMMON_COMPILE_OPTS -fms-extensions)
    endif()
    list(APPEND COMMON_LINK_OPTS -static-libgcc -static-libstdc++ -Wl,--kill-at)
endif()

# Shared core sources
set(CORE_SOURCES
    core/safe_mem.cpp
    core/math3d.cpp
    core/game_state.cpp
    core/raycast.cpp
)

set(ANALYZER_SOURCES
    analyzer/aim_analyzer.cpp
    analyzer/match_exporter.cpp
    analyzer/minimap_tex.cpp
    analyzer/overlay_ui.cpp
    analyzer/dllmain.cpp
)

# 3. Internal DX9 Demo Analyzer Library (bf2142_internal.dll)
add_library(bf2142_internal SHARED
    ${CORE_SOURCES}
    ${ANALYZER_SOURCES}
)
set_target_properties(bf2142_internal PROPERTIES
    PREFIX ""
    OUTPUT_NAME "bf2142_internal"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/.."
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/.."
)
target_include_directories(bf2142_internal PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/core"
    "${CMAKE_CURRENT_SOURCE_DIR}/analyzer"
)
target_compile_definitions(bf2142_internal PRIVATE ${COMMON_COMPILE_DEFS})
target_compile_options(bf2142_internal PRIVATE ${COMMON_COMPILE_OPTS})
target_link_options(bf2142_internal PRIVATE ${COMMON_LINK_OPTS})
target_link_libraries(bf2142_internal PRIVATE minhook imgui d3d9 user32 gdi32 kernel32)

# 3b. Shared / Demo-Only Build (bf2142_internal_shared.dll) — disabled outside BattleRecorder demos, stripped
add_library(bf2142_internal_shared SHARED
    ${CORE_SOURCES}
    ${ANALYZER_SOURCES}
)
set_target_properties(bf2142_internal_shared PROPERTIES
    PREFIX ""
    OUTPUT_NAME "bf2142_internal_shared"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/.."
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/.."
)
target_include_directories(bf2142_internal_shared PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/core"
    "${CMAKE_CURRENT_SOURCE_DIR}/analyzer"
)
target_compile_definitions(bf2142_internal_shared PRIVATE ${COMMON_COMPILE_DEFS} DEMO_ONLY_BUILD)
target_compile_options(bf2142_internal_shared PRIVATE ${COMMON_COMPILE_OPTS})
if(MINGW OR CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_link_options(bf2142_internal_shared PRIVATE ${COMMON_LINK_OPTS} -s)
else()
    target_link_options(bf2142_internal_shared PRIVATE ${COMMON_LINK_OPTS} /DEBUG:NONE)
endif()
target_link_libraries(bf2142_internal_shared PRIVATE minhook imgui d3d9 user32 gdi32 kernel32)

# 3c. Lightweight 32-bit x86 Proxy DLL (dinput8.dll) — loads bf2142_internal_shared.dll from same folder
add_library(dinput8_proxy SHARED
    tools/proxy/dinput8_proxy.cpp
    tools/proxy/dinput8.def
    tools/proxy/dinput8.rc
)
set_target_properties(dinput8_proxy PROPERTIES
    PREFIX ""
    OUTPUT_NAME "dinput8"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/.."
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/.."
)
target_compile_definitions(dinput8_proxy PRIVATE ${COMMON_COMPILE_DEFS})
target_compile_options(dinput8_proxy PRIVATE ${COMMON_COMPILE_OPTS})
if(MINGW OR CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_link_options(dinput8_proxy PRIVATE -static-libgcc -static-libstdc++ -Wl,--kill-at -s)
else()
    target_link_options(dinput8_proxy PRIVATE /DEBUG:NONE)
endif()
target_link_libraries(dinput8_proxy PRIVATE kernel32)

# 4. 32-bit Demo Plugin Loader (bf2142_injector.exe)
add_executable(bf2142_injector
    tools/injector/main.cpp
)
set_target_properties(bf2142_injector PROPERTIES
    OUTPUT_NAME "bf2142_injector"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/.."
)
target_compile_definitions(bf2142_injector PRIVATE ${COMMON_COMPILE_DEFS})
target_compile_options(bf2142_injector PRIVATE ${COMMON_COMPILE_OPTS})
target_link_options(bf2142_injector PRIVATE -static-libgcc -static-libstdc++)
target_link_libraries(bf2142_injector PRIVATE kernel32 user32 advapi32)

# 5. Standalone C++ Unit Tests (CTest — no BF2142.exe or DX9 required)
include(CTest)
if(BUILD_TESTING)
    add_executable(test_math3d
        tests/test_math3d.cpp
        core/math3d.cpp
    )
    target_include_directories(test_math3d PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/core"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests"
    )
    target_compile_definitions(test_math3d PRIVATE ${COMMON_COMPILE_DEFS})
    target_compile_options(test_math3d PRIVATE ${COMMON_COMPILE_OPTS})
    target_link_options(test_math3d PRIVATE ${COMMON_LINK_OPTS})
    add_test(NAME math3d_tests COMMAND test_math3d)

    add_executable(test_aim_analyzer
        tests/test_aim_analyzer.cpp
        core/math3d.cpp
        core/safe_mem.cpp
        core/raycast.cpp
        analyzer/aim_analyzer.cpp
    )
    target_include_directories(test_aim_analyzer PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/core"
        "${CMAKE_CURRENT_SOURCE_DIR}/analyzer"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests"
    )
    target_compile_definitions(test_aim_analyzer PRIVATE ${COMMON_COMPILE_DEFS})
    target_compile_options(test_aim_analyzer PRIVATE ${COMMON_COMPILE_OPTS})
    target_link_options(test_aim_analyzer PRIVATE ${COMMON_LINK_OPTS})
    target_link_libraries(test_aim_analyzer PRIVATE kernel32)
    add_test(NAME aim_analyzer_tests COMMAND test_aim_analyzer)

    add_executable(test_match_exporter
        tests/test_match_exporter.cpp
        core/math3d.cpp
        core/safe_mem.cpp
        core/raycast.cpp
        analyzer/aim_analyzer.cpp
        analyzer/match_exporter.cpp
    )
    target_include_directories(test_match_exporter PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/core"
        "${CMAKE_CURRENT_SOURCE_DIR}/analyzer"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests"
    )
    target_compile_definitions(test_match_exporter PRIVATE ${COMMON_COMPILE_DEFS})
    target_compile_options(test_match_exporter PRIVATE ${COMMON_COMPILE_OPTS})
    target_link_options(test_match_exporter PRIVATE ${COMMON_LINK_OPTS})
    target_link_libraries(test_match_exporter PRIVATE kernel32)
    add_test(NAME match_exporter_tests COMMAND test_match_exporter)

    add_executable(test_match_exporter_demo_only
        tests/test_match_exporter.cpp
        core/math3d.cpp
        core/safe_mem.cpp
        core/raycast.cpp
        analyzer/aim_analyzer.cpp
        analyzer/match_exporter.cpp
    )
    target_include_directories(test_match_exporter_demo_only PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/core"
        "${CMAKE_CURRENT_SOURCE_DIR}/analyzer"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests"
    )
    target_compile_definitions(test_match_exporter_demo_only PRIVATE ${COMMON_COMPILE_DEFS} DEMO_ONLY_BUILD)
    target_compile_options(test_match_exporter_demo_only PRIVATE ${COMMON_COMPILE_OPTS})
    target_link_options(test_match_exporter_demo_only PRIVATE ${COMMON_LINK_OPTS})
    target_link_libraries(test_match_exporter_demo_only PRIVATE kernel32)
    add_test(NAME match_exporter_demo_only_tests COMMAND test_match_exporter_demo_only)
endif()
