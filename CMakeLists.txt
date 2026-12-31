cmake_minimum_required(VERSION 3.21)

include("${CMAKE_CURRENT_SOURCE_DIR}/version.cmake")
project(QuirewisePdfSdk VERSION ${QUIREWISE_PDF_SDK_VERSION} LANGUAGES C)

if(MSVC)
    add_compile_options($<$<COMPILE_LANGUAGE:C>:/experimental:c11atomics> /utf-8)
endif()

# The components call project()/include(CTest) in their own scope, so the
# top-level directory has to enable testing itself for `ctest` at the root to
# see their CTestTestfile.cmake entries.
include(CTest)
include(GNUInstallDirs)

option(QUIREWISE_PDF_SDK_USE_COLOR
       "Use the standalone Quirewise::Color library in view/render/raster" OFF)
set(QUIREWISE_COLOR_SOURCE_DIR "" CACHE PATH
    "quirewise-color source tree used when QUIREWISE_PDF_SDK_USE_COLOR is ON")
option(QUIREWISE_PDF_SDK_USE_RASTER
       "Use the standalone Quirewise::Raster generic device sampler in raster" OFF)
set(QUIREWISE_RASTER_SOURCE_DIR "" CACHE PATH
    "quirewise-raster source tree used when QUIREWISE_PDF_SDK_USE_RASTER is ON")
option(QUIREWISE_PDF_SDK_USE_GRAPHICS
       "Use standalone Quirewise::Graphics for gradient ramp/shading parameters" OFF)
set(QUIREWISE_GRAPHICS_SOURCE_DIR "" CACHE PATH
    "quirewise-graphics source tree used when QUIREWISE_PDF_SDK_USE_GRAPHICS is ON")
set(QUIREWISE_RENDER_SOURCE_DIR "" CACHE PATH
    "quirewise-render source tree used when QUIREWISE_PDF_SDK_USE_GRAPHICS is ON")
option(QUIREWISE_PDF_SDK_USE_UNICODE
       "Use Quirewise::Unicode NFKC case folding for view search normalization" OFF)
option(QUIREWISE_PDF_SDK_BUILD_EDIT
       "Build the optional PDF SDK edit/scan consumer (requires PDF EDIT+SCAN, ImgProc and Vision)" OFF)
set(QUIREWISE_UNICODE_SOURCE_DIR "" CACHE PATH
    "quirewise-unicode source tree used when QUIREWISE_PDF_SDK_USE_UNICODE is ON")

# Quirewise PDF SDK: the application-facing PDF stack.
#
#   pdf  ->  view  ->  render  ->  raster
#
# The three components are separate libraries with their own stable ABIs, but
# they ship as one product: one repository, one version, one CI run, one set of
# fixtures-audit and golden baselines. Consumers still link only what they use
# (view for handles/text/geometry, render for the display list, raster for
# pixels); static linking drops the rest.
#
# Building this repository requires the parser and the shared packages:
#
#   -DQUIREWISE_TYPES_SOURCE_DIR=...   (required)
#   -DQUIREWISE_CORE_SOURCE_DIR=...    (required)
#   -DQUIREWISE_PDF_SOURCE_DIR=...     (required)
#   plus the codec packages queried by quirewise-pdf
#   (crypto, deflate, png, jpeg, jp2, jbig2, ccitt).
#
# Alternatively point CMAKE_PREFIX_PATH at an installed prefix and the
# components resolve their dependencies through find_package().

set(QUIREWISE_PDF_SDK_VERSION "${QUIREWISE_PDF_SDK_VERSION}" CACHE STRING
    "Quirewise PDF SDK version shared by view/render/raster" FORCE)

# The components look each other up through the same cache variables used by
# out-of-tree consumers, so an in-repo build and a superbuild agree.
set(QUIREWISE_PDF_VIEW_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/view"
    CACHE PATH "quirewise PDF view component" FORCE)
set(QUIREWISE_PDF_RENDER_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/render"
    CACHE PATH "quirewise PDF render component" FORCE)
set(QUIREWISE_PDF_RASTER_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/raster"
    CACHE PATH "quirewise PDF raster component" FORCE)

add_subdirectory(view)
add_subdirectory(render)
add_subdirectory(raster)

install(FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/README.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/CHANGELOG.md"
    "${CMAKE_CURRENT_SOURCE_DIR}/VERSION"
    "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
    "${CMAKE_CURRENT_SOURCE_DIR}/NOTICE"
    DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/doc/QuirewisePdfSdk")
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/LICENSES"
    DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/doc/QuirewisePdfSdk")
