cmake_minimum_required(VERSION 3.21)
project(QuirewiseViewShim LANGUAGES C)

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
target_link_libraries(quirewise_view PRIVATE Quirewise::PdfRaster)
target_include_directories(quirewise_view PRIVATE "${CMAKE_CURRENT_LIST_DIR}/include")
set_target_properties(quirewise_view PROPERTIES
    OUTPUT_NAME quirewise
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(quirewise_view PRIVATE /W3)
else()
    target_compile_options(quirewise_view PRIVATE -Wall -Wextra)
endif()
