cmake_minimum_required(VERSION 3.21)
if(NOT DEFINED QUIREWISE_PDF_SDK_VERSION)
    include("${CMAKE_CURRENT_SOURCE_DIR}/../version.cmake")
endif()
project(QuirewisePdfRender VERSION ${QUIREWISE_PDF_SDK_VERSION} LANGUAGES C)

# Quirewise PDF render: content stream -> versioned display list (v1 subset).
# Depends on the view package for document handles and decoded page content.

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CTest)

install(FILES README.md CHANGELOG.md LICENSE
    DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/doc/QuirewisePdfRender")

option(QUIREWISE_PDF_RENDER_BUILD_SHARED "Build as a shared library" OFF)
option(QUIREWISE_PDF_RENDER_BUILD_TOOL "Build the pdfrenderdump golden tool" ON)
option(QUIREWISE_PDF_SDK_USE_COLOR
       "Use the standalone Quirewise::Color library for paint RGB math" OFF)
set(QUIREWISE_COLOR_SOURCE_DIR "" CACHE PATH
    "quirewise-color source tree used when QUIREWISE_PDF_SDK_USE_COLOR is ON")
option(QUIREWISE_PDF_SDK_USE_GRAPHICS
       "Expose the optional Quirewise::Graphics display-list output" OFF)
set(QUIREWISE_GRAPHICS_SOURCE_DIR "" CACHE PATH
    "quirewise-graphics source tree used when QUIREWISE_PDF_SDK_USE_GRAPHICS is ON")

if(QUIREWISE_PDF_RENDER_BUILD_SHARED)
    set(QW_LIBRARY_TYPE SHARED)
else()
    set(QW_LIBRARY_TYPE STATIC)
endif()

if(NOT TARGET Quirewise::Types)
    if(QUIREWISE_TYPES_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_TYPES_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-types")
    else()
        find_package(QuirewiseTypes CONFIG REQUIRED)
    endif()
endif()
if(NOT TARGET Quirewise::Core)
    if(QUIREWISE_CORE_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_CORE_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-core")
    else()
        find_package(QuirewiseCore CONFIG REQUIRED)
    endif()
endif()
if(NOT TARGET Quirewise::Pdf)
    if(QUIREWISE_PDF_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_PDF_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-pdf")
    else()
        find_package(QuirewisePdf CONFIG REQUIRED)
    endif()
endif()
if(NOT TARGET Quirewise::PdfView)
    if(QUIREWISE_PDF_VIEW_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_PDF_VIEW_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-pdf-view")
    else()
        find_package(QuirewisePdfView CONFIG REQUIRED)
    endif()
endif()
if(QUIREWISE_PDF_SDK_USE_COLOR AND NOT TARGET Quirewise::Color)
    if(QUIREWISE_COLOR_SOURCE_DIR)
        set(BUILD_TESTING OFF)
        add_subdirectory("${QUIREWISE_COLOR_SOURCE_DIR}"
                         "${CMAKE_CURRENT_BINARY_DIR}/quirewise-color"
                         )
        unset(BUILD_TESTING)
    else()
        find_package(QuirewiseColor CONFIG REQUIRED)
    endif()
endif()
if(QUIREWISE_PDF_SDK_USE_GRAPHICS AND NOT TARGET Quirewise::Graphics)
    if(QUIREWISE_GRAPHICS_SOURCE_DIR)
        set(BUILD_TESTING OFF)
        add_subdirectory("${QUIREWISE_GRAPHICS_SOURCE_DIR}"
                         "${CMAKE_CURRENT_BINARY_DIR}/quirewise-graphics"
                         )
        unset(BUILD_TESTING)
    else()
        find_package(QuirewiseGraphics CONFIG REQUIRED)
    endif()
endif()

add_library(quirewise_pdf_render ${QW_LIBRARY_TYPE}
    src/pdf_render.c
    src/pdf_render_paint.c
    src/pdf_render_text.c
    src/pdf_render_annotations.c
    src/pdf_render_lexer.c
    src/pdf_render_cancel.c)
add_library(Quirewise::PdfRender ALIAS quirewise_pdf_render)
set_target_properties(quirewise_pdf_render PROPERTIES
    EXPORT_NAME PdfRender
    OUTPUT_NAME quirewise_pdf_render
    POSITION_INDEPENDENT_CODE ON
    C_STANDARD 11
    C_STANDARD_REQUIRED ON)
if(WIN32 AND QUIREWISE_PDF_RENDER_BUILD_SHARED)
    # The import library records the bare DLL name (quirewise_pdf_render.dll);
    # emit exactly that file instead of MinGW's lib-prefixed default.
    set_target_properties(quirewise_pdf_render PROPERTIES PREFIX "")
endif()
if(WIN32 AND CMAKE_C_COMPILER_ID STREQUAL "GNU" AND QUIREWISE_PDF_RENDER_BUILD_SHARED)
    # Keep the shared component self-contained: no libgcc_s import.
    target_link_options(quirewise_pdf_render PRIVATE -static)
endif()
target_link_libraries(quirewise_pdf_render
    PUBLIC Quirewise::Types Quirewise::Core Quirewise::Pdf Quirewise::PdfView)
if(QUIREWISE_PDF_SDK_USE_COLOR)
    target_link_libraries(quirewise_pdf_render PRIVATE Quirewise::Color)
    target_compile_definitions(quirewise_pdf_render PRIVATE
        QUIREWISE_PDF_USE_COLOR=1)
endif()
target_compile_features(quirewise_pdf_render PUBLIC c_std_11)
target_include_directories(quirewise_pdf_render
    PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
if(MSVC)
    target_compile_options(quirewise_pdf_render PRIVATE /W4)
else()
    target_compile_options(quirewise_pdf_render PRIVATE -Wall -Wextra -Wpedantic
        -Wshadow -Wstrict-prototypes -Wmissing-prototypes)
endif()
if(UNIX)
    target_link_libraries(quirewise_pdf_render PUBLIC m)
endif()
if(QUIREWISE_PDF_RENDER_BUILD_SHARED)
    if(WIN32)
        if(QUIREWISE_PDF_SDK_USE_GRAPHICS)
            set(_qw_render_exports
                "${CMAKE_CURRENT_SOURCE_DIR}/cmake/quirewise_pdf_render_graphics.def")
        else()
            set(_qw_render_exports
                "${CMAKE_CURRENT_SOURCE_DIR}/cmake/quirewise_pdf_render.def")
        endif()
        if(MSVC)
            target_link_options(quirewise_pdf_render PRIVATE
                "/DEF:${_qw_render_exports}")
        else()
            target_link_options(quirewise_pdf_render PRIVATE
                "${_qw_render_exports}")
        endif()
    else()
        if(QUIREWISE_PDF_SDK_USE_GRAPHICS)
            set(_qw_render_exports
                "${CMAKE_CURRENT_SOURCE_DIR}/cmake/quirewise_pdf_render_graphics.map")
        else()
            set(_qw_render_exports
                "${CMAKE_CURRENT_SOURCE_DIR}/cmake/quirewise_pdf_render.map")
        endif()
        target_link_options(quirewise_pdf_render PRIVATE
            "-Wl,--version-script=${_qw_render_exports}")
    endif()
    set_property(TARGET quirewise_pdf_render APPEND PROPERTY
        LINK_DEPENDS "${_qw_render_exports}")
endif()

install(TARGETS quirewise_pdf_render EXPORT QuirewisePdfRenderTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    PATTERN "pdf_render_graphics.h" EXCLUDE)
if(QUIREWISE_PDF_SDK_USE_GRAPHICS)
    install(FILES include/quirewise/pdf_render/pdf_render_graphics.h
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/quirewise/pdf_render)
endif()
install(EXPORT QuirewisePdfRenderTargets
    NAMESPACE Quirewise::
    FILE QuirewisePdfRenderTargets.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/QuirewisePdfRender)

if(QUIREWISE_PDF_SDK_USE_COLOR)
    set(QW_PDF_RENDER_COLOR_FIND_DEPENDENCY "find_dependency(QuirewiseColor CONFIG)")
else()
    set(QW_PDF_RENDER_COLOR_FIND_DEPENDENCY "")
endif()
if(QUIREWISE_PDF_SDK_USE_GRAPHICS)
    set(QW_PDF_RENDER_GRAPHICS_FIND_DEPENDENCY "find_dependency(QuirewiseGraphics CONFIG)")
else()
    set(QW_PDF_RENDER_GRAPHICS_FIND_DEPENDENCY "")
endif()
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/QuirewisePdfRenderConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewisePdfRenderConfig.cmake"
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/QuirewisePdfRender)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewisePdfRenderConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewisePdfRenderConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewisePdfRenderConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/QuirewisePdfRender)

if(QUIREWISE_PDF_SDK_USE_GRAPHICS)
    # The adapter is part of the Render library itself: the public
    # qw_pdf_display_list_to_graphics()/qw_pdf_render_page_to_graphics()
    # entry points are exported from this target and Raster consumes them
    # instead of compiling a second copy of the adapter.
    target_sources(quirewise_pdf_render PRIVATE
        src/pdf_render_graphics_adapter.c)
    target_link_libraries(quirewise_pdf_render PUBLIC Quirewise::Graphics)
    target_compile_definitions(quirewise_pdf_render PRIVATE
        QUIREWISE_PDF_USE_GRAPHICS=1)
endif()

if(QUIREWISE_PDF_RENDER_BUILD_TOOL)
    add_executable(pdfrenderdump tools/pdfrenderdump.c)
    target_compile_features(pdfrenderdump PRIVATE c_std_11)
    target_link_libraries(pdfrenderdump PRIVATE Quirewise::PdfRender)
    if(MSVC)
        target_compile_options(pdfrenderdump PRIVATE /W4)
    else()
        target_compile_options(pdfrenderdump PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()

if(BUILD_TESTING)
    add_executable(quirewise_pdf_render_pattern_test tests/pdf_render_pattern_test.c)
    target_compile_features(quirewise_pdf_render_pattern_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_render_pattern_test PRIVATE Quirewise::PdfRender)
    if(MSVC)
        target_compile_options(quirewise_pdf_render_pattern_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_render_pattern_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_render_pattern_test COMMAND quirewise_pdf_render_pattern_test)

    add_executable(quirewise_pdf_render_test tests/pdf_render_test.c)
    target_compile_features(quirewise_pdf_render_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_render_test PRIVATE Quirewise::PdfRender)
    if(MSVC)
        target_compile_options(quirewise_pdf_render_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_render_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_render_test COMMAND quirewise_pdf_render_test)
    set_tests_properties(quirewise_pdf_render_test PROPERTIES
        ENVIRONMENT "QW_PDF_RENDER_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    add_executable(quirewise_pdf_render_image_reuse_test
        tests/pdf_render_image_reuse_test.c)
    target_compile_features(quirewise_pdf_render_image_reuse_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_render_image_reuse_test PRIVATE Quirewise::PdfRender)
    if(MSVC)
        target_compile_options(quirewise_pdf_render_image_reuse_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_render_image_reuse_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_render_image_reuse_test
        COMMAND quirewise_pdf_render_image_reuse_test)

    if(QUIREWISE_PDF_SDK_USE_GRAPHICS)
        add_executable(quirewise_pdf_render_graphics_bridge_test
            tests/pdf_render_graphics_bridge_test.c)
        target_compile_features(quirewise_pdf_render_graphics_bridge_test
            PRIVATE c_std_11)
        target_link_libraries(quirewise_pdf_render_graphics_bridge_test
            PRIVATE Quirewise::PdfRender Quirewise::Graphics)
        if(MSVC)
            target_compile_options(quirewise_pdf_render_graphics_bridge_test
                PRIVATE /W4)
        else()
            target_compile_options(quirewise_pdf_render_graphics_bridge_test
                PRIVATE -Wall -Wextra)
        endif()
        add_test(NAME quirewise_pdf_render_graphics_bridge_test
            COMMAND quirewise_pdf_render_graphics_bridge_test)
        set_tests_properties(quirewise_pdf_render_graphics_bridge_test
            PROPERTIES ENVIRONMENT
                "QW_PDF_RENDER_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")
    endif()

    add_executable(quirewise_pdf_render_fuzz_smoke tests/pdf_render_fuzz_smoke.c)
    target_compile_features(quirewise_pdf_render_fuzz_smoke PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_render_fuzz_smoke PRIVATE Quirewise::PdfRender)
    if(MSVC)
        target_compile_options(quirewise_pdf_render_fuzz_smoke PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_render_fuzz_smoke PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_render_fuzz_smoke
        COMMAND quirewise_pdf_render_fuzz_smoke)
    set_tests_properties(quirewise_pdf_render_fuzz_smoke PROPERTIES
        ENVIRONMENT "QW_PDF_RENDER_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")
    if(TARGET pdfrenderdump)
        find_package(Python3 COMPONENTS Interpreter QUIET)
        if(Python3_Interpreter_FOUND)
            add_test(NAME quirewise_pdf_render_golden
                COMMAND "${Python3_EXECUTABLE}"
                        "${CMAKE_CURRENT_SOURCE_DIR}/tests/pdf_render_golden.py"
                        "$<TARGET_FILE:pdfrenderdump>"
                        "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf"
                        "${CMAKE_CURRENT_SOURCE_DIR}/tests/golden")
        else()
            message(STATUS "Python3 not found; quirewise_pdf_render_golden is skipped")
        endif()
    endif()
endif()
