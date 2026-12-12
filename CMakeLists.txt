cmake_minimum_required(VERSION 3.21)

include("${CMAKE_CURRENT_SOURCE_DIR}/version.cmake")
project(QuirewisePdfSdk VERSION ${QUIREWISE_PDF_SDK_VERSION} LANGUAGES C)

# The components call project()/include(CTest) in their own scope, so the
# top-level directory has to enable testing itself for `ctest` at the root to
# see their CTestTestfile.cmake entries.
include(CTest)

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
