cmake_minimum_required(VERSION 3.21)
if(NOT DEFINED QUIREWISE_PDF_SDK_VERSION)
    include("${CMAKE_CURRENT_SOURCE_DIR}/../version.cmake")
endif()
project(QuirewisePdfView VERSION ${QUIREWISE_PDF_SDK_VERSION} LANGUAGES C)

# Quirewise PDF view: the application-facing handle layer over quirewise-pdf.
# It owns document lifetime, page geometry, the encryption state machine and the
# error contract; it deliberately does not render.

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CTest)

option(QUIREWISE_PDF_VIEW_BUILD_SHARED "Build as a shared library" OFF)

if(QUIREWISE_PDF_VIEW_BUILD_SHARED)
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

add_library(quirewise_pdf_view ${QW_LIBRARY_TYPE}
    src/pdf_view.c
    src/pdf_glyph_map.c
    src/pdf_view_color.c
    src/pdf_view_images.c
    src/pdf_view_fonts.c
    src/pdf_view_draw.c
    src/pdf_view_page.c
    src/pdf_view_navigation.c
    src/pdf_view_security.c
    src/pdf_view_annotations.c
    src/pdf_view_oc.c
    src/pdf_view_metadata.c
    src/pdf_view_cancel.c
    src/pdf_view_content.c
    src/pdf_view_content_parse.c)
add_library(Quirewise::PdfView ALIAS quirewise_pdf_view)
set_target_properties(quirewise_pdf_view PROPERTIES
    EXPORT_NAME PdfView
    OUTPUT_NAME quirewise_pdf_view
    POSITION_INDEPENDENT_CODE ON
    C_STANDARD 11
    C_STANDARD_REQUIRED ON)
target_link_libraries(quirewise_pdf_view
    PUBLIC Quirewise::Types Quirewise::Core Quirewise::Pdf)
target_compile_features(quirewise_pdf_view PUBLIC c_std_11)
target_include_directories(quirewise_pdf_view
    PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
if(MSVC)
    target_compile_options(quirewise_pdf_view PRIVATE /W4)
else()
    target_compile_options(quirewise_pdf_view PRIVATE -Wall -Wextra -Wpedantic
        -Wshadow -Wstrict-prototypes -Wmissing-prototypes)
endif()
# MSVC's <stdatomic.h> is only usable with C17 and the experimental C11
# atomics switch; CMake's C_STANDARD 11 emits /std:c11, which disables them.
if(CMAKE_C_COMPILER_ID STREQUAL "MSVC")
    set_property(TARGET quirewise_pdf_view PROPERTY C_STANDARD 17)
    target_compile_options(quirewise_pdf_view PRIVATE /experimental:c11atomics)
endif()
if(UNIX)
    target_link_libraries(quirewise_pdf_view PUBLIC m)
endif()

install(TARGETS quirewise_pdf_view EXPORT QuirewisePdfViewTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT QuirewisePdfViewTargets
    NAMESPACE Quirewise::
    FILE QuirewisePdfViewTargets.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/QuirewisePdfView)

configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/QuirewisePdfViewConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewisePdfViewConfig.cmake"
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/QuirewisePdfView)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewisePdfViewConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewisePdfViewConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewisePdfViewConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/QuirewisePdfView)

