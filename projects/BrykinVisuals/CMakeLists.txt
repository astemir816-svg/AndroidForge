cmake_minimum_required(VERSION 3.22)
project(BrykinVisuals LANGUAGES CXX)

if(NOT ANDROID)
    message(FATAL_ERROR "BrykinVisuals must be built with the Android NDK toolchain.")
endif()

include(FetchContent)
FetchContent_Declare(
    preloader
    GIT_REPOSITORY https://github.com/LiteLDev/preloader-android.git
    GIT_TAG cc08b40a31471d3e2dedb267f5f17b28da2b0604
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(preloader)

add_library(BrykinVisuals SHARED
    src/main.cpp
    src/features/time_changer.cpp
    src/features/block_outline.cpp
    src/features/player_outline.cpp
    src/features/particles.cpp
    src/features/apple_colors.cpp
)
target_compile_features(BrykinVisuals PRIVATE cxx_std_20)
target_compile_options(BrykinVisuals PRIVATE
    -O2
    -fPIC
    -ffunction-sections
    -fdata-sections
    -Wall
    -Wextra
)
target_link_options(BrykinVisuals PRIVATE
    -Wl,--gc-sections
    -Wl,--hash-style=gnu
    -Wl,-z,max-page-size=16384
    -Wl,-soname,libBrykinVisuals.so
)
target_link_libraries(BrykinVisuals PRIVATE preloader log dl)

find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_custom_command(TARGET BrykinVisuals POST_BUILD
    COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/scripts/package_levipack.py
        --library $<TARGET_FILE:BrykinVisuals>
        --manifest ${CMAKE_CURRENT_SOURCE_DIR}/manifest.json
        --output ${CMAKE_CURRENT_BINARY_DIR}/BrykinVisuals.levipack
    VERBATIM
)
