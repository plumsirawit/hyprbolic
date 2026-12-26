cmake_minimum_required(VERSION 3.27)

project(hyprbolic
    DESCRIPTION "hyprbolic plugin for Hyprland"
    VERSION 0.1
)

set(CMAKE_CXX_STANDARD 23)

file(GLOB SRC "*.cpp")

add_library(hyprbolic SHARED ${SRC})
set_target_properties(hyprbolic PROPERTIES PREFIX "")

find_package(PkgConfig REQUIRED)
pkg_check_modules(deps REQUIRED IMPORTED_TARGET
    hyprland
    libdrm
    libinput
    libudev
    lua
    pangocairo
    pixman-1
    wayland-server
    xkbcommon
)
target_compile_options(hyprbolic PRIVATE -Wno-narrowing)
target_include_directories(hyprbolic PRIVATE ${deps_INCLUDE_DIRS})

install(TARGETS hyprbolic)
