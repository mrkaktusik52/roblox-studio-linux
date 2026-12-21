cmake_minimum_required(VERSION 3.22)
project(StudioForLinux VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build configuration" FORCE)
endif()
find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets Network Svg OpenGL OpenGLWidgets)
find_program(CARGO cargo REQUIRED)
include(GNUInstallDirs)
include(CTest)

if(CMAKE_BUILD_TYPE STREQUAL Debug)
    set(RSL_PROFILE debug)
else()
    set(RSL_PROFILE release)
    set(RSL_PROFILE_FLAG --release)
endif()
set(BIN_DIR "${CMAKE_CURRENT_BINARY_DIR}/bin")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${BIN_DIR}")
file(GLOB_RECURSE RUST_SOURCES CONFIGURE_DEPENDS engine/src/*.rs engine/src/*.luau)
set(RUST_BINS "${BIN_DIR}/rsl-engine" "${BIN_DIR}/rsl-mcp")
add_custom_command(OUTPUT ${RUST_BINS}
    COMMAND ${CMAKE_COMMAND} -E make_directory "${BIN_DIR}"
    COMMAND ${CARGO} build --locked ${RSL_PROFILE_FLAG} --bins --target-dir "${CMAKE_SOURCE_DIR}/target"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/target/${RSL_PROFILE}/rsl-engine"
        "${CMAKE_SOURCE_DIR}/target/${RSL_PROFILE}/rsl-mcp" "${BIN_DIR}"
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    DEPENDS Cargo.toml engine/Cargo.toml Cargo.lock ${RUST_SOURCES}
    VERBATIM)
add_custom_target(rsl-tools ALL DEPENDS ${RUST_BINS})

add_library(studio STATIC
    app/session.cpp app/controls.cpp app/scripteditor.cpp app/inspector.cpp app/explorer.cpp
    app/common.cpp app/geometry.cpp app/renderer.cpp app/viewport.cpp
)
target_include_directories(studio PUBLIC app)
target_link_libraries(studio PUBLIC Qt6::Widgets Qt6::Svg Qt6::OpenGL Qt6::OpenGLWidgets Qt6::Network)
target_compile_options(studio PRIVATE -Wall -Wextra -Wpedantic)
target_compile_definitions(studio PUBLIC RSL_VERSION="${PROJECT_VERSION}")
install(PROGRAMS ${RUST_BINS} DESTINATION ${CMAKE_INSTALL_BINDIR})
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_executable(viewport-tests tests/viewport.cpp app/resources.qrc)
    target_link_libraries(viewport-tests PRIVATE studio Qt6::Test)
    add_dependencies(viewport-tests rsl-tools)
    add_test(NAME viewport COMMAND viewport-tests)
    add_test(NAME engine COMMAND ${CARGO} test --locked WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
endif()
