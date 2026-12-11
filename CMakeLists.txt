cmake_minimum_required(VERSION 3.20)

project(Culvert VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(CULVERT_BUILD_TESTS "Build unit/integration test targets" OFF)
set(CULVERT_MODE "FULL" CACHE STRING "Build mode: FULL, CLIENT, SERVER")
string(TOUPPER "${CULVERT_MODE}" CULVERT_MODE)

if(NOT CULVERT_MODE MATCHES "^(FULL|CLIENT|SERVER)$")
    message(FATAL_ERROR "CULVERT_MODE must be FULL, CLIENT, or SERVER")
endif()

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/iniparser/src/iniparser.c")
    message(FATAL_ERROR
        "3rdparty/iniparser is missing. Run: git submodule update --init --recursive")
endif()

# iniparser v4.3.2 expects a generated version.h.
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated/iniparser")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/iniparser/cmake/version.h.in"
     CULVERT_INIPARSER_VERSION_H)
string(REPLACE "@PROJECT_VERSION_MAJOR@" "4"
       CULVERT_INIPARSER_VERSION_H "${CULVERT_INIPARSER_VERSION_H}")
string(REPLACE "@PROJECT_VERSION_MINOR@" "3"
       CULVERT_INIPARSER_VERSION_H "${CULVERT_INIPARSER_VERSION_H}")
string(REPLACE "@PROJECT_VERSION_PATCH@" "2"
       CULVERT_INIPARSER_VERSION_H "${CULVERT_INIPARSER_VERSION_H}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/iniparser/version.h"
     "${CULVERT_INIPARSER_VERSION_H}")

if(NOT WIN32)
    add_compile_definitions(_POSIX_C_SOURCE=200809L)
endif()

set(CULVERT_WARNINGS)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    set(CULVERT_WARNINGS -Wall -Wextra)
endif()

if(WIN32)
    set(CULVERT_PLATFORM_SRC src/platform/platform_win32.c)
else()
    set(CULVERT_PLATFORM_SRC src/platform/platform_posix.c)
endif()

