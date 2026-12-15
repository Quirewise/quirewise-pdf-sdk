cmake_minimum_required(VERSION 3.21)
if(NOT DEFINED QUIREWISE_PDF_SDK_VERSION)
    include("${CMAKE_CURRENT_SOURCE_DIR}/../version.cmake")
endif()
project(QuirewisePdfRaster VERSION ${QUIREWISE_PDF_SDK_VERSION} LANGUAGES C)

# Quirewise PDF raster: RGBA8 consumer of the render display list (v1 subset).

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CTest)

option(QUIREWISE_PDF_RASTER_BUILD_SHARED "Build as a shared library" OFF)

if(QUIREWISE_PDF_RASTER_BUILD_SHARED)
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
if(NOT TARGET Quirewise::Jp2)
    if(QUIREWISE_JP2_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_JP2_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-jp2")
    else()
        find_package(QuirewiseJp2 CONFIG REQUIRED)
    endif()
endif()
if(NOT TARGET Quirewise::Jpeg)
    if(QUIREWISE_JPEG_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_JPEG_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-jpeg")
    else()
        find_package(QuirewiseJpeg CONFIG REQUIRED)
    endif()
endif()
if(NOT TARGET Quirewise::Jbig2)
    if(QUIREWISE_JBIG2_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_JBIG2_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-jbig2")
    else()
        find_package(QuirewiseJbig2 CONFIG REQUIRED)
    endif()
endif()
if(NOT TARGET Quirewise::Pdf)
    if(QUIREWISE_PDF_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_PDF_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-pdf")
    else()
        find_package(QuirewisePdf 0.17.0 CONFIG REQUIRED)
    endif()
endif()
if(NOT TARGET Quirewise::PdfView)
    if(QUIREWISE_PDF_VIEW_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_PDF_VIEW_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-pdf-view")
    else()
        find_package(QuirewisePdfView CONFIG REQUIRED)
    endif()
endif()
if(NOT TARGET Quirewise::PdfRender)
    if(QUIREWISE_PDF_RENDER_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_PDF_RENDER_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-pdf-render")
    else()
        find_package(QuirewisePdfRender CONFIG REQUIRED)
    endif()
endif()

add_library(quirewise_pdf_raster ${QW_LIBRARY_TYPE}
    src/pdf_raster.c
    src/pdf_raster_color.c
    src/pdf_raster_path.c
    src/pdf_raster_paint.c
    src/pdf_glyph_paint.c
    src/pdf_raster_diag.c
    src/pdf_raster_entry.c
    src/pdf_raster_plan.c
    src/pdf_raster_thumbnail.c
    src/pdf_raster_cancel.c)
add_library(Quirewise::PdfRaster ALIAS quirewise_pdf_raster)
set_target_properties(quirewise_pdf_raster PROPERTIES
    EXPORT_NAME PdfRaster
    OUTPUT_NAME quirewise_pdf_raster
    POSITION_INDEPENDENT_CODE ON
    C_STANDARD 11
    C_STANDARD_REQUIRED ON)
target_link_libraries(quirewise_pdf_raster
    PUBLIC Quirewise::Types Quirewise::Core Quirewise::Jpeg
           Quirewise::Jp2 Quirewise::Jbig2 Quirewise::Pdf Quirewise::PdfView
           Quirewise::PdfRender)
target_compile_features(quirewise_pdf_raster PUBLIC c_std_11)
target_include_directories(quirewise_pdf_raster
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
if(MSVC)
    target_compile_options(quirewise_pdf_raster PRIVATE /W4)
else()
    target_compile_options(quirewise_pdf_raster PRIVATE -Wall -Wextra -Wpedantic
        -Wshadow -Wstrict-prototypes -Wmissing-prototypes)
endif()
if(UNIX)
    target_link_libraries(quirewise_pdf_raster PUBLIC m)
endif()

install(TARGETS quirewise_pdf_raster EXPORT QuirewisePdfRasterTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT QuirewisePdfRasterTargets
    NAMESPACE Quirewise::
    FILE QuirewisePdfRasterTargets.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/QuirewisePdfRaster)
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/QuirewisePdfRasterConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewisePdfRasterConfig.cmake"
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/QuirewisePdfRaster)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewisePdfRasterConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewisePdfRasterConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewisePdfRasterConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/QuirewisePdfRaster)


option(QUIREWISE_PDF_RASTER_BUILD_TOOL "Build the pdfrasterdump golden tool" ON)
option(QUIREWISE_PDF_RASTER_BUILD_CONSUMER_EXAMPLE
       "Build the minimal native consumer example" ON)

if(QUIREWISE_PDF_RASTER_BUILD_TOOL)
    add_executable(pdfrasterdump tools/pdfrasterdump.c)
    target_compile_features(pdfrasterdump PRIVATE c_std_11)
    target_link_libraries(pdfrasterdump PRIVATE Quirewise::PdfRaster)
    if(MSVC)
        target_compile_options(pdfrasterdump PRIVATE /W4)
    else()
        target_compile_options(pdfrasterdump PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()

if(QUIREWISE_PDF_RASTER_BUILD_CONSUMER_EXAMPLE)
    add_executable(quirewise_native_consumer examples/native_consumer.c)
    target_compile_features(quirewise_native_consumer PRIVATE c_std_11)
    target_link_libraries(quirewise_native_consumer PRIVATE Quirewise::PdfRaster)
    if(MSVC)
        target_compile_options(quirewise_native_consumer PRIVATE /W4)
        target_compile_definitions(quirewise_native_consumer PRIVATE
            _CRT_SECURE_NO_WARNINGS)
    else()
        target_compile_options(quirewise_native_consumer PRIVATE -Wall -Wextra
            -Wpedantic)
    endif()
endif()

if(BUILD_TESTING)
    add_executable(quirewise_pdf_raster_test tests/pdf_raster_test.c)
    target_compile_features(quirewise_pdf_raster_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_raster_test PRIVATE Quirewise::PdfRaster)
    if(WIN32)
        # GetProcessMemoryInfo: the render-memory regression reads private bytes.
        target_link_libraries(quirewise_pdf_raster_test PRIVATE psapi)
    endif()
    if(MSVC)
        target_compile_options(quirewise_pdf_raster_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_raster_test PRIVATE -Wall -Wextra)
    endif()
    add_executable(quirewise_pdf_raster_fuzz_smoke tests/pdf_raster_fuzz_smoke.c)
    target_compile_features(quirewise_pdf_raster_fuzz_smoke PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_raster_fuzz_smoke PRIVATE Quirewise::PdfRaster)
    if(MSVC)
        target_compile_options(quirewise_pdf_raster_fuzz_smoke PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_raster_fuzz_smoke PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_raster_fuzz_smoke
        COMMAND quirewise_pdf_raster_fuzz_smoke)
    set_tests_properties(quirewise_pdf_raster_fuzz_smoke PROPERTIES
        ENVIRONMENT "QW_PDF_RASTER_FUZZ_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    add_test(NAME quirewise_pdf_raster_test COMMAND quirewise_pdf_raster_test)
    set_tests_properties(quirewise_pdf_raster_test PROPERTIES
        ENVIRONMENT "QW_PDF_RASTER_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    add_executable(quirewise_pdf_raster_layers_test
        tests/pdf_raster_layers_test.c)
    target_compile_features(quirewise_pdf_raster_layers_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_raster_layers_test PRIVATE
        Quirewise::PdfRaster)
    if(WIN32)
        # GetProcessMemoryInfo: the render-memory regression reads private bytes.
        target_link_libraries(quirewise_pdf_raster_layers_test PRIVATE psapi)
    endif()
    if(MSVC)
        target_compile_options(quirewise_pdf_raster_layers_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_raster_layers_test PRIVATE
            -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_raster_layers_test
        COMMAND quirewise_pdf_raster_layers_test)
    set_tests_properties(quirewise_pdf_raster_layers_test PROPERTIES
        ENVIRONMENT "QW_PDF_RASTER_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    add_executable(quirewise_pdf_raster_diagnostics_test
        tests/pdf_raster_diagnostics_test.c)
    target_compile_features(quirewise_pdf_raster_diagnostics_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_raster_diagnostics_test PRIVATE
        Quirewise::PdfRaster)
    if(WIN32)
        target_link_libraries(quirewise_pdf_raster_diagnostics_test PRIVATE psapi)
    endif()
    if(MSVC)
        target_compile_options(quirewise_pdf_raster_diagnostics_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_raster_diagnostics_test PRIVATE
            -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_raster_diagnostics_test
        COMMAND quirewise_pdf_raster_diagnostics_test)

    add_executable(quirewise_pdf_raster_purpose_test
        tests/pdf_raster_purpose_test.c)
    target_compile_features(quirewise_pdf_raster_purpose_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_raster_purpose_test
        PRIVATE Quirewise::PdfRaster)
    if(MSVC)
        target_compile_options(quirewise_pdf_raster_purpose_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_raster_purpose_test PRIVATE
            -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_raster_purpose_test
        COMMAND quirewise_pdf_raster_purpose_test)
    set_tests_properties(quirewise_pdf_raster_purpose_test PROPERTIES
        ENVIRONMENT
            "QW_PDF_PURPOSE_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/purpose;QW_PDF_RASTER_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    add_executable(quirewise_pdf_raster_region_test tests/pdf_raster_region_test.c)
    target_compile_features(quirewise_pdf_raster_region_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_raster_region_test PRIVATE Quirewise::PdfRaster)
    if(MSVC)
        target_compile_options(quirewise_pdf_raster_region_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_raster_region_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_raster_region_test
        COMMAND quirewise_pdf_raster_region_test)
    set_tests_properties(quirewise_pdf_raster_region_test PROPERTIES
        ENVIRONMENT "QW_PDF_RASTER_TMP_DIR=${CMAKE_CURRENT_BINARY_DIR}")
    if(TARGET quirewise_native_consumer)
        add_test(NAME quirewise_native_consumer
            COMMAND quirewise_native_consumer)
        add_test(NAME quirewise_native_consumer_encrypted
            COMMAND quirewise_native_consumer --encrypted
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf/encrypted-rc4.pdf")
    endif()

    add_executable(quirewise_pdf_raster_cancel_test tests/pdf_raster_cancel_test.c)
    target_compile_features(quirewise_pdf_raster_cancel_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_raster_cancel_test PRIVATE Quirewise::PdfRaster)
    if(WIN32)
        target_link_libraries(quirewise_pdf_raster_cancel_test PRIVATE psapi)
    endif()
    if(MSVC)
        target_compile_options(quirewise_pdf_raster_cancel_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_raster_cancel_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_raster_cancel_test
        COMMAND quirewise_pdf_raster_cancel_test)
    set_tests_properties(quirewise_pdf_raster_cancel_test PROPERTIES
        ENVIRONMENT "QW_PDF_RASTER_CANCEL_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/cancel;QW_PDF_RASTER_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    add_executable(quirewise_pdf_raster_cancel_stress tests/pdf_raster_cancel_stress.c)
    target_compile_features(quirewise_pdf_raster_cancel_stress PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_raster_cancel_stress PRIVATE Quirewise::PdfRaster)
    if(WIN32)
        target_link_libraries(quirewise_pdf_raster_cancel_stress PRIVATE psapi)
    endif()
    if(MSVC)
        target_compile_options(quirewise_pdf_raster_cancel_stress PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_raster_cancel_stress PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_raster_cancel_stress
        COMMAND quirewise_pdf_raster_cancel_stress --rounds 10)
    set_tests_properties(quirewise_pdf_raster_cancel_stress PROPERTIES
        ENVIRONMENT "QW_PDF_RASTER_CANCEL_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/cancel"
        TIMEOUT 300)

    add_executable(quirewise_pdf_raster_type1_test tests/pdf_raster_type1_test.c)
    target_compile_features(quirewise_pdf_raster_type1_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_raster_type1_test PRIVATE Quirewise::PdfRaster)
    if(MSVC)
        target_compile_options(quirewise_pdf_raster_type1_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_raster_type1_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_raster_type1_test
        COMMAND quirewise_pdf_raster_type1_test)
    set_tests_properties(quirewise_pdf_raster_type1_test PROPERTIES
        ENVIRONMENT "QW_PDF_RASTER_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")

    add_executable(quirewise_pdf_raster_font_test
        tests/pdf_raster_font_test.c)
    target_compile_features(quirewise_pdf_raster_font_test PRIVATE c_std_11)
    target_link_libraries(quirewise_pdf_raster_font_test PRIVATE
        Quirewise::PdfRaster)
    if(MSVC)
        target_compile_options(quirewise_pdf_raster_font_test PRIVATE /W4)
    else()
        target_compile_options(quirewise_pdf_raster_font_test PRIVATE
            -Wall -Wextra)
    endif()
    add_test(NAME quirewise_pdf_raster_font_test
        COMMAND quirewise_pdf_raster_font_test)
    set_tests_properties(quirewise_pdf_raster_font_test PROPERTIES
        ENVIRONMENT "QW_PDF_RASTER_DATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf")
    if(TARGET pdfrasterdump)
        find_package(Python3 COMPONENTS Interpreter QUIET)
        if(Python3_Interpreter_FOUND)
            add_test(NAME quirewise_pdf_raster_golden
                COMMAND "${Python3_EXECUTABLE}"
                        "${CMAKE_CURRENT_SOURCE_DIR}/tests/pdf_raster_golden.py"
                        "$<TARGET_FILE:pdfrasterdump>"
                        "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/pdf"
                        "${CMAKE_CURRENT_SOURCE_DIR}/tests/golden")
            add_test(NAME quirewise_pdf_raster_purpose_matrix
                COMMAND "${Python3_EXECUTABLE}"
                        "${CMAKE_CURRENT_SOURCE_DIR}/tests/pdf_raster_purpose_matrix.py"
                        "$<TARGET_FILE:pdfrasterdump>"
                        "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/purpose/matrix.json")
        else()
            message(STATUS "Python3 not found; quirewise_pdf_raster_golden is skipped")
        endif()
    endif()
endif()
