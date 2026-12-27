cmake_minimum_required(VERSION 3.21)

if(APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING "Minimum macOS deployment version")
endif()

project(ParticleSim VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(BUILD_SHARED_LIBS "Build shared libraries" OFF)
option(PARTICLESIM_USE_SYSTEM_DEPS "Prefer system-installed SDL3 and spdlog before FetchContent" OFF)
option(PARTICLESIM_BUILD_TESTS "Build the headless simulation test suite (CTest)" ON)
option(PARTICLESIM_BUILD_APP "Build the desktop / web application (OFF builds only the headless core and tests)" ON)

# -----------------------------------------------------------------------------
# Headless simulation core (no SDL / Vulkan / spdlog dependency)
# -----------------------------------------------------------------------------
add_library(particlesim_core STATIC src/ParticleSim.cpp src/Hud.cpp src/Export.cpp)
target_include_directories(particlesim_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
# Keep symbols in Debug without leaving the simulation hot loop unoptimized.
target_compile_options(particlesim_core PRIVATE
    $<$<AND:$<CONFIG:Debug>,$<CXX_COMPILER_ID:Clang,AppleClang,GNU>>:-O2>
    $<$<AND:$<CONFIG:Debug>,$<CXX_COMPILER_ID:MSVC>>:/O2>
)

if(PARTICLESIM_BUILD_TESTS AND NOT EMSCRIPTEN)
    enable_testing()
    add_executable(particlesim_tests tests/test_particlesim.cpp)
    target_link_libraries(particlesim_tests PRIVATE particlesim_core)
    target_compile_options(particlesim_tests PRIVATE
        $<$<AND:$<CONFIG:Debug>,$<CXX_COMPILER_ID:Clang,AppleClang,GNU>>:-O2>
        $<$<AND:$<CONFIG:Debug>,$<CXX_COMPILER_ID:MSVC>>:/O2>
    )
    add_test(NAME particlesim_tests COMMAND particlesim_tests)
endif()

if(APPLE)
    add_compile_definitions(_DARWIN_C_SOURCE _LIBCPP_DISABLE_AVAILABILITY)
    add_compile_options($<$<CXX_COMPILER_ID:Clang,AppleClang>:-fno-autolink>)
    set(CMAKE_MACOSX_RPATH ON)
endif()

if(NOT PARTICLESIM_BUILD_APP)
    message(STATUS "PARTICLESIM_BUILD_APP=OFF: skipping SDL/spdlog FetchContent and Vulkan discovery")
    return()
endif()

# -----------------------------------------------------------------------------
# Third-party dependencies (SDL3 + spdlog)
# -----------------------------------------------------------------------------
include(FetchContent)

if(EXISTS "${CMAKE_BINARY_DIR}/_deps/spdlog-src/CMakeLists.txt" AND
   EXISTS "${CMAKE_BINARY_DIR}/_deps/sdl-src/CMakeLists.txt")
    set(FETCHCONTENT_UPDATES_DISCONNECTED ON CACHE BOOL "Skip GitHub update checks when _deps sources exist")
endif()

set(SPDLOG_BUILD_SHARED OFF CACHE BOOL "Build spdlog as static library" FORCE)
set(SDL_STATIC ON CACHE BOOL "Build SDL3 static library" FORCE)
set(SDL_SHARED OFF CACHE BOOL "Disable SDL3 shared library" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "Disable SDL3 test library" FORCE)

if(EMSCRIPTEN)
    set(SDL_VULKAN OFF)
    set(SDL_GPU OFF)
endif()

if(PARTICLESIM_USE_SYSTEM_DEPS)
    find_package(spdlog CONFIG QUIET)
    find_package(SDL3 CONFIG QUIET)
endif()

if(NOT spdlog_FOUND)
    message(STATUS "Fetching spdlog (v1.15.3)")
    FetchContent_Declare(
        spdlog
        GIT_REPOSITORY https://github.com/gabime/spdlog.git
        GIT_TAG v1.15.3
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(spdlog)
endif()

if(NOT SDL3_FOUND)
    message(STATUS "Fetching SDL3 (release-3.2.14)")
    FetchContent_Declare(
        sdl
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG release-3.2.14
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(sdl)
endif()

if(TARGET SDL3::SDL3-static)
    set(PARTICLESIM_SDL_TARGET SDL3::SDL3-static)
else()
    set(PARTICLESIM_SDL_TARGET SDL3::SDL3)
endif()

add_executable(${PROJECT_NAME} src/main.cpp)
target_link_libraries(${PROJECT_NAME} PRIVATE particlesim_core ${PARTICLESIM_SDL_TARGET} spdlog::spdlog)

# Keep symbols in Debug without leaving the simulation hot loop unoptimized.
target_compile_options(${PROJECT_NAME} PRIVATE
    $<$<AND:$<CONFIG:Debug>,$<CXX_COMPILER_ID:Clang,AppleClang,GNU>>:-O2>
    $<$<AND:$<CONFIG:Debug>,$<CXX_COMPILER_ID:MSVC>>:/O2>
)

if(EMSCRIPTEN)
    set(web_shell "${CMAKE_CURRENT_SOURCE_DIR}/web/shell.html")
    target_sources(${PROJECT_NAME} PRIVATE src/render/web_render.cpp)
    set_target_properties(${PROJECT_NAME} PROPERTIES SUFFIX ".html" LINK_DEPENDS "${web_shell}")
    target_compile_options(${PROJECT_NAME} PRIVATE -fexceptions)
    target_link_options(${PROJECT_NAME} PRIVATE
        -fexceptions
        -sMIN_WEBGL_VERSION=2
        -sMAX_WEBGL_VERSION=2
        -sALLOW_MEMORY_GROWTH=1
        -sFORCE_FILESYSTEM=1
        -sENVIRONMENT=web
        -sEXIT_RUNTIME=1
        -lidbfs.js
        "SHELL:--shell-file \"${web_shell}\""
    )
    return()
endif()

# -----------------------------------------------------------------------------
# Vulkan SDK & Shader Compiler discovery (macOS / Linux / Windows)
# -----------------------------------------------------------------------------
set(VULKAN_HINT_ROOTS "")

if(DEFINED ENV{VULKAN_SDK} AND EXISTS "$ENV{VULKAN_SDK}")
    list(APPEND VULKAN_HINT_ROOTS "$ENV{VULKAN_SDK}")
    if(EXISTS "$ENV{VULKAN_SDK}/macOS")
        list(APPEND VULKAN_HINT_ROOTS "$ENV{VULKAN_SDK}/macOS")
    endif()
endif()

if(APPLE)
    file(GLOB _mac_vulkan_sdks LIST_DIRECTORIES true "$ENV{HOME}/VulkanSDK/*/macOS")
    if(_mac_vulkan_sdks)
        list(SORT _mac_vulkan_sdks COMPARE NATURAL ORDER DESCENDING)
        list(APPEND VULKAN_HINT_ROOTS ${_mac_vulkan_sdks})
    endif()
    foreach(_brew_prefix "/opt/homebrew" "/usr/local")
        if(IS_DIRECTORY "${_brew_prefix}")
            list(APPEND VULKAN_HINT_ROOTS "${_brew_prefix}")
        endif()
    endforeach()
endif()

list(REMOVE_DUPLICATES VULKAN_HINT_ROOTS)
foreach(_hint IN LISTS VULKAN_HINT_ROOTS)
    list(APPEND CMAKE_PREFIX_PATH "${_hint}")
endforeach()

find_package(Vulkan QUIET)
if(NOT Vulkan_FOUND)
    message(FATAL_ERROR
        "Vulkan SDK / loader was not found.\n"
        "  - macOS (Homebrew): brew install vulkan-headers vulkan-loader molten-vk glslang\n"
        "  - macOS / Windows (LunarG SDK): https://vulkan.lunarg.com/sdk/home (or set VULKAN_SDK)\n"
        "  - Ubuntu / Debian: sudo apt install libvulkan-dev glslang-tools\n"
        "  - Arch Linux: sudo pacman -S vulkan-icd-loader vulkan-headers glslang"
    )
endif()

message(STATUS "Vulkan include dirs: ${Vulkan_INCLUDE_DIRS}")
message(STATUS "Vulkan library: ${Vulkan_LIBRARIES}")

find_program(GLSLANG_VALIDATOR
    NAMES glslangValidator
    HINTS ${VULKAN_HINT_ROOTS}
    PATH_SUFFIXES bin macOS/bin Bin
)
if(NOT GLSLANG_VALIDATOR)
    find_program(GLSLC_EXECUTABLE
        NAMES glslc
        HINTS ${VULKAN_HINT_ROOTS}
        PATH_SUFFIXES bin macOS/bin Bin
    )
endif()
if(NOT GLSLANG_VALIDATOR AND NOT GLSLC_EXECUTABLE)
    message(FATAL_ERROR
        "Neither glslangValidator nor glslc was found to compile GLSL shaders.\n"
        "Install glslang / shaderc or ensure your Vulkan SDK 'bin' directory is in PATH."
    )
endif()

# -----------------------------------------------------------------------------
# Shader compilation (GLSL -> SPIR-V)
# -----------------------------------------------------------------------------
set(SHADER_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders")
set(SHADER_BINARY_DIR "${CMAKE_BINARY_DIR}/shaders")
set(SHADER_NAMES main.vert main.frag bright.frag blur.frag)
set(SHADER_SPV_FILES "")

foreach(_shader IN LISTS SHADER_NAMES)
    set(_src "${SHADER_SOURCE_DIR}/${_shader}")
    set(_spv "${SHADER_BINARY_DIR}/${_shader}.spv")
    if(GLSLANG_VALIDATOR)
        set(_compile_cmd ${GLSLANG_VALIDATOR} -V --target-env vulkan1.2 "${_src}" -o "${_spv}")
    else()
        set(_compile_cmd ${GLSLC_EXECUTABLE} --target-env=vulkan1.2 "${_src}" -o "${_spv}")
    endif()
    add_custom_command(
        OUTPUT "${_spv}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${SHADER_BINARY_DIR}"
        COMMAND ${_compile_cmd}
        DEPENDS "${_src}"
        COMMENT "Compiling shader ${_shader}"
        VERBATIM
    )
    list(APPEND SHADER_SPV_FILES "${_spv}")
endforeach()

add_custom_target(ParticleSimShaders DEPENDS ${SHADER_SPV_FILES})

file(TO_CMAKE_PATH "${SHADER_BINARY_DIR}/main.vert.spv" PARTICLE_VERT_SPV_POSIX)
file(TO_CMAKE_PATH "${SHADER_BINARY_DIR}/main.frag.spv" PARTICLE_FRAG_SPV_POSIX)
file(TO_CMAKE_PATH "${SHADER_BINARY_DIR}/bright.frag.spv" PARTICLE_BRIGHT_SPV_POSIX)
file(TO_CMAKE_PATH "${SHADER_BINARY_DIR}/blur.frag.spv" PARTICLE_BLUR_SPV_POSIX)

file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/generated")
file(WRITE "${CMAKE_BINARY_DIR}/generated/shader_path.h"
    "#pragma once\n"
    "#define PARTICLESIM_VERT_SPV \"${PARTICLE_VERT_SPV_POSIX}\"\n"
    "#define PARTICLESIM_FRAG_SPV \"${PARTICLE_FRAG_SPV_POSIX}\"\n"
    "#define PARTICLESIM_BRIGHT_SPV \"${PARTICLE_BRIGHT_SPV_POSIX}\"\n"
    "#define PARTICLESIM_BLUR_SPV \"${PARTICLE_BLUR_SPV_POSIX}\"\n"
)

# -----------------------------------------------------------------------------
# Application target
# -----------------------------------------------------------------------------
file(GLOB_RECURSE PROJECT_RENDER_SOURCE_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/render/*.cpp")
list(FILTER PROJECT_RENDER_SOURCE_FILES EXCLUDE REGEX "/web_render\\.cpp$")

target_sources(${PROJECT_NAME} PRIVATE ${PROJECT_RENDER_SOURCE_FILES})
add_dependencies(${PROJECT_NAME} ParticleSimShaders)

target_include_directories(${PROJECT_NAME} BEFORE PRIVATE
    ${Vulkan_INCLUDE_DIRS}
)
target_include_directories(${PROJECT_NAME} PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/render"
    "${CMAKE_BINARY_DIR}/generated"
)

target_link_libraries(${PROJECT_NAME} PRIVATE Vulkan::Vulkan)

if(APPLE)
    set(_mac_rpaths "")
    foreach(_hint IN LISTS VULKAN_HINT_ROOTS)
        if(IS_DIRECTORY "${_hint}/lib")
            list(APPEND _mac_rpaths "${_hint}/lib")
        endif()
        if(IS_DIRECTORY "${_hint}/Frameworks")
            list(APPEND _mac_rpaths "${_hint}/Frameworks")
        endif()
    endforeach()
    if(_mac_rpaths)
        set_property(TARGET ${PROJECT_NAME} APPEND PROPERTY BUILD_RPATH ${_mac_rpaths})
    endif()
    target_link_libraries(${PROJECT_NAME} PRIVATE
        "-framework Metal"
        "-framework MetalKit"
        "-framework QuartzCore"
        "-framework Cocoa"
    )
elseif(WIN32)
    target_link_libraries(${PROJECT_NAME} PRIVATE user32 shell32 dxguid)
    set_target_properties(${PROJECT_NAME} PROPERTIES
        WIN32_EXECUTABLE $<NOT:$<CONFIG:Debug>>
    )
endif()

if(CMAKE_CONFIGURATION_TYPES)
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${PROJECT_NAME}>/shaders"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${SHADER_SPV_FILES} "$<TARGET_FILE_DIR:${PROJECT_NAME}>/shaders"
        COMMENT "Copying SPIR-V shaders next to executable"
        VERBATIM
    )
endif()

target_compile_definitions(${PROJECT_NAME} PRIVATE
    PROJECT_NAME="${PROJECT_NAME}"
    PROJECT_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
    PROJECT_VERSION_MINOR=${PROJECT_VERSION_MINOR}
    PROJECT_VERSION_PATCH=${PROJECT_VERSION_PATCH}
    PROJECT_VK_VERSION_MAJOR=1
    PROJECT_VK_VERSION_MINOR=2
    PROJECT_VK_VERSION_PATCH=0
    $<$<CONFIG:Debug>:DEBUG_BUILD>
    $<$<NOT:$<CONFIG:Debug>>:RELEASE_BUILD>
    $<$<BOOL:${WIN32}>:OS_WINDOWS>
    $<$<BOOL:${APPLE}>:OS_MACOS>
    $<$<AND:$<BOOL:${UNIX}>,$<NOT:$<BOOL:${APPLE}>>>:OS_LINUX>
)