add_library(culvert_platform STATIC ${CULVERT_PLATFORM_SRC})
target_include_directories(culvert_platform PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_compile_options(culvert_platform PRIVATE ${CULVERT_WARNINGS})
if(WIN32)
    target_link_libraries(culvert_platform PUBLIC ws2_32 bcrypt)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(culvert_platform PUBLIC Threads::Threads)
endif()

add_library(culvert_log STATIC src/log/log.c)
target_include_directories(culvert_log PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(culvert_log PUBLIC culvert_platform)
target_compile_options(culvert_log PRIVATE ${CULVERT_WARNINGS})

add_library(culvert_common STATIC
    src/common/status.c
    src/common/config.c
    src/common/buf.c
    src/core/proto.c
    3rdparty/iniparser/src/iniparser.c
    3rdparty/iniparser/src/dictionary.c
)
target_include_directories(culvert_common PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/iniparser/src
)
target_include_directories(culvert_common PRIVATE
    ${CMAKE_CURRENT_BINARY_DIR}/generated/iniparser
)
target_link_libraries(culvert_common PUBLIC culvert_platform)
target_compile_options(culvert_common PRIVATE ${CULVERT_WARNINGS})

add_library(culvert_core STATIC
    src/core/core.c
    src/core/session.c
)
target_include_directories(culvert_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_link_libraries(culvert_core PUBLIC culvert_common culvert_log)
target_compile_options(culvert_core PRIVATE ${CULVERT_WARNINGS})

set(CULVERT_LIBS culvert_platform culvert_log culvert_common culvert_core)
set(CULVERT_DEFINITIONS)

if(CULVERT_MODE STREQUAL "FULL" OR CULVERT_MODE STREQUAL "CLIENT")
    add_library(culvert_client STATIC src/client/client.c)
    target_include_directories(culvert_client PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    target_link_libraries(culvert_client PUBLIC culvert_core)
    target_compile_options(culvert_client PRIVATE ${CULVERT_WARNINGS})
    list(APPEND CULVERT_LIBS culvert_client)
    list(APPEND CULVERT_DEFINITIONS CULVERT_WITH_CLIENT=1)
endif()

if(CULVERT_MODE STREQUAL "FULL" OR CULVERT_MODE STREQUAL "SERVER")
    add_library(culvert_server STATIC src/server/server.c)
    target_include_directories(culvert_server PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    target_link_libraries(culvert_server PUBLIC culvert_core)
    target_compile_options(culvert_server PRIVATE ${CULVERT_WARNINGS})
    list(APPEND CULVERT_LIBS culvert_server)
    list(APPEND CULVERT_DEFINITIONS CULVERT_WITH_SERVER=1)
endif()

add_executable(culvert src/cli/main.c)
target_link_libraries(culvert PRIVATE ${CULVERT_LIBS})
target_compile_definitions(culvert PRIVATE
    ${CULVERT_DEFINITIONS}
    CULVERT_VERSION="${PROJECT_VERSION}"
)
target_compile_options(culvert PRIVATE ${CULVERT_WARNINGS})

install(TARGETS culvert RUNTIME DESTINATION bin)
install(FILES
    configs/server.ini.example
    configs/client.ini.example
    configs/server.pass.example
    DESTINATION etc/culvert
)
install(FILES LICENSE DESTINATION share/doc/culvert)
install(FILES README.md DESTINATION share/doc/culvert)
install(FILES README.zh-CN.md DESTINATION share/doc/culvert)
install(FILES 3rdparty/iniparser/LICENSE
        DESTINATION share/doc/culvert
        RENAME LICENSE.iniparser)

option(CULVERT_BUILD_EXAMPLES "Build client library examples" OFF)
if(CULVERT_BUILD_EXAMPLES AND TARGET culvert_client)
    add_executable(culvert_api_client examples/api_client.c)
    target_link_libraries(culvert_api_client PRIVATE culvert_client)
    target_compile_options(culvert_api_client PRIVATE ${CULVERT_WARNINGS})
endif()

option(CULVERT_BUILD_TESTS "Build/register early integration tests" OFF)
if(CULVERT_BUILD_TESTS)
    include(CTest)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    set(CULVERT_EARLY_CASES t1 t2 t3 t4 t5 t6 t7 t8)
    foreach(case IN LISTS CULVERT_EARLY_CASES)
        add_test(NAME early_${case}
            COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_CURRENT_SOURCE_DIR}/tests/early/run_early.py
                    --case ${case}
                    --binary $<TARGET_FILE:culvert>
                    --build-dir ${CMAKE_BINARY_DIR})
        set_tests_properties(early_${case} PROPERTIES
            LABELS "early"
            TIMEOUT 240
            ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1"
        )
    endforeach()
    if(WIN32)
        set_tests_properties(early_t6 PROPERTIES LABELS "early;windows;slow")
    else()
        set_tests_properties(early_t6 PROPERTIES LABELS "early;linux;slow")
    endif()
    set_tests_properties(early_t8 PROPERTIES RUN_SERIAL TRUE)
endif()

if(WIN32)
    set(CPACK_GENERATOR "ZIP")
    set(CPACK_PACKAGE_NAME "culvert")
    set(CPACK_PACKAGE_VENDOR "Culvert")
    set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
    set(CPACK_PACKAGE_FILE_NAME
        "culvert-v${PROJECT_VERSION}-win11-x64")
    set(CPACK_PACKAGE_DIRECTORY "${CMAKE_BINARY_DIR}/dist")
    set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)
    set(CPACK_PACKAGE_CHECKSUM "SHA256")
    set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
    include(CPack)

    add_custom_target(release_zip
        COMMAND ${CMAKE_CPACK_COMMAND} -G ZIP
        DEPENDS culvert
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
        COMMENT "Creating culvert-v${PROJECT_VERSION}-win11-x64.zip in ${CMAKE_BINARY_DIR}/dist"
    )
endif()
