cmake_minimum_required(VERSION 3.16)
project(libcdbc VERSION 1.0.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(CDBC_BUILD_TESTS "Build tests" ON)
option(CDBC_BUILD_CLI   "Build cdbc-compile CLI tool" ON)

# Core library
add_library(cdbc STATIC
    src/cdbc_allocator.c
    src/cdbc_bit_extractor.c
    src/cdbc_binary.c
    src/cdbc_decoder.c
    src/cdbc_compiler.c
    src/cdbc_dbc_parser.c
    src/cdbc_adapter.c
    src/cdbc_sha256.c
    src/cdbc_json.c
    src/cdbc_data.c
)
target_include_directories(cdbc PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_include_directories(cdbc PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)


# Shared library
add_library(cdbc_shared SHARED $<TARGET_OBJECTS:cdbc>)
set_target_properties(cdbc_shared PROPERTIES OUTPUT_NAME cdbc)
set_target_properties(cdbc PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_custom_command(TARGET cdbc_shared POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:cdbc_shared>
            ${CMAKE_SOURCE_DIR}/bindings/python/$<TARGET_FILE_NAME:cdbc_shared>
    COMMENT "Copying shared lib to bindings/python/"
)

if(CDBC_BUILD_CLI)
    add_subdirectory(tools/cdbc-compile)
    add_executable(check-frame examples/check_frame.c)
    target_link_libraries(check-frame PRIVATE cdbc)
endif()

if(CDBC_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
