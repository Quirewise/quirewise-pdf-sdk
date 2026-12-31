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

install(FILES README.md CHANGELOG.md LICENSE
    DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/doc/QuirewisePdfView")

option(QUIREWISE_PDF_VIEW_BUILD_SHARED "Build as a shared library" OFF)
option(QUIREWISE_PDF_SDK_USE_COLOR
       "Use the standalone Quirewise::Color library for ICC/Lab math" OFF)
set(QUIREWISE_COLOR_SOURCE_DIR "" CACHE PATH
    "quirewise-color source tree used when QUIREWISE_PDF_SDK_USE_COLOR is ON")
option(QUIREWISE_PDF_SDK_USE_UNICODE
       "Use Quirewise::Unicode NFKC case folding for search normalization" OFF)
set(QUIREWISE_UNICODE_SOURCE_DIR "" CACHE PATH
    "quirewise-unicode source tree used when QUIREWISE_PDF_SDK_USE_UNICODE is ON")
option(QUIREWISE_PDF_SDK_BUILD_EDIT
       "Build optional PDF SDK edit/scan API (requires PDF EDIT+SCAN, ImgProc and Vision)" OFF)
if(QUIREWISE_PDF_SDK_BUILD_EDIT)
    # The public edit/scan consumer calls qw_pdf_edit_* and the optional scan
    # API; force the linked PDF build to provide both.  Existing default SDK
    # builds keep EDIT/SCAN off and the view ABI unchanged.
    set(QUIREWISE_PDF_BUILD_EDIT ON CACHE BOOL
        "PDF edit model required by the SDK edit API" FORCE)
    set(QUIREWISE_PDF_BUILD_SCAN ON CACHE BOOL
        "PDF Gray8 scan deskew required by the SDK edit API" FORCE)
endif()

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
if(QUIREWISE_PDF_SDK_USE_UNICODE AND NOT TARGET Quirewise::Unicode)
    if(QUIREWISE_UNICODE_SOURCE_DIR)
        set(BUILD_TESTING OFF)
        add_subdirectory("${QUIREWISE_UNICODE_SOURCE_DIR}"
                         "${CMAKE_CURRENT_BINARY_DIR}/quirewise-unicode"
                         )
        unset(BUILD_TESTING)
    else()
        find_package(QuirewiseUnicode CONFIG REQUIRED)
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
    src/pdf_view_content_parse.c
    src/pdf_view_semantic.c
    src/pdf_view_reading_order.c
    src/pdf_view_text.c
    src/pdf_view_text_norm.c
    src/pdf_view_text_map.c
    src/pdf_view_layout.c
    src/pdf_view_analysis.c)
if(QUIREWISE_PDF_SDK_BUILD_EDIT)
    target_sources(quirewise_pdf_view PRIVATE src/pdf_view_edit.c)
endif()
add_library(Quirewise::PdfView ALIAS quirewise_pdf_view)
set_target_properties(quirewise_pdf_view PROPERTIES
    EXPORT_NAME PdfView
    OUTPUT_NAME quirewise_pdf_view
    POSITION_INDEPENDENT_CODE ON
    C_STANDARD 11
    C_STANDARD_REQUIRED ON)
if(WIN32 AND QUIREWISE_PDF_VIEW_BUILD_SHARED)
    # The import library records the bare DLL name (quirewise_pdf_view.dll);
    # emit exactly that file instead of MinGW's lib-prefixed default.
    set_target_properties(quirewise_pdf_view PROPERTIES PREFIX "")
endif()
if(WIN32 AND CMAKE_C_COMPILER_ID STREQUAL "GNU" AND QUIREWISE_PDF_VIEW_BUILD_SHARED)
    # Keep the shared component self-contained: no libgcc_s import.
    target_link_options(quirewise_pdf_view PRIVATE -static)
endif()
target_link_libraries(quirewise_pdf_view
    PUBLIC Quirewise::Types Quirewise::Core Quirewise::Pdf)
if(QUIREWISE_PDF_SDK_BUILD_EDIT)
    if(NOT TARGET Quirewise::PdfEdit)
        message(FATAL_ERROR
            "QUIREWISE_PDF_SDK_BUILD_EDIT=ON requires a Quirewise::PdfEdit target "
            "(build quirewise-pdf with QUIREWISE_PDF_BUILD_EDIT=ON and "
            "QUIREWISE_PDF_BUILD_SCAN=ON, or use a matching installed package)")
    endif()
    target_link_libraries(quirewise_pdf_view PRIVATE Quirewise::PdfEdit)
    target_compile_definitions(quirewise_pdf_view PRIVATE
        QUIREWISE_PDF_VIEW_EDIT=1)