if(BUILD_TESTING)
    add_executable(quirewise_pdf_view_test tests/pdf_view_test.c)
    target_compile_features(quirewise_pdf_view_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_view_test PRIVATE Quirewise::PdfView)
    if(MSVC)
        target_compile_options(quirewise_pdf_view_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_view_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_view_test COMMAND quirewise_pdf_view_test)
    set_tests_properties(quirewise_pdf_view_test PROPERTIES
        ENVIRONMENT "QW_PDF_VIEW_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    add_executable(quirewise_pdf_view_resources_test
        tests/pdf_view_resources_test.c)
    target_compile_features(quirewise_pdf_view_resources_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_view_resources_test PRIVATE Quirewise::PdfView)
    if(MSVC)
        target_compile_options(quirewise_pdf_view_resources_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_view_resources_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_view_resources_test
        COMMAND quirewise_pdf_view_resources_test)
    set_tests_properties(quirewise_pdf_view_resources_test PROPERTIES
        ENVIRONMENT "QW_PDF_VIEW_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    add_executable(quirewise_pdf_view_security_test
        tests/pdf_view_security_test.c)
    target_compile_features(quirewise_pdf_view_security_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_view_security_test PRIVATE Quirewise::PdfView)
    if(MSVC)
        target_compile_options(quirewise_pdf_view_security_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_view_security_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_view_security_test
        COMMAND quirewise_pdf_view_security_test)
    set_tests_properties(quirewise_pdf_view_security_test PROPERTIES
        ENVIRONMENT "QW_PDF_VIEW_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    add_executable(quirewise_pdf_view_metadata_test tests/pdf_view_metadata_test.c)
    target_compile_features(quirewise_pdf_view_metadata_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_view_metadata_test PRIVATE Quirewise::PdfView)
    if(MSVC)
        target_compile_options(quirewise_pdf_view_metadata_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_view_metadata_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_view_metadata_test
        COMMAND quirewise_pdf_view_metadata_test)
    set_tests_properties(quirewise_pdf_view_metadata_test PROPERTIES
        ENVIRONMENT "QW_PDF_VIEW_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    add_executable(quirewise_text_layer_example examples/text_layer.c)
    target_compile_features(quirewise_text_layer_example PRIVATE c_std_11)
    target_link_libraries(quirewise_text_layer_example PRIVATE Quirewise::PdfView)
    if(MSVC)
        target_compile_options(quirewise_text_layer_example PRIVATE /W4)
    else()
        target_compile_options(quirewise_text_layer_example PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_text_layer_example
        COMMAND quirewise_text_layer_example
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf/text-lines.pdf")

    add_executable(quirewise_pdf_view_fuzz_smoke tests/pdf_view_fuzz_smoke.c)
    target_compile_features(quirewise_pdf_view_fuzz_smoke PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_view_fuzz_smoke PRIVATE Quirewise::PdfView)
    if(MSVC)
        target_compile_options(quirewise_pdf_view_fuzz_smoke PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_view_fuzz_smoke PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_view_fuzz_smoke
        COMMAND quirewise_pdf_view_fuzz_smoke)
    set_tests_properties(quirewise_pdf_view_fuzz_smoke PROPERTIES
        ENVIRONMENT "QW_PDF_VIEW_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    # Isolated-process handle/fd regression: 1,000 open/close cycles must not
    # grow the handle count. Run as its own process so the count is clean.
    add_executable(quirewise_pdf_view_leak_test tests/pdf_view_leak_test.c)
    target_compile_features(quirewise_pdf_view_leak_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_view_leak_test PRIVATE Quirewise::PdfView)
    if(WIN32)
        target_link_libraries(quirewise_pdf_view_leak_test PRIVATE psapi)
    endif()
    if(MSVC)
        target_compile_options(quirewise_pdf_view_leak_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_view_leak_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_view_leak_test
        COMMAND quirewise_pdf_view_leak_test)
    set_tests_properties(quirewise_pdf_view_leak_test PROPERTIES
        ENVIRONMENT "QW_PDF_VIEW_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    add_executable(quirewise_pdf_view_page_geometry_test
        tests/pdf_view_page_geometry_test.c)
    target_compile_features(quirewise_pdf_view_page_geometry_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_view_page_geometry_test PRIVATE Quirewise::PdfView)
    if(MSVC)
        target_compile_options(quirewise_pdf_view_page_geometry_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_view_page_geometry_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_view_page_geometry_test
        COMMAND quirewise_pdf_view_page_geometry_test)
    set_tests_properties(quirewise_pdf_view_page_geometry_test PROPERTIES
        ENVIRONMENT "QW_PDF_VIEW_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    add_executable(quirewise_page_geometry_example
        examples/page_geometry.c)
    target_compile_features(quirewise_page_geometry_example PRIVATE c_std_11)
    target_link_libraries(quirewise_page_geometry_example PRIVATE Quirewise::PdfView)
    if(MSVC)
        target_compile_options(quirewise_page_geometry_example PRIVATE /W4)
    else()
        target_compile_options(quirewise_page_geometry_example PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_page_geometry_example
        COMMAND quirewise_page_geometry_example
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf/geometry-labels-prefs.pdf")
    # Page content flags: five sample classes plus form/annotation/combined
    # details. The fixtures are generated by
    # tests/generate_content_flag_samples.py into tests/data/pdf/content-flags.
    add_executable(quirewise_pdf_view_content_flags_test
        tests/pdf_view_content_flags_test.c)
    target_compile_features(quirewise_pdf_view_content_flags_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_view_content_flags_test PRIVATE Quirewise::PdfView)
    if(MSVC)
        target_compile_options(quirewise_pdf_view_content_flags_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_view_content_flags_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_view_content_flags_test
        COMMAND quirewise_pdf_view_content_flags_test)
    set_tests_properties(quirewise_pdf_view_content_flags_test PROPERTIES
        ENVIRONMENT "QW_PDF_VIEW_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    # Fast-path proof: counts calls to the text extractor through link-time
    # stubs, so page_info/content_flags must leave the count at zero.
    add_executable(quirewise_pdf_view_content_fastpath_test
        tests/pdf_view_content_fastpath_test.c)
    target_compile_features(quirewise_pdf_view_content_fastpath_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_view_content_fastpath_test PRIVATE Quirewise::PdfView)
    if(MSVC)
        target_compile_options(quirewise_pdf_view_content_fastpath_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_view_content_fastpath_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_view_content_fastpath_test
        COMMAND quirewise_pdf_view_content_fastpath_test)
    set_tests_properties(quirewise_pdf_view_content_fastpath_test PROPERTIES
        ENVIRONMENT "QW_PDF_VIEW_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    add_executable(quirewise_pdf_view_image_test tests/pdf_view_image_test.c)
    target_compile_features(quirewise_pdf_view_image_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_view_image_test PRIVATE Quirewise::PdfView)
    if(MSVC)
        target_compile_options(quirewise_pdf_view_image_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_view_image_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_view_image_test
        COMMAND quirewise_pdf_view_image_test)
    set_tests_properties(quirewise_pdf_view_image_test PROPERTIES
        ENVIRONMENT "QW_PDF_VIEW_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    add_executable(quirewise_pdf_view_type1_test tests/pdf_view_type1_test.c)
    target_compile_features(quirewise_pdf_view_type1_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_view_type1_test PRIVATE Quirewise::PdfView)
    if(MSVC)
        target_compile_options(quirewise_pdf_view_type1_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_view_type1_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_view_type1_test
        COMMAND quirewise_pdf_view_type1_test)
    set_tests_properties(quirewise_pdf_view_type1_test PROPERTIES
        ENVIRONMENT "QW_PDF_VIEW_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")
endif()
