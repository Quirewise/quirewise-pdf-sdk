cmake_minimum_required(VERSION 3.21)
project(QuirewiseViewShim LANGUAGES C)

if(MSVC)
    add_compile_options($<$<COMPILE_LANGUAGE:C>:/experimental:c11atomics> /utf-8)
endif()

# 只构建我们自己的薄封装；Quirewise 依赖以静态库形式编进同一个 DLL。
# 需要 -DQUIREWISE_SRC_DIR=<.native/src>。

if(NOT QUIREWISE_SRC_DIR)
    message(FATAL_ERROR "QUIREWISE_SRC_DIR is required (path to the cloned Quirewise sources)")
endif()

set(QUIREWISE_TYPES_SOURCE_DIR "${QUIREWISE_SRC_DIR}/quirewise-types")
set(QUIREWISE_CORE_SOURCE_DIR "${QUIREWISE_SRC_DIR}/quirewise-core")
set(QUIREWISE_CRYPTO_SOURCE_DIR "${QUIREWISE_SRC_DIR}/quirewise-crypto")
set(QUIREWISE_DEFLATE_SOURCE_DIR "${QUIREWISE_SRC_DIR}/quirewise-deflate")
set(QUIREWISE_PNG_SOURCE_DIR "${QUIREWISE_SRC_DIR}/quirewise-png")
set(QUIREWISE_JPEG_SOURCE_DIR "${QUIREWISE_SRC_DIR}/quirewise-jpeg")
set(QUIREWISE_JP2_SOURCE_DIR "${QUIREWISE_SRC_DIR}/quirewise-jp2")
set(QUIREWISE_JBIG2_SOURCE_DIR "${QUIREWISE_SRC_DIR}/quirewise-jbig2")
set(QUIREWISE_CCITT_SOURCE_DIR "${QUIREWISE_SRC_DIR}/quirewise-ccitt")
set(QUIREWISE_PDF_SOURCE_DIR "${QUIREWISE_SRC_DIR}/quirewise-pdf")
set(QUIREWISE_PDF_VIEW_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/../view")
set(QUIREWISE_PDF_RENDER_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/../render")

set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../raster" "${CMAKE_BINARY_DIR}/quirewise-pdf-raster")

add_library(quirewise_view SHARED "${CMAKE_CURRENT_LIST_DIR}/../raster/bindings/quirewise_view_shim.c")
target_sources(quirewise_view PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/../raster/bindings/qwv_text.c")
target_link_libraries(quirewise_view PRIVATE Quirewise::PdfRaster)
target_include_directories(quirewise_view PRIVATE "${CMAKE_CURRENT_LIST_DIR}/include")
if(WIN32)
    target_sources(quirewise_view PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/quirewise_view.def")
    set_target_properties(quirewise_view PROPERTIES PREFIX "")
elseif(UNIX AND NOT APPLE)
    target_link_options(quirewise_view PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_LIST_DIR}/quirewise_view.map")
endif()
set_target_properties(quirewise_view PROPERTIES
    OUTPUT_NAME quirewise
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    POSITION_INDEPENDENT_CODE ON
    C_VISIBILITY_PRESET hidden)

if(MSVC)
    target_compile_options(quirewise_view PRIVATE /W3)
else()
    target_compile_options(quirewise_view PRIVATE -Wall -Wextra)
    if(WIN32 AND CMAKE_C_COMPILER_ID STREQUAL "GNU")
        # Ship a self-contained DLL: no libgcc_s or libwinpthread imports.
        target_link_options(quirewise_view PRIVATE -static)
    endif()
endif()

option(QUIREWISE_VIEW_WERROR "Treat native wrapper warnings as errors" OFF)
if(QUIREWISE_VIEW_WERROR AND NOT MSVC)
    target_compile_options(quirewise_view PRIVATE -Werror -Wpedantic
        -Wshadow -Wstrict-prototypes -Wmissing-prototypes)
endif()

option(QUIREWISE_VIEW_BUILD_TESTS "Build native qwv ABI tests and consumer" OFF)
set(QUIREWISE_VIEW_TEST_FONT_DIR "" CACHE PATH
    "Optional host font directory used by the native font-policy test")

if(QUIREWISE_VIEW_BUILD_TESTS)
    enable_testing()
    set(QWV_NATIVE_VIEW_DATA
        "${CMAKE_CURRENT_LIST_DIR}/../view/tests/data/pdf")
    set(QWV_NATIVE_RASTER_DATA
        "${CMAKE_CURRENT_LIST_DIR}/../raster/tests/data/pdf")
    set(QWV_NATIVE_TEST_ENV
        "QW_PDF_VIEW_DATA_DIR=${QWV_NATIVE_VIEW_DATA}"
        "QW_PDF_RASTER_DATA_DIR=${QWV_NATIVE_RASTER_DATA}")
    if(QUIREWISE_VIEW_TEST_FONT_DIR)
        list(APPEND QWV_NATIVE_TEST_ENV
            "QW_PDF_TEST_FONT_DIR=${QUIREWISE_VIEW_TEST_FONT_DIR}")
    endif()

    add_executable(qwv_abi_test tests/qwv_abi_test.c)
    add_executable(qwv_text_test tests/qwv_text_test.c)
    add_executable(qwv_raster_test tests/qwv_raster_test.c)
    add_executable(qwv_lifecycle_test tests/qwv_lifecycle_test.c)
    add_executable(qwv_consumer examples/qwv_consumer.c)
    foreach(target IN ITEMS qwv_abi_test qwv_text_test qwv_raster_test
                              qwv_lifecycle_test qwv_consumer)
        target_compile_features(${target} PRIVATE c_std_11)
        target_include_directories(${target} PRIVATE
            "${CMAKE_CURRENT_LIST_DIR}/include")
        target_link_libraries(${target} PRIVATE quirewise_view)
        if(MSVC)
            target_compile_options(${target} PRIVATE /W4)
        else()
            target_compile_options(${target} PRIVATE -Wall -Wextra)
            if(WIN32 AND CMAKE_C_COMPILER_ID STREQUAL "GNU")
                target_link_options(${target} PRIVATE -static)
            endif()
        endif()
    endforeach()
    target_include_directories(qwv_abi_test PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/tests")

    add_test(NAME qwv_abi_test COMMAND qwv_abi_test)
    add_test(NAME qwv_text_test COMMAND qwv_text_test)
    add_test(NAME qwv_raster_test COMMAND qwv_raster_test)
    add_test(NAME qwv_lifecycle_test COMMAND qwv_lifecycle_test)
    add_test(NAME qwv_consumer
        COMMAND qwv_consumer
            "${QWV_NATIVE_VIEW_DATA}/interaction/t12_s02_equiv.pdf")
    set_tests_properties(qwv_abi_test qwv_text_test qwv_raster_test
                         qwv_lifecycle_test
                         qwv_consumer PROPERTIES
        ENVIRONMENT "${QWV_NATIVE_TEST_ENV}")
endif()