endif()
if(QUIREWISE_PDF_SDK_USE_COLOR)
    target_link_libraries(quirewise_pdf_view PRIVATE Quirewise::Color)
    target_compile_definitions(quirewise_pdf_view PRIVATE
        QUIREWISE_PDF_USE_COLOR=1)
endif()
if(QUIREWISE_PDF_SDK_USE_UNICODE)
    target_link_libraries(quirewise_pdf_view PRIVATE Quirewise::Unicode)
    target_compile_definitions(quirewise_pdf_view PRIVATE
        QUIREWISE_PDF_VIEW_USE_UNICODE=1)
endif()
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
if(QUIREWISE_PDF_VIEW_BUILD_SHARED)
    if(WIN32)
        set(_qw_view_exports
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/quirewise_pdf_view.def")
        if(QUIREWISE_PDF_SDK_BUILD_EDIT)
            file(READ "${_qw_view_exports}" _qw_view_exports_text)
            string(APPEND _qw_view_exports_text
                "\n    qw_pdf_view_edit_can_redo\n"
                "    qw_pdf_view_edit_can_undo\n"
                "    qw_pdf_view_edit_close\n"
                "    qw_pdf_view_edit_draw_at\n"
                "    qw_pdf_view_edit_draw_count\n"
                "    qw_pdf_view_edit_find_draw\n"
                "    qw_pdf_view_edit_free\n"
                "    qw_pdf_view_edit_last_error\n"
                "    qw_pdf_view_edit_open_memory\n"
                "    qw_pdf_view_edit_page_count\n"
                "    qw_pdf_view_edit_page_rotate\n"
                "    qw_pdf_view_edit_read_pixels\n"
                "    qw_pdf_view_edit_redo\n"
                "    qw_pdf_view_edit_replace_draw_gray8_alpha\n"
                "    qw_pdf_view_edit_replace_draw_image8\n"
                "    qw_pdf_view_edit_replace_draw_rgba8\n"
                "    qw_pdf_view_edit_rotate_draw\n"
                "    qw_pdf_view_edit_scan_apply\n"
                "    qw_pdf_view_edit_scan_apply_crop\n"
                "    qw_pdf_view_edit_scan_apply_dewarp\n"
                "    qw_pdf_view_edit_scan_apply_expanded\n"
                "    qw_pdf_view_edit_scan_apply_perspective\n"
                "    qw_pdf_view_edit_scan_detect\n"
                "    qw_pdf_view_edit_scan_detect_quad\n"
                "    qw_pdf_view_edit_scan_preview\n"
                "    qw_pdf_view_edit_scan_preview_crop\n"
                "    qw_pdf_view_edit_scan_preview_dewarp\n"
                "    qw_pdf_view_edit_scan_preview_destroy\n"
                "    qw_pdf_view_edit_scan_preview_expanded\n"
                "    qw_pdf_view_edit_scan_preview_perspective\n"
                "    qw_pdf_view_edit_scan_reframe_expanded\n"
                "    qw_pdf_view_edit_undo\n"
                "    qw_pdf_view_edit_write_memory\n")
            set(_qw_view_exports
                "${CMAKE_CURRENT_BINARY_DIR}/quirewise_pdf_view_edit.def")
            file(WRITE "${_qw_view_exports}" "${_qw_view_exports_text}")
        endif()
        if(MSVC)
            target_link_options(quirewise_pdf_view PRIVATE
                "/DEF:${_qw_view_exports}")
        else()
            target_link_options(quirewise_pdf_view PRIVATE "${_qw_view_exports}")
        endif()
    else()
        set(_qw_view_exports
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/quirewise_pdf_view.map")
        if(QUIREWISE_PDF_SDK_BUILD_EDIT)
            file(READ "${_qw_view_exports}" _qw_view_exports_text)
            string(APPEND _qw_view_exports_text
                "\n    qw_pdf_view_edit_can_redo;\n"
                "    qw_pdf_view_edit_can_undo;\n"
                "    qw_pdf_view_edit_close;\n"
                "    qw_pdf_view_edit_draw_at;\n"
                "    qw_pdf_view_edit_draw_count;\n"
                "    qw_pdf_view_edit_find_draw;\n"
                "    qw_pdf_view_edit_free;\n"
                "    qw_pdf_view_edit_last_error;\n"
                "    qw_pdf_view_edit_open_memory;\n"
                "    qw_pdf_view_edit_page_count;\n"
                "    qw_pdf_view_edit_page_rotate;\n"
                "    qw_pdf_view_edit_read_pixels;\n"
                "    qw_pdf_view_edit_redo;\n"
                "    qw_pdf_view_edit_replace_draw_gray8_alpha;\n"
                "    qw_pdf_view_edit_replace_draw_image8;\n"
                "    qw_pdf_view_edit_replace_draw_rgba8;\n"
                "    qw_pdf_view_edit_rotate_draw;\n"
                "    qw_pdf_view_edit_scan_apply;\n"
                "    qw_pdf_view_edit_scan_apply_crop;\n"
                "    qw_pdf_view_edit_scan_apply_dewarp;\n"
                "    qw_pdf_view_edit_scan_apply_expanded;\n"
                "    qw_pdf_view_edit_scan_apply_perspective;\n"
                "    qw_pdf_view_edit_scan_detect;\n"
                "    qw_pdf_view_edit_scan_detect_quad;\n"
                "    qw_pdf_view_edit_scan_preview;\n"
                "    qw_pdf_view_edit_scan_preview_crop;\n"
                "    qw_pdf_view_edit_scan_preview_dewarp;\n"
                "    qw_pdf_view_edit_scan_preview_destroy;\n"
                "    qw_pdf_view_edit_scan_preview_expanded;\n"
                "    qw_pdf_view_edit_scan_preview_perspective;\n"
                "    qw_pdf_view_edit_scan_reframe_expanded;\n"
                "    qw_pdf_view_edit_undo;\n"
                "    qw_pdf_view_edit_write_memory;\n")
            set(_qw_view_exports
                "${CMAKE_CURRENT_BINARY_DIR}/quirewise_pdf_view_edit.map")
            file(WRITE "${_qw_view_exports}" "${_qw_view_exports_text}")
        endif()
        target_link_options(quirewise_pdf_view PRIVATE
            "-Wl,--version-script=${_qw_view_exports}")
    endif()
    set_property(TARGET quirewise_pdf_view APPEND PROPERTY
        LINK_DEPENDS "${_qw_view_exports}")
endif()

install(TARGETS quirewise_pdf_view EXPORT QuirewisePdfViewTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    PATTERN "pdf_view_edit.h" EXCLUDE)
if(QUIREWISE_PDF_SDK_BUILD_EDIT)
    install(FILES include/quirewise/pdf_view/pdf_view_edit.h
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/quirewise/pdf_view)
endif()
install(EXPORT QuirewisePdfViewTargets
    NAMESPACE Quirewise::
    FILE QuirewisePdfViewTargets.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/QuirewisePdfView)

if(QUIREWISE_PDF_SDK_USE_COLOR)
    set(QW_PDF_VIEW_COLOR_FIND_DEPENDENCY "find_dependency(QuirewiseColor CONFIG)")
else()
    set(QW_PDF_VIEW_COLOR_FIND_DEPENDENCY "")
endif()
if(QUIREWISE_PDF_SDK_USE_UNICODE)
    set(QW_PDF_VIEW_UNICODE_FIND_DEPENDENCY
        "find_dependency(QuirewiseUnicode CONFIG)")
else()
    set(QW_PDF_VIEW_UNICODE_FIND_DEPENDENCY "")
endif()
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
    # Symbol-interposition proof: its counting stubs replace extractor symbols
    # at link time. When PdfView itself is shared, internal calls bind inside
    # the DSO and cannot be intercepted from the executable; keep this proof
    # for static PdfView. Functional page-text/flag tests cover shared builds.
    if(NOT QUIREWISE_PDF_VIEW_BUILD_SHARED)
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
    endif()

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

    add_executable(quirewise_pdf_view_semantic_test
        tests/pdf_view_semantic_test.c)
    target_compile_features(quirewise_pdf_view_semantic_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_view_semantic_test PRIVATE Quirewise::PdfView)
    if(MSVC)
        target_compile_options(quirewise_pdf_view_semantic_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_view_semantic_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_view_semantic_test
        COMMAND quirewise_pdf_view_semantic_test)
    set_tests_properties(quirewise_pdf_view_semantic_test PROPERTIES
        ENVIRONMENT "QW_PDF_VIEW_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    add_executable(quirewise_pdf_view_reading_order_test
        tests/pdf_view_reading_order_test.c)
    target_compile_features(quirewise_pdf_view_reading_order_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_view_reading_order_test PRIVATE Quirewise::PdfView)
    if(MSVC)
        target_compile_options(quirewise_pdf_view_reading_order_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_view_reading_order_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_view_reading_order_test
        COMMAND quirewise_pdf_view_reading_order_test)
    set_tests_properties(quirewise_pdf_view_reading_order_test PROPERTIES
        ENVIRONMENT "QW_PDF_VIEW_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    add_executable(quirewise_pdf_view_text_test
        tests/pdf_view_text_test.c)
    target_compile_features(quirewise_pdf_view_text_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_view_text_test PRIVATE Quirewise::PdfView)
    if(QUIREWISE_PDF_SDK_USE_UNICODE)
        target_compile_definitions(quirewise_pdf_view_text_test PRIVATE
            QUIREWISE_PDF_VIEW_USE_UNICODE=1)
    endif()
    if(MSVC)
        target_compile_options(quirewise_pdf_view_text_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_view_text_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_view_text_test
        COMMAND quirewise_pdf_view_text_test)
    set_tests_properties(quirewise_pdf_view_text_test PROPERTIES
        ENVIRONMENT "QW_PDF_VIEW_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    add_executable(quirewise_pdf_view_text_complex_test
        tests/pdf_view_text_complex_test.c)
    target_compile_features(quirewise_pdf_view_text_complex_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_view_text_complex_test PRIVATE Quirewise::PdfView)
    if(MSVC)
        target_compile_options(quirewise_pdf_view_text_complex_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_view_text_complex_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_view_text_complex_test
        COMMAND quirewise_pdf_view_text_complex_test)
    set_tests_properties(quirewise_pdf_view_text_complex_test PROPERTIES
        ENVIRONMENT "QW_PDF_VIEW_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    if(QUIREWISE_PDF_SDK_USE_UNICODE)
        add_executable(quirewise_pdf_view_text_norm_unicode_test
            tests/pdf_view_text_norm_unicode_test.c
            src/pdf_view_text_norm.c)
        target_compile_features(quirewise_pdf_view_text_norm_unicode_test
            PRIVATE c_std_11)
        target_compile_definitions(quirewise_pdf_view_text_norm_unicode_test
            PRIVATE QUIREWISE_PDF_VIEW_USE_UNICODE=1)
        target_include_directories(quirewise_pdf_view_text_norm_unicode_test
            PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src"
                    "${CMAKE_CURRENT_SOURCE_DIR}/include")
        target_link_libraries(quirewise_pdf_view_text_norm_unicode_test
            PRIVATE Quirewise::Unicode Quirewise::PdfView)
        if(MSVC)
            target_compile_options(quirewise_pdf_view_text_norm_unicode_test
                PRIVATE /W4)
        else()
            target_compile_options(quirewise_pdf_view_text_norm_unicode_test
                PRIVATE -Wall -Wextra -Wpedantic -Wshadow
                        -Wstrict-prototypes -Wmissing-prototypes)
        endif()
        add_test(NAME quirewise_pdf_view_text_norm_unicode_test
            COMMAND quirewise_pdf_view_text_norm_unicode_test)
    endif()

    if(QUIREWISE_PDF_SDK_BUILD_EDIT)
        add_executable(quirewise_pdf_view_edit_test tests/pdf_view_edit_test.c)
        target_compile_features(quirewise_pdf_view_edit_test PRIVATE c_std_11)
        target_link_libraries(quirewise_pdf_view_edit_test
            PRIVATE Quirewise::PdfView)
        target_compile_definitions(quirewise_pdf_view_edit_test PRIVATE
            QW_PDF_VIEW_EDIT_SCAN_SKEW="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/edit/scan-skew-gray.pdf"
            QW_PDF_VIEW_EDIT_SCAN_BLANK="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/edit/scan-blank-gray.pdf"
            QW_PDF_VIEW_EDIT_SCAN_RGB="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/edit/scan-rgb.pdf"
            QW_PDF_VIEW_EDIT_SCAN_QUAD_GRAY="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/edit/scan-quad-gray.pdf"
            QW_PDF_VIEW_EDIT_SCAN_QUAD_RGB="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/edit/scan-quad-rgb.pdf"
            QW_PDF_VIEW_EDIT_SCAN_DEWARP_GRAY="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/edit/scan-dewarp-gray.pdf"
            QW_PDF_VIEW_EDIT_RGB_GRAY="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/edit/rgb-and-gray.pdf")
        if(MSVC)
            target_compile_options(quirewise_pdf_view_edit_test PRIVATE /W4)
        else()
            target_compile_options(quirewise_pdf_view_edit_test PRIVATE
                -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes
                -Wmissing-prototypes)
        endif()
        add_test(NAME quirewise_pdf_view_edit_test
            COMMAND quirewise_pdf_view_edit_test)
    endif()
endif()
