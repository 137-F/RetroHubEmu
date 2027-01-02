cmake_minimum_required(VERSION 3.16)
project(RetroHubEmu VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 99)

find_package(SDL2 REQUIRED)
find_package(OpenGL REQUIRED)
find_package(CURL REQUIRED)
find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)

# --- rcheevos (Official RetroAchievements C library) ---
set(RC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/rcheevos")
file(GLOB RC_SOURCES
    "${RC_DIR}/src/api/*.c"
    "${RC_DIR}/src/client/*.c"
    "${RC_DIR}/src/hash/*.c"
    "${RC_DIR}/src/runtime/*.c"
    "${RC_DIR}/src/util/*.c"
)

add_library(rcheevos STATIC ${RC_SOURCES})
target_include_directories(rcheevos PUBLIC "${RC_DIR}/include")
target_compile_definitions(rcheevos PUBLIC RC_CLIENT_SUPPORTS_HASH PRIVATE _LARGEFILE64_SOURCE _FILE_OFFSET_BITS=64)
if(UNIX)
    target_compile_options(rcheevos PRIVATE -w)
endif()

# --- Dear ImGui ---
set(IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")
add_library(imgui STATIC
    "${IMGUI_DIR}/imgui.cpp"
    "${IMGUI_DIR}/imgui_draw.cpp"
    "${IMGUI_DIR}/imgui_tables.cpp"
    "${IMGUI_DIR}/imgui_widgets.cpp"
    "${IMGUI_DIR}/backends/imgui_impl_sdl2.cpp"
    "${IMGUI_DIR}/backends/imgui_impl_opengl2.cpp"
)
target_include_directories(imgui PUBLIC
    "${IMGUI_DIR}"
    "${IMGUI_DIR}/backends"
    ${SDL2_INCLUDE_DIRS}
)
if(TARGET SDL2::SDL2)
    set(RETROHUB_SDL2_LIBS SDL2::SDL2)
    if(TARGET SDL2::SDL2main)
        list(APPEND RETROHUB_SDL2_LIBS SDL2::SDL2main)
    endif()
else()
    set(RETROHUB_SDL2_LIBS ${SDL2_LIBRARIES})
endif()

target_link_libraries(imgui PUBLIC ${RETROHUB_SDL2_LIBS} OpenGL::GL)

# --- RetroHubEmu ---
add_executable(RetroHubEmu
    src/main.cpp
    src/systems.cpp
    src/config.cpp
    src/input_config.cpp
    src/libretro_host.cpp
    src/ra_client.cpp
    src/core_downloader.cpp
    src/external_launcher.cpp
    src/game_stats.cpp
    src/ui_theme.cpp
    src/app_layouts.cpp
    src/app.cpp
)

if(WIN32)
    target_sources(RetroHubEmu PRIVATE assets/icon/retrohubemu.rc)
endif()

target_include_directories(RetroHubEmu PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party"
    ${SDL2_INCLUDE_DIRS}
    ${CURL_INCLUDE_DIRS}
)

target_link_libraries(RetroHubEmu PRIVATE
    rcheevos
    imgui
    ${RETROHUB_SDL2_LIBS}
    OpenGL::GL
    CURL::libcurl
    ZLIB::ZLIB
    Threads::Threads
    ${CMAKE_DL_LIBS}
)

if(UNIX)
    target_compile_options(RetroHubEmu PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_custom_command(TARGET RetroHubEmu POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets"
        "$<TARGET_FILE_DIR:RetroHubEmu>/assets"
    COMMENT "Copying RetroHubEmu assets (fonts, icon)"
)
