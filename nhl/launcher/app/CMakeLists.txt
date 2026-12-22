# Launcher: the new launcher (SDL3 instead of Win32 and Direct3D 11, so it can follow the
# game to Linux). It replaces ../main.cpp and ../ui.cpp page by page and shares the
# installer core in the folder above. Everything that belongs to one system is in plat_*.cpp.
# Build: tools\devenv.cmd cmake -S nhl\launcher\app -B nhl\build_app -G Ninja
#          -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl -DCMAKE_BUILD_TYPE=Release
#        tools\devenv.cmd cmake --build nhl\build_app
cmake_minimum_required(VERSION 3.24)
project(Launcher C CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")   # static CRT: one exe, no redist

# SDL3 from its release archive: the copy in toolchain\ when there is one, else from GitHub.
set(SDL_ZIP ${CMAKE_CURRENT_SOURCE_DIR}/../../../toolchain/SDL3-3.4.20.zip)
if(NOT EXISTS ${SDL_ZIP})
    set(SDL_ZIP https://github.com/libsdl-org/SDL/releases/download/release-3.4.20/SDL3-3.4.20.zip)
endif()
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
foreach(part AUDIO CAMERA GPU HAPTIC SENSOR POWER)
    set(SDL_${part} OFF CACHE BOOL "" FORCE)
endforeach()
include(FetchContent)
FetchContent_Declare(SDL3 URL ${SDL_ZIP} DOWNLOAD_EXTRACT_TIMESTAMP ON
    URL_HASH SHA256=9850235fa6c9e99631dbe6f30dd620e4fba2e9c879b551a8c479e505e9e3f617)
FetchContent_MakeAvailable(SDL3)

# The version is the one at the top of whats_new.txt, also in the file's properties.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS whats_new.txt)
file(STRINGS whats_new.txt NEWS LIMIT_COUNT 1)
if(NOT NEWS MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+) ")
    message(FATAL_ERROR "whats_new.txt does not start with a version")
endif()
set(APP_VERSION ${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.${CMAKE_MATCH_3})
set(APP_VERSION_NUM ${CMAKE_MATCH_1},${CMAKE_MATCH_2},${CMAKE_MATCH_3},0)
configure_file(version.h.in version.h)

set(UP ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(IMGUI ${UP}/third_party/imgui)
add_library(launcher_parts STATIC
    child.cpp graphics.cpp home.cpp look.cpp mods.cpp music.cpp package.cpp pages.cpp plat_win.cpp settings.cpp
    ${UP}/installer.cpp ${UP}/stock_roster.cpp ${UP}/mod_import.cpp ${UP}/iso9660.cpp ${UP}/pkg.cpp
    ${UP}/self_decrypt.cpp ${UP}/trax.cpp ${UP}/audio_pack.cpp ${UP}/bug_report.cpp ${UP}/third_party/miniz/miniz.c
    ${IMGUI}/imgui.cpp ${IMGUI}/imgui_draw.cpp ${IMGUI}/imgui_tables.cpp ${IMGUI}/imgui_widgets.cpp
    ${IMGUI}/backends/imgui_impl_sdl3.cpp ${IMGUI}/backends/imgui_impl_sdlrenderer3.cpp
)
target_include_directories(launcher_parts PUBLIC ${CMAKE_CURRENT_BINARY_DIR} ${IMGUI} ${UP}/third_party/miniz ${UP})
target_compile_definitions(launcher_parts PUBLIC UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN IMGUI_DEFINE_MATH_OPERATORS)
target_link_libraries(launcher_parts PUBLIC SDL3::SDL3-static bcrypt ole32 oleaut32 shell32 winhttp uuid advapi32 dwmapi dxgi windowscodecs)

add_executable(Launcher WIN32 main.cpp app.rc)
target_link_libraries(Launcher PRIVATE launcher_parts)

# For tools/build_launcher.py: the decrypted EBOOT out of the update.
add_executable(eboot eboot.cpp)
target_link_libraries(eboot PRIVATE launcher_parts)

# The same program driven by a script (keys, pictures of the window), see test_script in main.cpp.
add_executable(launcher_test WIN32 main.cpp app.rc)
target_compile_definitions(launcher_test PRIVATE LAUNCHER_TEST)
target_link_libraries(launcher_test PRIVATE launcher_parts)
