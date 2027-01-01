cmake_minimum_required(VERSION 3.21)

project(LibreXpress VERSION 0.1.1 LANGUAGES CXX)

if(MSVC)
    file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}" _pdffix_source_path)
    file(TO_CMAKE_PATH "${CMAKE_BINARY_DIR}" _pdffix_build_path)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The development machine has 16 GB RAM. Ninja parallelism alone does not
# serialize linkers, so define and attach explicit compile/link pools.
if(CMAKE_GENERATOR MATCHES "Ninja")
    set(CMAKE_JOB_POOLS "compile_pool=4;link_pool=1" CACHE STRING "Build resource pools")
    set(CMAKE_JOB_POOL_COMPILE compile_pool CACHE STRING "Compile pool")
    set(CMAKE_JOB_POOL_LINK link_pool CACHE STRING "Link pool")
endif()

option(PDFFIX_BUILD_APP "Build the Qt desktop application" ON)
option(PDFFIX_BUILD_TESTS "Build the Qt-free core tests" ON)
option(PDFFIX_USE_LCMS2 "Link LittleCMS 2 for Lab->sRGB swatches (else analytic fallback)" OFF)

# ---------------------------------------------------------------------------
# MuPDF (>= 1.25). See README.md for how to build it on Windows.
#
#   -DPDFFIX_MUPDF_ROOT=C:/src/mupdf            (folder that contains include/mupdf/fitz.h)
#   -DPDFFIX_MUPDF_LIB_DIR=C:/src/mupdf/platform/win32/x64/Release
#
# Without MuPDF the project still builds, but the engine reports
# "built without libmupdf" when a document is opened.
# ---------------------------------------------------------------------------
set(PDFFIX_MUPDF_ROOT "" CACHE PATH "MuPDF source/install root (contains include/mupdf/fitz.h)")
set(PDFFIX_MUPDF_LIB_DIR "" CACHE PATH "Folder with libmupdf.lib / libthirdparty.lib (or mupdf.lib)")
set(PDFFIX_MUPDF_LIB_NAMES "libmupdf;libharfbuzz;libtesseract;libmubarcode;libextract;libpkcs7;libthirdparty;libresources;libleptonica;libzxing;mupdf;mupdf-third"
    CACHE STRING "Library base names to link when found in PDFFIX_MUPDF_LIB_DIR")

set(PDFFIX_HAVE_MUPDF 0)
set(PDFFIX_MUPDF_LINK_LIBS "")
if(PDFFIX_MUPDF_ROOT AND EXISTS "${PDFFIX_MUPDF_ROOT}/include/mupdf/fitz.h")
    set(_search_dirs "${PDFFIX_MUPDF_LIB_DIR}" "${PDFFIX_MUPDF_ROOT}/lib")
    foreach(_name IN LISTS PDFFIX_MUPDF_LIB_NAMES)
        find_library(_mupdf_${_name} NAMES ${_name} PATHS ${_search_dirs} NO_DEFAULT_PATH)
        if(_mupdf_${_name} AND NOT "${_mupdf_${_name}}" IN_LIST PDFFIX_MUPDF_LINK_LIBS)
            list(APPEND PDFFIX_MUPDF_LINK_LIBS "${_mupdf_${_name}}")
        endif()
    endforeach()
    if(PDFFIX_MUPDF_LINK_LIBS)
        set(PDFFIX_HAVE_MUPDF 1)
        message(STATUS "pdffix: MuPDF libraries: ${PDFFIX_MUPDF_LINK_LIBS}")
    else()
        message(WARNING "pdffix: no MuPDF libraries found in '${PDFFIX_MUPDF_LIB_DIR}'. Building the stub engine.")
    endif()
else()
    message(WARNING "pdffix: PDFFIX_MUPDF_ROOT not set (or include/mupdf/fitz.h missing). Building the stub engine.")
endif()

# --- LittleCMS (optional) --------------------------------------------------
set(PDFFIX_HAVE_LCMS2 0)
if(PDFFIX_USE_LCMS2)
    find_path(PDFFIX_LCMS2_INCLUDE lcms2.h)
    find_library(PDFFIX_LCMS2_LIB NAMES lcms2 lcms)
    if(PDFFIX_LCMS2_INCLUDE AND PDFFIX_LCMS2_LIB)
        set(PDFFIX_HAVE_LCMS2 1)
        message(STATUS "pdffix: LittleCMS: ${PDFFIX_LCMS2_LIB}")
    else()
        message(WARNING "pdffix: PDFFIX_USE_LCMS2=ON but lcms2 was not found; using the analytic fallback.")
    endif()
endif()

# --- libtiff (Phase 8.2 print export) --------------------------------------
# Provisioned out of tree by scripts/provision_libtiff.bat (checksum + signature verified, static, /MD, LZW/PackBits/Deflate only, using
# MuPDF's zlib). Configuration NEVER downloads anything: without a root the TIFF export is compiled out and the app reports it unavailable.
# A root is only accepted together with the PROVENANCE.txt stamp the script writes.
set(PDFFIX_LIBTIFF_ROOT "" CACHE PATH "libtiff install prefix made by scripts/provision_libtiff.bat (include/tiffio.h, lib/tiff.lib, PROVENANCE.txt)")
set(PDFFIX_LIBTIFF_SOURCE_ROOT "" CACHE PATH "Optional source root used to remap libtiff diagnostic paths")
set(PDFFIX_LIBTIFF_EXPECTED_VERSION "4.7.2")
set(PDFFIX_LIBTIFF_EXPECTED_SHA256 "672bd7d10aee4606171afb864f3570b83340f6a33e2c186dc0512f7145ffdf6a")
set(PDFFIX_HAVE_LIBTIFF 0)
if(PDFFIX_LIBTIFF_ROOT)
    if(NOT PDFFIX_HAVE_MUPDF)
        message(FATAL_ERROR "pdffix: PDFFIX_LIBTIFF_ROOT needs MuPDF (libtiff uses MuPDF's zlib); configure MuPDF first.")
    endif()
    if(NOT EXISTS "${PDFFIX_LIBTIFF_ROOT}/PROVENANCE.txt")
        message(FATAL_ERROR "pdffix: ${PDFFIX_LIBTIFF_ROOT} has no PROVENANCE.txt. Only a libtiff produced by scripts/provision_libtiff.bat is accepted.")
    endif()
    file(STRINGS "${PDFFIX_LIBTIFF_ROOT}/PROVENANCE.txt" _prov)
    set(_ver_ok FALSE)
    set(_sha_ok FALSE)
    foreach(_l IN LISTS _prov)
        if(_l STREQUAL "libtiff_version=${PDFFIX_LIBTIFF_EXPECTED_VERSION}")
            set(_ver_ok TRUE)
        endif()
        if(_l STREQUAL "archive_sha256=${PDFFIX_LIBTIFF_EXPECTED_SHA256}")
            set(_sha_ok TRUE)
        endif()
        if(_l MATCHES "^signature=(.*)$")
            set(PDFFIX_LIBTIFF_SIGNATURE_STATUS "${CMAKE_MATCH_1}")
        endif()
    endforeach()
    if(NOT _ver_ok OR NOT _sha_ok)
        message(FATAL_ERROR "pdffix: ${PDFFIX_LIBTIFF_ROOT}/PROVENANCE.txt does not match the pinned libtiff ${PDFFIX_LIBTIFF_EXPECTED_VERSION} / SHA-256 ${PDFFIX_LIBTIFF_EXPECTED_SHA256}.")
    endif()
    if(NOT EXISTS "${PDFFIX_LIBTIFF_ROOT}/include/tiffio.h" OR NOT EXISTS "${PDFFIX_LIBTIFF_ROOT}/lib/tiff.lib")
        message(FATAL_ERROR "pdffix: libtiff headers/library missing under ${PDFFIX_LIBTIFF_ROOT}.")
    endif()
    set(PDFFIX_HAVE_LIBTIFF 1)
    message(STATUS "pdffix: libtiff ${PDFFIX_LIBTIFF_EXPECTED_VERSION} at ${PDFFIX_LIBTIFF_ROOT} (signature: ${PDFFIX_LIBTIFF_SIGNATURE_STATUS})")
else()
    message(STATUS "pdffix: PDFFIX_LIBTIFF_ROOT not set: TIFF export is DISABLED in this build (run scripts/provision_libtiff.bat). Nothing is downloaded.")
endif()

# --- core library (no Qt) ---------------------------------------------------
add_library(pdffix_core STATIC
    core/PdfSeparationEngine.cpp
    core/ColorManagement.cpp
    core/PlateCompositor.cpp
    core/CmykDisplay.cpp
    core/ObjectModel.cpp
    core/ObjectProperties.cpp
    core/InkComponentModel.cpp
    core/ObjectScanner.cpp
    core/ColorReplace.cpp
    core/SpotInkUse.cpp
    core/InkMerge.cpp
    core/PdfCompare.cpp
    core/LayoutMarks.cpp
    core/LayoutMarks.cpp
    core/StepRepeat.cpp
    core/Imposition.cpp
    core/GangLayout.cpp
    core/GangLayoutPdf.cpp
    core/SpotTintReplacement.cpp
    core/ColourReplacementEditorModel.cpp
    core/PageGeometry.cpp
    core/PageBoxes.cpp
    core/PdfPublication.cpp
    core/PdfInPlaceSave.cpp
    core/Preflight.cpp
    core/PreflightProfile.cpp
    core/PreflightReport.cpp
    core/PdfxCheck.cpp
    core/TextOutline.cpp
    core/SpotPlateCompare.cpp
    core/PlateRegionCompare.cpp
    core/Fixups.cpp
    core/BarcodeCheck.cpp
    core/PlateShape.cpp
    core/WhitePlate.cpp
    core/Trapping.cpp
    core/Bleed.cpp
    core/ImageGeometry.cpp
    core/ImageInspection.cpp
    core/Cancellation.cpp
    core/PreflightLimitEdit.cpp
    core/ImageIdentityAdapter.cpp
    core/ImageMetadataReader.cpp
    core/MupdfContext.cpp
    core/ImageInventory.cpp
    core/export/ExportTypes.cpp
    core/export/ExportValidation.cpp
    core/export/ExportGeometry.cpp
    core/export/ExportInk.cpp
    core/export/ExportPlanner.cpp
    core/export/Sha256.cpp
    core/export/ExportFileOps.cpp
    core/export/ExportFileOps_posix.cpp
    core/export/ExportOutputTransaction.cpp
    core/export/ExportSource.cpp
    core/export/ExportJob.cpp
    core/export/ExportManifest.cpp
    core/export/IccProfile.cpp
    core/export/ExportRasterizer.cpp
    core/export/TiffWriter.cpp
    core/export/TiffExportBackend.cpp
)
target_include_directories(pdffix_core PUBLIC core)
target_compile_definitions(pdffix_core PUBLIC
    PDFFIX_HAVE_MUPDF=${PDFFIX_HAVE_MUPDF}
    PDFFIX_HAVE_LIBTIFF=${PDFFIX_HAVE_LIBTIFF}
    PDFFIX_HAVE_LCMS2=${PDFFIX_HAVE_LCMS2}
)
find_package(Threads REQUIRED)
target_link_libraries(pdffix_core PUBLIC Threads::Threads)

if(PDFFIX_HAVE_MUPDF)
    target_include_directories(pdffix_core PUBLIC "${PDFFIX_MUPDF_ROOT}/include")
    target_link_libraries(pdffix_core PUBLIC ${PDFFIX_MUPDF_LINK_LIBS})
    # The barcode reader inside MuPDF. The defines must be those that libzxing was built with
    # (platform/win32/libzxing.vcxproj): with others its classes have another layout, and calls corrupt the memory.
    set(PDFFIX_ZXING_INCLUDE "${PDFFIX_MUPDF_ROOT}/thirdparty/zxing-cpp/core/src")
    set(PDFFIX_ZXING_DEFINES PDFFIX_HAVE_ZXING ZXING_HAS_CHAR8 ZXING_USE_ZINT ZXING_EXPERIMENTAL_API ZINT_NO_PNG)
    if(EXISTS "${PDFFIX_ZXING_INCLUDE}/ReadBarcode.h")
        set_source_files_properties(core/BarcodeCheck.cpp PROPERTIES
            INCLUDE_DIRECTORIES "${PDFFIX_ZXING_INCLUDE}" COMPILE_DEFINITIONS "${PDFFIX_ZXING_DEFINES}")
    endif()
endif()
if(PDFFIX_HAVE_LIBTIFF)
    target_include_directories(pdffix_core PUBLIC "${PDFFIX_LIBTIFF_ROOT}/include")
    target_link_libraries(pdffix_core PUBLIC "${PDFFIX_LIBTIFF_ROOT}/lib/tiff.lib")
endif()
if(PDFFIX_HAVE_LCMS2)
    target_include_directories(pdffix_core PUBLIC "${PDFFIX_LCMS2_INCLUDE}")
    target_link_libraries(pdffix_core PUBLIC "${PDFFIX_LCMS2_LIB}")
endif()

if(MSVC)
    # MSVC 19.44 requires deterministic mode for /pathmap. This maps source,
    # build, and dependency prefixes in __FILE__/debug records; the paired probe
    # is recorded in spikes/evidence/phase8_4b/STAGE_A_PATH_AUDIT_AND_REBUILD_PLAN.md.
    target_compile_options(pdffix_core PUBLIC
        /utf-8 /permissive-
        /experimental:deterministic
        "/pathmap:${_pdffix_source_path}=/_/librexpress"
        "/pathmap:${_pdffix_build_path}=/_/build")
    foreach(_path_var PDFFIX_MUPDF_ROOT PDFFIX_LIBTIFF_ROOT PDFFIX_LIBTIFF_SOURCE_ROOT)
        if(${_path_var})
            file(TO_CMAKE_PATH "${${_path_var}}" _pdffix_dependency_path)
            target_compile_options(pdffix_core PUBLIC
                "/pathmap:${_pdffix_dependency_path}=/_/dependency/${_path_var}")
        endif()
    endforeach()
    target_compile_definitions(pdffix_core PUBLIC _CRT_SECURE_NO_WARNINGS NOMINMAX)
endif()

# --- Explorer preview handler (no Qt) --------------------------------------
# docs/prepress/PREVIEW_HANDLER_SPEC.md. It compiles the two core sources it needs
# instead of linking pdffix_core, so the DLL stays small.
if(WIN32 AND MSVC AND PDFFIX_HAVE_MUPDF)
    set(PDFFIX_HAVE_PREVIEW 1)
    add_library(librexpress_preview SHARED
        shell/dllmain.cpp
        shell/PreviewHandler.cpp
        shell/PreviewRender.cpp
        shell/ThumbnailProvider.cpp
        shell/preview.def
        core/MupdfContext.cpp)
    target_include_directories(librexpress_preview PRIVATE shell core "${PDFFIX_MUPDF_ROOT}/include")
    target_link_libraries(librexpress_preview PRIVATE ${PDFFIX_MUPDF_LINK_LIBS} user32 gdi32 ole32)
    get_target_property(_pdffix_core_options pdffix_core COMPILE_OPTIONS)
    get_target_property(_pdffix_core_definitions pdffix_core COMPILE_DEFINITIONS)
    target_compile_options(librexpress_preview PRIVATE ${_pdffix_core_options})
    target_compile_definitions(librexpress_preview PRIVATE ${_pdffix_core_definitions} UNICODE _UNICODE)
    target_link_options(librexpress_preview PRIVATE "/PDBALTPATH:%_PDB%")
endif()

# --- tests ---------------------------------------------------------------
if(PDFFIX_BUILD_TESTS)
    enable_testing()
    add_executable(core_test core/tests/core_test.cpp)
    target_link_libraries(core_test PRIVATE pdffix_core)
    target_compile_definitions(core_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
    add_test(NAME core_test COMMAND core_test)
    if(PDFFIX_HAVE_PREVIEW)
        add_executable(preview_render_test core/tests/preview_render_test.cpp shell/PreviewRender.cpp)
        target_include_directories(preview_render_test PRIVATE shell)
        target_link_libraries(preview_render_test PRIVATE pdffix_core)
        target_compile_definitions(preview_render_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
        add_test(NAME preview_render_test COMMAND preview_render_test)

        add_executable(preview_handler_test core/tests/preview_handler_test.cpp)
        target_include_directories(preview_handler_test PRIVATE shell)
        target_link_libraries(preview_handler_test PRIVATE user32 gdi32 ole32)
        target_compile_definitions(preview_handler_test PRIVATE UNICODE _UNICODE NOMINMAX
            PDFFIX_PREVIEW_DLL=L"$<TARGET_FILE:librexpress_preview>")
        add_dependencies(preview_handler_test librexpress_preview)
        add_test(NAME preview_handler_test COMMAND preview_handler_test)
    endif()
    if(WIN32)
        add_executable(in_place_save_test core/tests/in_place_save_test.cpp)
        target_link_libraries(in_place_save_test PRIVATE pdffix_core)
        add_test(NAME in_place_save_test COMMAND in_place_save_test)
    endif()
    add_executable(oe1_properties_test core/tests/oe1_properties_test.cpp)
    target_link_libraries(oe1_properties_test PRIVATE pdffix_core)
    target_compile_definitions(oe1_properties_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
    add_test(NAME oe1_properties_test COMMAND oe1_properties_test)
    add_executable(ink_component_model_test core/tests/ink_component_model_test.cpp)
    target_link_libraries(ink_component_model_test PRIVATE pdffix_core)
    add_test(NAME ink_component_model_test COMMAND ink_component_model_test)
    add_executable(ink_component_scanner_test core/tests/ink_component_scanner_test.cpp)
    target_link_libraries(ink_component_scanner_test PRIVATE pdffix_core)
    target_compile_definitions(ink_component_scanner_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
    add_test(NAME ink_component_scanner_test COMMAND ink_component_scanner_test)
    add_executable(oe3_replacement_test core/tests/oe3_replacement_test.cpp)
    target_link_libraries(oe3_replacement_test PRIVATE pdffix_core)
    add_test(NAME oe3_replacement_test COMMAND oe3_replacement_test)
    if(PDFFIX_HAVE_MUPDF)
        add_executable(spot_to_cmyk_test core/tests/spot_to_cmyk_test.cpp)
        target_link_libraries(spot_to_cmyk_test PRIVATE pdffix_core)
        add_test(NAME spot_to_cmyk_test COMMAND spot_to_cmyk_test)
        add_executable(pdfx_check_test core/tests/pdfx_check_test.cpp)
        target_link_libraries(pdfx_check_test PRIVATE pdffix_core)
        add_test(NAME pdfx_check_test COMMAND pdfx_check_test)
        add_executable(ink_merge_test core/tests/ink_merge_test.cpp)
        target_link_libraries(ink_merge_test PRIVATE pdffix_core)
        target_compile_definitions(ink_merge_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
        add_test(NAME ink_merge_test COMMAND ink_merge_test)
        # The same code with a wrong tint formula. These builds pass only when the table test (IM-14) fails.
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS core/InkMerge.cpp)
        file(READ core/InkMerge.cpp PDFFIX_INK_MERGE_SOURCE)
        foreach(mutant IN ITEMS add max)
            if(mutant STREQUAL "add")
                set(wrong_formula "return std::min(1.0, a + b);")
            else()
                set(wrong_formula "return std::max(a, b);")
            endif()
            string(REPLACE "return 1.0 - (1.0 - a) * (1.0 - b);" "${wrong_formula}" mutated "${PDFFIX_INK_MERGE_SOURCE}")
            if(mutated STREQUAL PDFFIX_INK_MERGE_SOURCE)
                message(FATAL_ERROR "The ink merge formula was not found in core/InkMerge.cpp")
            endif()
            file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/ink_merge_${mutant}/InkMerge.cpp CONTENT "${mutated}" @ONLY)
            add_executable(ink_merge_mutation_${mutant}_test core/tests/ink_merge_test.cpp
                ${CMAKE_CURRENT_BINARY_DIR}/ink_merge_${mutant}/InkMerge.cpp)
            target_link_libraries(ink_merge_mutation_${mutant}_test PRIVATE pdffix_core)
            target_compile_definitions(ink_merge_mutation_${mutant}_test PRIVATE INK_MERGE_MUTANT
                PDFFIX_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
            add_test(NAME ink_merge_mutation_${mutant}_test COMMAND ink_merge_mutation_${mutant}_test)
        endforeach()
        add_executable(step_repeat_test core/tests/step_repeat_test.cpp)
        target_link_libraries(step_repeat_test PRIVATE pdffix_core)
        target_compile_definitions(step_repeat_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
        add_test(NAME step_repeat_test COMMAND step_repeat_test)
        add_executable(step_repeat_2a_test core/tests/step_repeat_2a_test.cpp)
        target_link_libraries(step_repeat_2a_test PRIVATE pdffix_core)
        target_compile_definitions(step_repeat_2a_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
        add_test(NAME step_repeat_2a_test COMMAND step_repeat_2a_test)
        add_executable(gang_layout_test core/tests/gang_layout_test.cpp)
        target_link_libraries(gang_layout_test PRIVATE pdffix_core)
        foreach(part IN ITEMS lanes against_all media refusals bleed random same damaged speed)
            add_test(NAME gang_layout_${part}_test COMMAND gang_layout_test ${part})
        endforeach()
        add_executable(gang_layout_pdf_test core/tests/gang_layout_pdf_test.cpp)
        target_link_libraries(gang_layout_pdf_test PRIVATE pdffix_core)
        target_compile_definitions(gang_layout_pdf_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
        foreach(part IN ITEMS artwork distortion safety damaged)
            add_test(NAME gang_layout_pdf_${part}_test COMMAND gang_layout_pdf_test ${part})
        endforeach()
        # The same for GangLayoutPdf.cpp: the check must compare the plates.
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS core/GangLayoutPdf.cpp)
        file(READ core/GangLayoutPdf.cpp PDFFIX_GANG_PDF_SOURCE)
        set(right "if (!difference.empty()) throw")
        string(REPLACE "${right}" "if (difference.empty() && !difference.empty()) throw" mutated "${PDFFIX_GANG_PDF_SOURCE}")
        if(mutated STREQUAL PDFFIX_GANG_PDF_SOURCE)
            message(FATAL_ERROR "The code to change was not found in core/GangLayoutPdf.cpp")
        endif()
        file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/gang_layout_plates_ignored/GangLayoutPdf.cpp CONTENT "${mutated}" @ONLY)
        add_executable(gang_layout_mutation_plates_ignored_test core/tests/gang_layout_pdf_test.cpp
            ${CMAKE_CURRENT_BINARY_DIR}/gang_layout_plates_ignored/GangLayoutPdf.cpp)
        target_link_libraries(gang_layout_mutation_plates_ignored_test PRIVATE pdffix_core)
        target_compile_definitions(gang_layout_mutation_plates_ignored_test PRIVATE GANG_LAYOUT_MUTANT
            PDFFIX_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
        add_test(NAME gang_layout_mutation_plates_ignored_test COMMAND gang_layout_mutation_plates_ignored_test damaged)
        # Mistakes put into GangLayout.cpp on purpose. The named part must notice each one.
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS core/GangLayout.cpp)
        file(READ core/GangLayout.cpp PDFFIX_GANG_LAYOUT_SOURCE)
        foreach(mutant IN ITEMS rounded_down gap_ignored wrong_size overlapping_bleed)
            if(mutant STREQUAL "rounded_down")
                set(part lanes)
                set(right "return (a + b - 1) / b")
                set(wrong "return a / b > 0 ? a / b : 1")
            elseif(mutant STREQUAL "gap_ignored")
                set(part lanes)
                set(right "(size.h + o.gapAroundPt))")
                set(wrong "size.h)")
            elseif(mutant STREQUAL "wrong_size")
                set(part lanes)
                set(right "return rotation % 180 ? Size{h, w}")
                set(wrong "return rotation % 360 == 90 ? Size{h, w}")
            else()
                set(part bleed)
                set(right "const double half = std::max(0.0, axis ? around : across) / 2")
                set(wrong "const double half = o.bleedPt")
            endif()
            string(REPLACE "${right}" "${wrong}" mutated "${PDFFIX_GANG_LAYOUT_SOURCE}")
            if(mutated STREQUAL PDFFIX_GANG_LAYOUT_SOURCE)
                message(FATAL_ERROR "The code to change for ${mutant} was not found in core/GangLayout.cpp")
            endif()
            file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/gang_layout_${mutant}/GangLayout.cpp CONTENT "${mutated}" @ONLY)
            add_executable(gang_layout_mutation_${mutant}_test core/tests/gang_layout_test.cpp
                ${CMAKE_CURRENT_BINARY_DIR}/gang_layout_${mutant}/GangLayout.cpp)
            target_link_libraries(gang_layout_mutation_${mutant}_test PRIVATE pdffix_core)
            target_compile_definitions(gang_layout_mutation_${mutant}_test PRIVATE GANG_LAYOUT_MUTANT)
            add_test(NAME gang_layout_mutation_${mutant}_test COMMAND gang_layout_mutation_${mutant}_test ${part})
        endforeach()
        add_executable(imposition_test core/tests/imposition_test.cpp)
        target_link_libraries(imposition_test PRIVATE pdffix_core)
        target_compile_definitions(imposition_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
        foreach(part IN ITEMS lists planning sides artwork backs kinds safety damaged speed touching busy)  # can run at the same time
            add_test(NAME imposition_${part}_test COMMAND imposition_test ${part})
        endforeach()
        # Mistakes put into Imposition.cpp on purpose. The named test must notice each one.
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS core/Imposition.cpp)
        file(READ core/Imposition.cpp PDFFIX_IMPOSITION_SOURCE)
        foreach(mutant IN ITEMS turned_wrong overlapping_bleed borrowed_wrong group_ignored plates_ignored marks_on_bleed
                backs_not_mirrored backs_upside_down booklet_wrong_page fold_cut two_grids)
            if(mutant STREQUAL "turned_wrong")
                set(part artwork)
                set(noticed_by "IM-10")
                set(right "p->rotation, p->scale, o.sheetHeightPt")
                set(wrong "p->rotation == 270 ? 90 : p->rotation, p->scale, o.sheetHeightPt")
            elseif(mutant STREQUAL "overlapping_bleed")
                set(part planning)
                set(noticed_by "IM-03")
                set(right "bleedAcross = std::min(o.bleedPt, o.gutterAcrossPt / 2)")
                set(wrong "bleedAcross = o.bleedPt")
            elseif(mutant STREQUAL "borrowed_wrong")
                set(part kinds)
                set(noticed_by "IM-17")
                set(right "if (!ResourceWalk(shared, &lent).run()) alone")
                set(wrong "if (!ResourceWalk(shared).run()) alone")
            elseif(mutant STREQUAL "group_ignored")
                set(part kinds)
                set(noticed_by "IM-15")
                set(right "if (page.groupText == first->groupText) continue")
                set(wrong "if (page.groupText != first->groupText) continue")
            elseif(mutant STREQUAL "backs_not_mirrored")
                set(part sides)
                set(noticed_by "IM-30")
                set(right "else back.column = o.columns - 1 - front.column")
                set(wrong "else back.column = front.column")
            elseif(mutant STREQUAL "backs_upside_down")
                set(part sides)
                set(noticed_by "IM-30")
                set(right "(tumbled ? 540 : 360)")
                set(wrong "(tumbled ? 360 : 360)")
            elseif(mutant STREQUAL "booklet_wrong_page")
                set(part sides)
                set(noticed_by "IM-31")
                set(right "page(total - 2 * k - 1), page(total - 2 * k - 2)")
                set(wrong "page(total - 2 * k - 2), page(total - 2 * k - 1)")
            elseif(mutant STREQUAL "two_grids")
                set(part busy)
                set(noticed_by "IM-24")
                set(right "{0.4, 0.7, 0.2, 0.55, 0.85, 0.1}")
                set(wrong "{0.4}")
            elseif(mutant STREQUAL "fold_cut")
                set(part sides)
                set(noticed_by "IM-32")
                set(right "if (!cells.foldAfter(i)) out.at")
                set(wrong "out.at")
            elseif(mutant STREQUAL "plates_ignored")
                set(part damaged)
                set(noticed_by "mutations")
                set(right "if (!difference.empty()) throw")
                set(wrong "if (difference.empty() && !difference.empty()) throw")
            else()
                set(part planning)
                set(noticed_by "IM-06")
                set(right "if (marks.offsetPt < o.bleedPt - kSamePt)")
                set(wrong "if (marks.offsetPt < 0)")
            endif()
            string(REPLACE "${right}" "${wrong}" mutated "${PDFFIX_IMPOSITION_SOURCE}")
            if(mutated STREQUAL PDFFIX_IMPOSITION_SOURCE)
                message(FATAL_ERROR "The code to change for ${mutant} was not found in core/Imposition.cpp")
            endif()
            file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/imposition_${mutant}/Imposition.cpp CONTENT "${mutated}" @ONLY)
            add_executable(imposition_mutation_${mutant}_test core/tests/imposition_test.cpp
                ${CMAKE_CURRENT_BINARY_DIR}/imposition_${mutant}/Imposition.cpp)
            target_link_libraries(imposition_mutation_${mutant}_test PRIVATE pdffix_core)
            target_compile_definitions(imposition_mutation_${mutant}_test PRIVATE IMPOSITION_MUTANT="${noticed_by}"
                IMPOSITION_PART=${part} PDFFIX_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
            add_test(NAME imposition_mutation_${mutant}_test COMMAND imposition_mutation_${mutant}_test)
        endforeach()
        add_executable(white_plate_test core/tests/white_plate_test.cpp)
        target_link_libraries(white_plate_test PRIVATE pdffix_core)
        target_compile_definitions(white_plate_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
        add_test(NAME white_plate_test COMMAND white_plate_test)
        foreach(part IN ITEMS 0 1 2 3)
            add_test(NAME white_plate_corpus_${part}_test COMMAND white_plate_test --corpus ${part} 4)
        endforeach()
        # Mistakes put into WhitePlate.cpp on purpose (spec section 11). The named test must notice each one.
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS core/WhitePlate.cpp)
        file(READ core/WhitePlate.cpp PDFFIX_WHITE_SOURCE)
        foreach(mutant IN ITEMS white_first overprint_off half_shrink moved_white small_parts_silent white_objects_ignored)
            if(mutant STREQUAL "white_first")
                set(part inksAndWhiteObjects)
                set(noticed_by "WP-04")
                set(right "const bool drawWhiteLast = true;")
                set(wrong "const bool drawWhiteLast = false;")
            elseif(mutant STREQUAL "overprint_off")
                set(part inksAndWhiteObjects)
                set(noticed_by "WP-04")
                set(right "pdf_dict_put_bool(ctx, gs, PDF_NAME(op), 1);")
                set(wrong "pdf_dict_put_bool(ctx, gs, PDF_NAME(op), 0);")
            elseif(mutant STREQUAL "half_shrink")
                set(part coreBoxAndShrink)
                set(noticed_by "WP-01")
                set(right "const double shrinkPx = o.shrinkMm * kPtPerMm * scale;")
                set(wrong "const double shrinkPx = 0.5 * o.shrinkMm * kPtPerMm * scale;")
            elseif(mutant STREQUAL "moved_white")
                set(part coreBoxAndShrink)
                set(noticed_by "WP-01")
                set(right "pt.x = area[0] + pt.x / scale;")
                set(wrong "pt.x = area[0] + pt.x / scale + 0.2 * kPtPerMm;")
            elseif(mutant STREQUAL "small_parts_silent")
                set(part inksAndWhiteObjects)
                set(noticed_by "WP-10")
                set(right "if (!lost.empty()) {")
                set(wrong "if (false && !lost.empty()) {")
            else()
                set(part inksAndWhiteObjects)
                set(noticed_by "WP-08")
                set(right "if (o.includeWhiteObjects) {")
                set(wrong "if (false && o.includeWhiteObjects) {")
            endif()
            string(REPLACE "${right}" "${wrong}" mutated "${PDFFIX_WHITE_SOURCE}")
            if(mutated STREQUAL PDFFIX_WHITE_SOURCE)
                message(FATAL_ERROR "The code to change for ${mutant} was not found in core/WhitePlate.cpp")
            endif()
            set(mutated_file ${CMAKE_CURRENT_BINARY_DIR}/white_${mutant}/WhitePlate.cpp)
            file(CONFIGURE OUTPUT ${mutated_file} CONTENT "${mutated}" @ONLY)
            add_executable(white_mutation_${mutant}_test core/tests/white_plate_test.cpp ${mutated_file})
            target_link_libraries(white_mutation_${mutant}_test PRIVATE pdffix_core)
            target_compile_definitions(white_mutation_${mutant}_test PRIVATE WHITE_MUTANT="${noticed_by}" WHITE_PART=${part}
                PDFFIX_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
            add_test(NAME white_mutation_${mutant}_test COMMAND white_mutation_${mutant}_test)
        endforeach()
        add_executable(trapping_test core/tests/trapping_test.cpp)
        target_link_libraries(trapping_test PRIVATE pdffix_core)
        target_compile_definitions(trapping_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
        add_test(NAME trapping_test COMMAND trapping_test)
        add_executable(crop_pages_test core/tests/crop_pages_test.cpp)
        target_link_libraries(crop_pages_test PRIVATE pdffix_core)
        add_test(NAME crop_pages_test COMMAND crop_pages_test)
        add_executable(barcode_check_test core/tests/barcode_check_test.cpp)
        target_link_libraries(barcode_check_test PRIVATE pdffix_core)
        foreach(part IN ITEMS rules kinds colours sizes inks readings places)  # can run at the same time
            add_test(NAME barcode_check_${part}_test COMMAND barcode_check_test ${part})
        endforeach()
        # Mistakes put into BarcodeCheck.cpp on purpose. The named test must notice each one.
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS core/BarcodeCheck.cpp)
        file(READ core/BarcodeCheck.cpp PDFFIX_BARCODE_SOURCE)
        foreach(mutant IN ITEMS red_is_dark edges_ignored quiet_sides quiet_limit)
            if(mutant STREQUAL "red_is_dark")
                set(part colours)
                set(noticed_by "BC-03")
                set(right "? takesRed(plane) : 1) / 255.f")
                set(wrong "? 1 : 1) / 255.f")
            elseif(mutant STREQUAL "edges_ignored")
                set(part wrongReadings)
                set(noticed_by "BC-12")
                set(right "double smallest = 0.25")
                set(wrong "double smallest = 25")
            elseif(mutant STREQUAL "quiet_sides")
                set(part rules)
                set(noticed_by "BC-09")
                set(right "quiet(code.left, needLeft,")
                set(wrong "quiet(code.right, needLeft,")
            else()
                set(part rules)
                set(noticed_by "BC-09")
                set(right "wideLeft ? 11 :")
                set(wrong "wideLeft ? 10 :")
            endif()
            string(REPLACE "${right}" "${wrong}" mutated "${PDFFIX_BARCODE_SOURCE}")
            if(mutated STREQUAL PDFFIX_BARCODE_SOURCE)
                message(FATAL_ERROR "The code to change for ${mutant} was not found in core/BarcodeCheck.cpp")
            endif()
            set(mutated_file ${CMAKE_CURRENT_BINARY_DIR}/barcode_${mutant}/BarcodeCheck.cpp)
            file(CONFIGURE OUTPUT ${mutated_file} CONTENT "${mutated}" @ONLY)
            set_source_files_properties(${mutated_file} PROPERTIES
                INCLUDE_DIRECTORIES "${PDFFIX_ZXING_INCLUDE}" COMPILE_DEFINITIONS "${PDFFIX_ZXING_DEFINES}")
            add_executable(barcode_mutation_${mutant}_test core/tests/barcode_check_test.cpp ${mutated_file})
            target_link_libraries(barcode_mutation_${mutant}_test PRIVATE pdffix_core)
            target_compile_definitions(barcode_mutation_${mutant}_test PRIVATE BARCODE_MUTANT="${noticed_by}" BARCODE_PART=${part})
            add_test(NAME barcode_mutation_${mutant}_test COMMAND barcode_mutation_${mutant}_test)
        endforeach()
        add_executable(layout_marks_test core/tests/layout_marks_test.cpp)
        target_link_libraries(layout_marks_test PRIVATE pdffix_core)
        target_compile_definitions(layout_marks_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
        add_test(NAME layout_marks_test COMMAND layout_marks_test)
        # Mistakes put into the marks and the distortion on purpose. The named test must notice each one.
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS core/LayoutMarks.cpp)
        foreach(mutant IN ITEMS double_height marks_unchecked margin_unchecked twice unused_ink wrong_ink no_distance)
            if(mutant STREQUAL "double_height")
                set(part marks)
                set(noticed_by "MD-08")
                set(file StepRepeat)
                set(right "static_cast<float>(scale), out, &error, RenderUsage::Print, &contentErrors, 1 / factor)")
                set(wrong "static_cast<float>(scale), out, &error, RenderUsage::Print, &contentErrors, 1)")
            elseif(mutant STREQUAL "marks_unchecked")
                set(part damagedLayouts)
                set(noticed_by "mutations")
                set(file StepRepeat)
                set(right "    checkMarks(*made.front(), o, plan, cancel);")
                set(wrong "")
            elseif(mutant STREQUAL "margin_unchecked")
                set(part damagedLayouts)
                set(noticed_by "mutations")
                set(file StepRepeat)
                set(right "drawing.compare(drawing.size() - after.size(), after.size(), after) != 0")
                set(wrong "false")
            elseif(mutant STREQUAL "twice")
                set(part distortion)
                set(noticed_by "MD-07")
                set(file StepRepeat)
                set(right "if (before < 1 && o.heightFactor < 1)")
                set(wrong "if (before < 0)")
            elseif(mutant STREQUAL "unused_ink")
                set(part marks)
                set(noticed_by "MD-09")
                set(file StepRepeat)
                set(right "if (std::find(inks.begin(), inks.end(), ink) == inks.end())")
                set(wrong "if (inks.empty())")
            elseif(mutant STREQUAL "wrong_ink")
                set(part marks)
                set(noticed_by "MD-08")
                set(file LayoutMarks)
                set(right "process[ink.kind] = tint;")
                set(wrong "process[(ink.kind + 1) % 4] = tint;")
            else()
                set(part planning)
                set(noticed_by "MD-14")
                set(file LayoutMarks)
                set(right "double y = kLayoutMarkClearPt;")
                set(wrong "double y = 0;")
            endif()
            file(READ core/${file}.cpp unchanged)
            string(REPLACE "${right}" "${wrong}" mutated "${unchanged}")
            if(mutated STREQUAL unchanged)
                message(FATAL_ERROR "The code to change for ${mutant} was not found in core/${file}.cpp")
            endif()
            file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/layout_marks_${mutant}/${file}.cpp CONTENT "${mutated}" @ONLY)
            add_executable(layout_marks_mutation_${mutant}_test core/tests/layout_marks_test.cpp
                ${CMAKE_CURRENT_BINARY_DIR}/layout_marks_${mutant}/${file}.cpp)
            target_link_libraries(layout_marks_mutation_${mutant}_test PRIVATE pdffix_core)
            target_compile_definitions(layout_marks_mutation_${mutant}_test PRIVATE LAYOUT_MARKS_MUTANT="${noticed_by}"
                LAYOUT_MARKS_PART=${part} PDFFIX_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
            add_test(NAME layout_marks_mutation_${mutant}_test COMMAND layout_marks_mutation_${mutant}_test)
        endforeach()
        # Mistakes put into StepRepeat.cpp on purpose. The named test must notice each one.
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS core/StepRepeat.cpp)
        file(READ core/StepRepeat.cpp PDFFIX_STEP_REPEAT_SOURCE)
        foreach(mutant IN ITEMS turned_wrong overlapping_bleed no_group patterns plates_ignored bleed_unchecked one_grid)
            if(mutant STREQUAL "turned_wrong")
                set(part artwork)
                set(noticed_by "SR-03")
                set(right "if (o.rotation == 270) turn = {0, -1, 1, 0, 0, 0}")
                set(wrong "if (o.rotation == 270) turn = {0, 1, -1, 0, 0, 0}")
            elseif(mutant STREQUAL "overlapping_bleed")
                set(part arithmetic)
                set(noticed_by "SR-06")
                set(right "across = std::min(o.bleedPt, o.gapAcrossPt / 2)")
                set(wrong "across = o.bleedPt")
            elseif(mutant STREQUAL "no_group")
                set(part artworkKinds)
                set(noticed_by "SR-11")
                set(right "pdf_dict_put_drop(ctx, page, PDF_NAME(Group), ")
                set(wrong "pdf_dict_put_drop(ctx, page, PDF_NAME(Metadata), ")
            elseif(mutant STREQUAL "patterns")
                set(part artworkKinds)
                set(noticed_by "SR-15")
                set(right "if (pattern) throw")
                set(wrong "if (pattern && !pattern) throw")
            elseif(mutant STREQUAL "plates_ignored")
                set(part damagedLayouts)
                set(noticed_by "mutations")
                set(right "if (!real) continue")
                set(wrong "if (real || !real) continue")
            elseif(mutant STREQUAL "bleed_unchecked")
                set(part damagedLayouts)
                set(noticed_by "mutations")
                set(right "std::min(heightPt, copy.clipPt[3] - top)")
                set(wrong "std::min(heightPt, copy.labelPt[3] - top)")
            else()
                set(part speed)
                set(noticed_by "SR-18")
                set(right "if (!real) continue")
                set(wrong "if (a.areas.empty() && !real) continue")
            endif()
            string(REPLACE "${right}" "${wrong}" mutated "${PDFFIX_STEP_REPEAT_SOURCE}")
            if(mutated STREQUAL PDFFIX_STEP_REPEAT_SOURCE)
                message(FATAL_ERROR "The code to change for ${mutant} was not found in core/StepRepeat.cpp")
            endif()
            file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/step_repeat_${mutant}/StepRepeat.cpp CONTENT "${mutated}" @ONLY)
            add_executable(step_repeat_mutation_${mutant}_test core/tests/step_repeat_test.cpp
                ${CMAKE_CURRENT_BINARY_DIR}/step_repeat_${mutant}/StepRepeat.cpp)
            target_link_libraries(step_repeat_mutation_${mutant}_test PRIVATE pdffix_core)
            target_compile_definitions(step_repeat_mutation_${mutant}_test PRIVATE STEP_REPEAT_MUTANT="${noticed_by}"
                STEP_REPEAT_PART=${part} PDFFIX_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
            add_test(NAME step_repeat_mutation_${mutant}_test COMMAND step_repeat_mutation_${mutant}_test)
        endforeach()
        add_executable(pdf_compare_test core/tests/pdf_compare_test.cpp)
        target_link_libraries(pdf_compare_test PRIVATE pdffix_core)
        target_compile_definitions(pdf_compare_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
        add_test(NAME pdf_compare_test COMMAND pdf_compare_test)
        # The same code with one deliberate mistake each. These builds pass only when the named test fails.
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS core/PdfCompare.cpp)
        file(READ core/PdfCompare.cpp PDFFIX_COMPARE_SOURCE)
        foreach(mutant IN ITEMS one_direction by_position no_margin draw_failure)
            if(mutant STREQUAL "one_direction")
                set(noticed_by "PC-06")
                set(right " && nearRange(c, w, h, x, y, rowR[x], allowed_)")
                set(wrong "")
            elseif(mutant STREQUAL "by_position")
                set(noticed_by "PC-04")
                set(right "ink.kind == p.kind && (p.kind != kInkSpot || ink.name == p.name)")
                set(wrong "&ink - inks.data() == static_cast<std::ptrdiff_t>(i)")
            elseif(mutant STREQUAL "no_margin")
                set(noticed_by "PC-16")
                set(right "kMarginPx = 1")
                set(wrong "kMarginPx = 0")
            else()
                set(noticed_by "PC-17")
                set(right "if (contentErrors > 0)")
                set(wrong "if (contentErrors < 0)")
            endif()
            string(REPLACE "${right}" "${wrong}" mutated "${PDFFIX_COMPARE_SOURCE}")
            if(mutated STREQUAL PDFFIX_COMPARE_SOURCE)
                message(FATAL_ERROR "The code to change for ${mutant} was not found in core/PdfCompare.cpp")
            endif()
            file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/pdf_compare_${mutant}/PdfCompare.cpp CONTENT "${mutated}" @ONLY)
            add_executable(pdf_compare_mutation_${mutant}_test core/tests/pdf_compare_test.cpp
                ${CMAKE_CURRENT_BINARY_DIR}/pdf_compare_${mutant}/PdfCompare.cpp)
            target_link_libraries(pdf_compare_mutation_${mutant}_test PRIVATE pdffix_core)
            target_compile_definitions(pdf_compare_mutation_${mutant}_test PRIVATE PDF_COMPARE_MUTANT="${noticed_by}"
                PDFFIX_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
            add_test(NAME pdf_compare_mutation_${mutant}_test COMMAND pdf_compare_mutation_${mutant}_test)
        endforeach()
        add_executable(oe3a_restricted_test core/tests/oe3a_restricted_test.cpp)
        target_link_libraries(oe3a_restricted_test PRIVATE pdffix_core)
        add_test(NAME oe3a_restricted_test COMMAND oe3a_restricted_test)
        # QR-1A (review C1): blend-mode metadata runs hostile cases in child processes (CreateProcess: Windows only).
        if(WIN32)
            add_executable(quality_c1_blend_test core/tests/quality_c1_blend_test.cpp)
            target_link_libraries(quality_c1_blend_test PRIVATE pdffix_core)
            add_test(NAME quality_c1_blend_test COMMAND quality_c1_blend_test)
            set_tests_properties(quality_c1_blend_test PROPERTIES TIMEOUT 400)
        endif()
        add_executable(quality_qr1_core_test core/tests/quality_qr1_core_test.cpp)
        target_link_libraries(quality_qr1_core_test PRIVATE pdffix_core)
        add_test(NAME quality_qr1_core_test COMMAND quality_qr1_core_test)
        set_tests_properties(quality_qr1_core_test PROPERTIES TIMEOUT 120)
        add_executable(quality_qr2_core_test core/tests/quality_qr2_core_test.cpp)
        target_link_libraries(quality_qr2_core_test PRIVATE pdffix_core)
        target_compile_definitions(quality_qr2_core_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
        add_test(NAME quality_qr2_core_test COMMAND quality_qr2_core_test)
        set_tests_properties(quality_qr2_core_test PROPERTIES TIMEOUT 180)
        add_executable(quality_qr3_core_test core/tests/quality_qr3_core_test.cpp)
        target_link_libraries(quality_qr3_core_test PRIVATE pdffix_core)
        add_test(NAME quality_qr3_core_test COMMAND quality_qr3_core_test)
        set_tests_properties(quality_qr3_core_test PROPERTIES TIMEOUT 180)
        add_executable(quality_qr4_core_test core/tests/quality_qr4_core_test.cpp)
        target_link_libraries(quality_qr4_core_test PRIVATE pdffix_core)
        add_test(NAME quality_qr4_core_test COMMAND quality_qr4_core_test)
        set_tests_properties(quality_qr4_core_test PROPERTIES TIMEOUT 180)

        if(PDFFIX_HAVE_LIBTIFF)  # writes TIFF output: needs the provisioned libtiff
            add_executable(quality_qr5_core_test core/tests/quality_qr5_core_test.cpp)
            target_link_libraries(quality_qr5_core_test PRIVATE pdffix_core)
            add_test(NAME quality_qr5_core_test COMMAND quality_qr5_core_test)
            set_tests_properties(quality_qr5_core_test PROPERTIES TIMEOUT 180)
        else()
            message(STATUS "pdffix: quality_qr5_core_test NOT registered (needs libtiff; run scripts/provision_libtiff.bat)")
        endif()

        add_executable(quality_qr6_core_test core/tests/quality_qr6_core_test.cpp)
        target_link_libraries(quality_qr6_core_test PRIVATE pdffix_core)
        add_test(NAME quality_qr6_core_test COMMAND quality_qr6_core_test)
        set_tests_properties(quality_qr6_core_test PROPERTIES TIMEOUT 180)
        add_executable(preflight_silent_miss_test core/tests/preflight_silent_miss_test.cpp)
        target_link_libraries(preflight_silent_miss_test PRIVATE pdffix_core)
        add_test(NAME preflight_silent_miss_test COMMAND preflight_silent_miss_test)
        set_tests_properties(preflight_silent_miss_test PROPERTIES TIMEOUT 180)
        add_executable(oe5a_stage_a_feasibility_test core/tests/oe5a_stage_a_feasibility_test.cpp)
        target_link_libraries(oe5a_stage_a_feasibility_test PRIVATE pdffix_core)
        add_test(NAME oe5a_stage_a_feasibility_test COMMAND oe5a_stage_a_feasibility_test)
        set_tests_properties(oe5a_stage_a_feasibility_test PROPERTIES TIMEOUT 180)
        if(PDFFIX_HAVE_LIBTIFF)  # writes TIFF output: needs the provisioned libtiff
            add_executable(oe5a_print_overprint_test core/tests/oe5a_print_overprint_test.cpp)
            target_link_libraries(oe5a_print_overprint_test PRIVATE pdffix_core)
            add_test(NAME oe5a_print_overprint_test COMMAND oe5a_print_overprint_test)
            set_tests_properties(oe5a_print_overprint_test PROPERTIES TIMEOUT 180)
        else()
            message(STATUS "pdffix: oe5a_print_overprint_test NOT registered (needs libtiff; run scripts/provision_libtiff.bat)")
        endif()
        add_executable(oe5b_eligibility_test core/tests/oe5b_eligibility_test.cpp)
        target_link_libraries(oe5b_eligibility_test PRIVATE pdffix_core)
        target_compile_definitions(oe5b_eligibility_test PRIVATE
            PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
        add_test(NAME oe5b_eligibility_test COMMAND oe5b_eligibility_test)
    endif()

    # Phase 8.1 export foundation (Qt-free, no MuPDF document access, no Ghostscript needed).
    foreach(_t export_geometry_test export_planner_test)
        add_executable(${_t} core/tests/${_t}.cpp)
        target_link_libraries(${_t} PRIVATE pdffix_core)
        add_test(NAME ${_t} COMMAND ${_t})
    endforeach()
    # export_job_test spawns cmd.exe and race-test children with CreateProcess: Windows only.
    if(WIN32)
        add_executable(export_job_test core/tests/export_job_test.cpp)
        target_link_libraries(export_job_test PRIVATE pdffix_core)
        add_test(NAME export_job_test COMMAND export_job_test)
    endif()

    # Phase 8.2 composite TIFF export (needs MuPDF and the provisioned libtiff; skipped - and said so - otherwise).
    if(PDFFIX_HAVE_LIBTIFF AND PDFFIX_HAVE_MUPDF)
        add_executable(tiff_composite_export_test core/tests/tiff_composite_export_test.cpp)
        target_link_libraries(tiff_composite_export_test PRIVATE pdffix_core)
        add_test(NAME tiff_composite_export_test COMMAND tiff_composite_export_test)
        # Phase 8.3 separation (plate) TIFF export: analytical plate coverage, polarity/photometric matrix, 1-bit
        # threshold + independent G4 decode, absent-ink policies, manifest, refusal gates, band fidelity.
        add_executable(tiff_separation_export_test core/tests/tiff_separation_export_suite.cpp)
        target_link_libraries(tiff_separation_export_test PRIVATE pdffix_core)
        add_test(NAME tiff_separation_export_test COMMAND tiff_separation_export_test)
        # Phase 8.2 development probe: one real export + peak working set / timings / cancel latency. Not a CTest target; the packaging
        # scripts exclude "*probe*.exe" and never copy anything but LibreXpress.exe and its Qt runtime.
        add_executable(phase8_2_export_probe spikes/phase8/phase8_2_export_probe.cpp)
        target_link_libraries(phase8_2_export_probe PRIVATE pdffix_core psapi)
    else()
        message(STATUS "pdffix: tiff_composite_export_test NOT registered (needs MuPDF and PDFFIX_LIBTIFF_ROOT)")
    endif()

    # Pixel-exact guard for the plate compositor (see core/tests/render_golden_test.cpp).
    add_executable(render_golden_test core/tests/render_golden_test.cpp)
    target_link_libraries(render_golden_test PRIVATE pdffix_core)
    target_compile_definitions(render_golden_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
    add_test(NAME render_golden_test COMMAND render_golden_test)

    # Phase 7 image inspection: data model, stable geometry, fixtures, cancellation (Qt-free).
    add_executable(image_inspection_test core/tests/image_inspection_test.cpp)
    target_link_libraries(image_inspection_test PRIVATE pdffix_core)
    target_compile_definitions(image_inspection_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
    add_test(NAME image_inspection_test COMMAND image_inspection_test)
    add_executable(scanner_equivalence_test core/tests/scanner_equivalence_test.cpp)
    target_link_libraries(scanner_equivalence_test PRIVATE pdffix_core)
    target_compile_definitions(scanner_equivalence_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
    add_test(NAME scanner_equivalence_test COMMAND scanner_equivalence_test)
    # Phase 7.2 production image identity adapter: hooks, self-test, Option C, failure paths, concurrency.
    add_executable(image_identity_test core/tests/image_identity_test.cpp)
    target_link_libraries(image_identity_test PRIVATE pdffix_core)
    target_compile_definitions(image_identity_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
    add_test(NAME image_identity_test COMMAND image_identity_test)
    # Phase 7.3 image resource metadata: dictionary reader, five metadata states, malformed input, cache, Option C.
    add_executable(image_metadata_test core/tests/image_metadata_test.cpp)
    target_link_libraries(image_metadata_test PRIVATE pdffix_core)
    target_compile_definitions(image_metadata_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
    add_test(NAME image_metadata_test COMMAND image_metadata_test)
    # Phase 7.4 document-wide image inventory: aggregation, job, session, cancellation, JPX gate.
    add_executable(image_inventory_test core/tests/image_inventory_test.cpp)
    target_link_libraries(image_inventory_test PRIVATE pdffix_core)
    target_compile_definitions(image_inventory_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
    add_test(NAME image_inventory_test COMMAND image_inventory_test)
    # Phase 7.5 image-specific preflight rules: worst-direction seam, thresholds, masks, profiles.
    add_executable(image_preflight_test core/tests/image_preflight_test.cpp)
    target_link_libraries(image_preflight_test PRIVATE pdffix_core)
    target_compile_definitions(image_preflight_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
    add_test(NAME image_preflight_test COMMAND image_preflight_test)
    if(PDFFIX_HAVE_MUPDF)
        # Development probe. The production Form rejection test reuses the exact Stage A/A1 generators.
        if(WIN32)  # Windows-only probe (Win32 headers); its two CTest entries are Windows-only too.
            add_executable(oe3a_spot_tint_probe EXCLUDE_FROM_ALL
                spikes/oe3a/oe3a_spot_tint_probe.cpp
                spikes/oe3a/oe3a_stage_a1_form_isolation.cpp
                spikes/oe3a/oe3b_font_feasibility.cpp)
            target_include_directories(oe3a_spot_tint_probe PRIVATE core/tests)
            target_link_libraries(oe3a_spot_tint_probe PRIVATE pdffix_core)
            add_dependencies(oe3a_restricted_test oe3a_spot_tint_probe)
            add_test(NAME oe3a_form_rejection_test COMMAND oe3a_spot_tint_probe --production-form-gate)
            add_test(NAME oe3b_spot_eligibility_test COMMAND oe3a_spot_tint_probe --oe3b-production)
        endif()
        add_executable(phase5_barcode_spike spikes/phase5_barcode_spike.cpp)
        target_include_directories(phase5_barcode_spike PRIVATE "${PDFFIX_ZXING_INCLUDE}")
        target_compile_definitions(phase5_barcode_spike PRIVATE ${PDFFIX_ZXING_DEFINES})
        target_link_libraries(phase5_barcode_spike PRIVATE pdffix_core)
        add_executable(phase3_spike spikes/phase3_spike.cpp)
        target_link_libraries(phase3_spike PRIVATE pdffix_core)
        add_executable(phase4_bleed_spike spikes/phase4_bleed_spike.cpp)
        target_link_libraries(phase4_bleed_spike PRIVATE pdffix_core)
        add_executable(phase4_dump_objects spikes/phase4_dump_objects.cpp)
        target_link_libraries(phase4_dump_objects PRIVATE pdffix_core)
        add_executable(phase4_pixel_probe spikes/phase4_pixel_probe.cpp)
        target_link_libraries(phase4_pixel_probe PRIVATE pdffix_core)
        add_executable(phase4_regression_dump spikes/phase4_regression_dump.cpp)
        target_link_libraries(phase4_regression_dump PRIVATE pdffix_core)
        # Phase 7.0 feasibility spikes (standalone development executables; not CTest targets, never packaged).
        if(WIN32)  # Win32-only spikes (windows.h / psapi)
            add_executable(phase7_identity_spike spikes/phase7_identity_spike.cpp spikes/phase7_scanner_exp.cpp)
            target_include_directories(phase7_identity_spike PRIVATE spikes)
            target_link_libraries(phase7_identity_spike PRIVATE pdffix_core)
        endif()
        add_executable(phase7_ppi_spike spikes/phase7_ppi_spike.cpp)
        # Phase 7.2 performance measurement of the scan modes (not a CTest target).
        if(WIN32)
            add_executable(phase7_2_perf spikes/phase7_2_perf.cpp)
            target_link_libraries(phase7_2_perf PRIVATE pdffix_core psapi)
        endif()
        # Phase 7.3 MuPDF allocation-failure probe for the form-resource-push hang (run by spikes/phase7_3_oom_sweep.py).
        if(WIN32)
            add_executable(phase7_3_perf spikes/phase7_3_perf.cpp)
            target_link_libraries(phase7_3_perf PRIVATE pdffix_core psapi)
        endif()
        add_executable(phase7_3_oom_probe spikes/phase7_3_oom_probe.cpp)
        target_link_libraries(phase7_3_oom_probe PRIVATE pdffix_core)
        # Phase 7.4 JPX concurrency-crash reproduction harness (driven by spikes/phase7_4_jpx_repro.py;
        # every scenario runs in its own child process with a timeout).
        if(MSVC)  # uses the MSVC linker option /MAP
            add_executable(phase7_4_jpx_repro spikes/phase7_4_jpx_repro.cpp)
            target_link_libraries(phase7_4_jpx_repro PRIVATE pdffix_core)
            target_link_options(phase7_4_jpx_repro PRIVATE "/MAP")
        endif()
        # Phase 7.4 inventory job performance (not a CTest target).
        if(WIN32)
            add_executable(phase7_4_perf spikes/phase7_4_perf.cpp)
            target_link_libraries(phase7_4_perf PRIVATE pdffix_core psapi)
        endif()
        # Phase 7.5 preflight finding baseline capture/comparison (not a CTest target).
        add_executable(phase7_5_preflight_baseline spikes/phase7_5_preflight_baseline.cpp)
        target_link_libraries(phase7_5_preflight_baseline PRIVATE pdffix_core)
        # Phase 7.5 preflight scan-mode performance (not a CTest target).
        add_executable(phase7_5_perf spikes/phase7_5_perf.cpp)
        target_link_libraries(phase7_5_perf PRIVATE pdffix_core)
        add_executable(fixup_probe core/tests/fixup_probe.cpp)
        target_link_libraries(fixup_probe PRIVATE pdffix_core)
        # Phase 8.0 print-export feasibility spike. Needs a locally built static libtiff (see spikes/phase8/build_libtiff.bat);
        # off unless PDFFIX_PHASE8_LIBTIFF_ROOT is set. Not a CTest target, never packaged, adds no production dependency.
        set(PDFFIX_PHASE8_LIBTIFF_ROOT "" CACHE PATH "libtiff install prefix (include/tiffio.h, lib/tiff.lib) for the Phase 8.0 spike only")
        if(PDFFIX_PHASE8_LIBTIFF_ROOT AND EXISTS "${PDFFIX_PHASE8_LIBTIFF_ROOT}/lib/tiff.lib")
            add_executable(phase8_raster_spike spikes/phase8/phase8_raster_spike.cpp)
            target_include_directories(phase8_raster_spike PRIVATE "${PDFFIX_PHASE8_LIBTIFF_ROOT}/include")
            target_link_libraries(phase8_raster_spike PRIVATE pdffix_core "${PDFFIX_PHASE8_LIBTIFF_ROOT}/lib/tiff.lib" psapi)
        endif()
    endif()
endif()

# --- Qt app ----------------------------------------------------------------
if(PDFFIX_BUILD_APP)
    find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Concurrent PrintSupport Svg)
    qt_standard_project_setup()
    # qt_standard_project_setup() enables AUTOMOC and AUTOUIC but not AUTORCC; the logo and license are .qrc resources.
    set(CMAKE_AUTORCC ON)

    # Only this file is recompiled when the version changes.
    set_source_files_properties(app/AboutDialog.cpp app/main.cpp PROPERTIES
        COMPILE_DEFINITIONS LIBREXPRESS_VERSION="${PROJECT_VERSION}")

    # All UI code lives in an object library so the executable and the UI tests share it.
    add_library(librexpress_app OBJECT
        app/ImagesInventoryModel.h
        app/ImagesInventoryModel.cpp
        app/ImagesPanel.h
        app/ImagesPanel.cpp
        app/ImageInventoryController.h
        app/ImageInventoryController.cpp
        app/ExportController.h
        app/ExportController.cpp
        app/MainWindow.h
        app/MainWindow.cpp
        app/MainWindowDocuments.cpp
        app/MainWindowSave.cpp
        app/MainWindowInkMerge.cpp
        app/MainWindowStepRepeat.cpp
        app/MainWindowImposition.cpp
        app/MainWindowGangLayout.cpp
        app/MainWindowWhitePlate.cpp
        app/MainWindowTrapping.cpp
        app/MainWindowCropPages.cpp
        app/MainWindowPrint.cpp
        app/PrintJob.h
        app/PrintJob.cpp
        app/MainWindowCompare.cpp
        app/MainWindowBarcodes.cpp
        app/MainWindowPdfx.cpp
        app/CompareReferenceView.h
        app/CompareReferenceView.cpp
        app/DetailNeed.h
        app/ui/panels/ComparePanel.h
        app/ui/panels/ComparePanel.cpp
        app/ui/panels/BarcodePanel.h
        app/ui/panels/BarcodePanel.cpp
        app/SettingsMigration.h
        app/SettingsMigration.cpp
        app/SplashScreen.h
        app/SplashScreen.cpp
        app/AboutInfo.h
        app/AboutInfo.cpp
        app/AboutDialog.h
        app/AboutDialog.cpp
        app/ui/theme/DesignTokens.h
        app/ui/theme/OverlayColors.h
        app/ui/theme/LibreXpressStyle.h
        app/ui/theme/LibreXpressStyle.cpp
        app/ui/theme/ThemeManager.h
        app/ui/theme/ThemeManager.cpp
        app/ui/icons/IconProvider.h
        app/ui/icons/IconProvider.cpp
        app/ui/actions/ActionRegistry.h
        app/ui/actions/ActionRegistry.cpp
        app/ui/actions/ShortcutManager.h
        app/ui/actions/ShortcutManager.cpp
        app/ui/widgets/SegmentedControl.h
        app/ui/widgets/SegmentedControl.cpp
        app/ui/widgets/InkComponentInspector.h
        app/ui/widgets/InkComponentInspector.cpp
        app/ui/dialogs/InkColourReplacementDialog.h
        app/ui/dialogs/InkColourReplacementDialog.cpp
        app/ui/dialogs/MergeInkDialog.h
        app/ui/dialogs/MergeInkDialog.cpp
        app/ui/dialogs/LabelArea.h
        app/ui/dialogs/LabelArea.cpp
        app/ui/dialogs/ImpositionDialog.h
        app/ui/dialogs/ImpositionDialog.cpp
        app/ui/dialogs/GangLayoutDialog.h
        app/ui/dialogs/GangLayoutDialog.cpp
        app/ui/dialogs/StepRepeatDialog.h
        app/ui/dialogs/StepRepeatDialog.cpp
        app/ui/dialogs/WhitePlateDialog.h
        app/ui/dialogs/WhitePlateDialog.cpp
        app/ui/dialogs/TrappingDialog.h
        app/ui/dialogs/TrappingDialog.cpp
        app/ui/dialogs/CropPagesDialog.h
        app/ui/dialogs/CropPagesDialog.cpp
        app/ui/widgets/ToolbarGroup.h
        app/ui/widgets/ToolbarGroup.cpp
        app/ui/widgets/SectionHeader.h
        app/ui/widgets/CollapsibleSection.h
        app/ui/widgets/CollapsibleSection.cpp
        app/ui/widgets/InkRowDelegate.h
        app/ui/widgets/InkRowDelegate.cpp
        app/ui/widgets/EmptyState.h
        app/ui/widgets/EmptyState.cpp
        app/ui/widgets/ZoomControl.h
        app/ui/widgets/ZoomControl.cpp
        app/ui/widgets/HoverInfoCard.h
        app/ui/widgets/HoverInfoCard.cpp
        app/ui/widgets/StatusInfoBar.h
        app/ui/widgets/StatusInfoBar.cpp
        app/ui/workspace/WorkspaceManager.h
        app/ui/workspace/WorkspaceManager.cpp
        app/ui/workspace/ScreenGeometryUtils.h
        app/ui/workspace/ScreenGeometryUtils.cpp
        app/ui/dialogs/KeyboardShortcutsDialog.h
        app/ui/dialogs/KeyboardShortcutsDialog.cpp
        app/ui/dialogs/SettingsDialog.h
        app/ui/dialogs/SettingsDialog.cpp
        app/ui/dialogs/ExportForPrintDialog.h
        app/ui/dialogs/ExportForPrintDialog.cpp
        app/ui/dialogs/ExportQaPresets.cpp
        app/ui/panels/OverlaysSection.h
        app/ui/panels/OverlaysSection.cpp
        app/ui/panels/SeparationsPanel.h
        app/ui/panels/SeparationsPanel.cpp
        app/ui/panels/ObjectsPanel.h
        app/ui/panels/ObjectsPanel.cpp
        app/ui/panels/ObjectPropertiesPanel.h
        app/ui/panels/ObjectPropertiesPanel.cpp
        app/ui/panels/PreflightPanel.h
        app/ui/panels/PreflightPanel.cpp
        app/ui/panels/FixupsPanel.h
        app/ui/panels/FixupsPanel.cpp
        app/resources/librexpress.qrc
        app/PageView.h
        app/PageView.cpp
    )
    target_include_directories(librexpress_app PUBLIC app)
    target_link_libraries(librexpress_app PUBLIC pdffix_core Qt6::Widgets Qt6::Concurrent Qt6::PrintSupport Qt6::Svg)

    qt_add_executable(LibreXpress WIN32 app/main.cpp app/resources/librexpress.rc)
    target_link_libraries(LibreXpress PRIVATE librexpress_app)
    if(MSVC)
        # Keep the useful PDB beside the local build while recording only its basename
        # in the PE image, not the developer's absolute build directory.
        target_link_options(LibreXpress PRIVATE "/PDBALTPATH:%_PDB%")
    endif()

    if(WIN32)
        find_program(PDFFIX_WINDEPLOYQT windeployqt HINTS "${Qt6_DIR}/../../../bin")
    endif()

    if(PDFFIX_BUILD_TESTS)
        qt_add_executable(settings_migration_test app/tests/settings_migration_test.cpp
            app/SettingsMigration.h app/SettingsMigration.cpp)
        target_link_libraries(settings_migration_test PRIVATE Qt6::Core)
        add_test(NAME settings_migration_test COMMAND settings_migration_test)
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET settings_migration_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:settings_migration_test>")
        endif()

        # About dialog data (credits list, HTML, embedded AGPL text); needs no display.
        qt_add_executable(about_info_test app/tests/about_info_test.cpp
            app/AboutInfo.h app/AboutInfo.cpp app/resources/librexpress.qrc)
        target_link_libraries(about_info_test PRIVATE Qt6::Core)
        add_test(NAME about_info_test COMMAND about_info_test)
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET about_info_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:about_info_test>")
        endif()

        # The splash draws text, so its test needs a (offscreen) QGuiApplication.
        qt_add_executable(splash_test app/tests/splash_test.cpp
            app/SplashScreen.h app/SplashScreen.cpp app/resources/librexpress.qrc)
        target_link_libraries(splash_test PRIVATE Qt6::Gui)
        add_test(NAME splash_test COMMAND splash_test)
        set_tests_properties(splash_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET splash_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:splash_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:splash_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:splash_test>/platforms/qoffscreen.dll")
        endif()

        # Builds the whole window offscreen, opens a PDF and exercises every control.
        qt_add_executable(ui_smoke_test app/tests/ui_smoke_test.cpp)
        target_link_libraries(ui_smoke_test PRIVATE librexpress_app)
        target_compile_definitions(ui_smoke_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
        add_test(NAME ui_smoke_test COMMAND ui_smoke_test)
        qt_add_executable(oe1a_properties_panel_test app/tests/oe1a_properties_panel_test.cpp)
        target_link_libraries(oe1a_properties_panel_test PRIVATE librexpress_app)
        target_compile_definitions(oe1a_properties_panel_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
        add_test(NAME oe1a_properties_panel_test COMMAND oe1a_properties_panel_test)
        qt_add_executable(ink_component_inspector_test app/tests/ink_component_inspector_test.cpp)
        target_link_libraries(ink_component_inspector_test PRIVATE librexpress_app)
        target_compile_definitions(ink_component_inspector_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
        add_test(NAME ink_component_inspector_test COMMAND ink_component_inspector_test)
        set_tests_properties(ink_component_inspector_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        qt_add_executable(oe3_replacement_ui_test app/tests/oe3_replacement_ui_test.cpp)
        target_link_libraries(oe3_replacement_ui_test PRIVATE librexpress_app)
        target_compile_definitions(oe3_replacement_ui_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
        add_test(NAME oe3_replacement_ui_test COMMAND oe3_replacement_ui_test)
        set_tests_properties(oe3_replacement_ui_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        qt_add_executable(oe5a_integrated_ui_test app/tests/oe5a_integrated_ui_test.cpp)
        target_link_libraries(oe5a_integrated_ui_test PRIVATE librexpress_app)
        add_test(NAME oe5a_integrated_ui_test COMMAND oe5a_integrated_ui_test)
        set_tests_properties(oe5a_integrated_ui_test PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        if(PDFFIX_HAVE_MUPDF)
            qt_add_executable(quality_qr1_ui_test app/tests/quality_qr1_ui_test.cpp)
            target_include_directories(quality_qr1_ui_test PRIVATE core/tests)
            target_link_libraries(quality_qr1_ui_test PRIVATE librexpress_app)
            add_test(NAME quality_qr1_ui_test COMMAND quality_qr1_ui_test)
            set_tests_properties(quality_qr1_ui_test PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
            qt_add_executable(quality_qr4_ui_test app/tests/quality_qr4_ui_test.cpp)
            target_include_directories(quality_qr4_ui_test PRIVATE core/tests)
            target_link_libraries(quality_qr4_ui_test PRIVATE librexpress_app)
            add_test(NAME quality_qr4_ui_test COMMAND quality_qr4_ui_test)
            set_tests_properties(quality_qr4_ui_test PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
            qt_add_executable(quality_qr7_ui_test app/tests/quality_qr7_ui_test.cpp)
            target_include_directories(quality_qr7_ui_test PRIVATE core/tests)
            target_compile_definitions(quality_qr7_ui_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
            target_link_libraries(quality_qr7_ui_test PRIVATE librexpress_app)
            add_test(NAME quality_qr7_ui_test COMMAND quality_qr7_ui_test)
            set_tests_properties(quality_qr7_ui_test PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
            qt_add_executable(in_place_save_ui_test app/tests/in_place_save_ui_test.cpp)
            target_include_directories(in_place_save_ui_test PRIVATE core/tests)
            target_link_libraries(in_place_save_ui_test PRIVATE librexpress_app)
            target_compile_definitions(in_place_save_ui_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
            add_test(NAME in_place_save_ui_test COMMAND in_place_save_ui_test)
            set_tests_properties(in_place_save_ui_test PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
            qt_add_executable(multi_window_test app/tests/multi_window_test.cpp)
            target_include_directories(multi_window_test PRIVATE core/tests)
            target_link_libraries(multi_window_test PRIVATE librexpress_app)
            add_test(NAME multi_window_test COMMAND multi_window_test)
            add_test(NAME multi_window_several_test COMMAND multi_window_test several)
            set_tests_properties(multi_window_several_test PROPERTIES TIMEOUT 60)
            set_tests_properties(multi_window_test PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
            qt_add_executable(spot_to_cmyk_ui_test app/tests/spot_to_cmyk_ui_test.cpp)
            target_include_directories(spot_to_cmyk_ui_test PRIVATE core/tests)
            target_link_libraries(spot_to_cmyk_ui_test PRIVATE librexpress_app)
            add_test(NAME spot_to_cmyk_ui_test COMMAND spot_to_cmyk_ui_test)
            set_tests_properties(spot_to_cmyk_ui_test PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
            qt_add_executable(pdf_compare_ui_test app/tests/pdf_compare_ui_test.cpp)
            target_include_directories(pdf_compare_ui_test PRIVATE core/tests)
            target_link_libraries(pdf_compare_ui_test PRIVATE librexpress_app)
            add_test(NAME pdf_compare_ui_test COMMAND pdf_compare_ui_test)
            set_tests_properties(pdf_compare_ui_test PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
            qt_add_executable(barcode_ui_test app/tests/barcode_ui_test.cpp)
            target_include_directories(barcode_ui_test PRIVATE core/tests)
            target_link_libraries(barcode_ui_test PRIVATE librexpress_app)
            add_test(NAME barcode_ui_test COMMAND barcode_ui_test)
            set_tests_properties(barcode_ui_test PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
            # The panel without its words for "nothing found". The window test must stop at exactly that point.
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS app/ui/panels/BarcodePanel.cpp)
            file(READ app/ui/panels/BarcodePanel.cpp unchanged)
            string(REPLACE "if (count == 0 && !report_.cancelled) {" "if (count < 0) {" mutated "${unchanged}")
            if(mutated STREQUAL unchanged)
                message(FATAL_ERROR "The code to change was not found in app/ui/panels/BarcodePanel.cpp")
            endif()
            file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/barcode_silent/BarcodePanel.cpp CONTENT "${mutated}" @ONLY)
            qt_add_executable(barcode_mutation_silent_test app/tests/barcode_ui_test.cpp ${CMAKE_CURRENT_BINARY_DIR}/barcode_silent/BarcodePanel.cpp
                "$<FILTER:$<TARGET_OBJECTS:librexpress_app>,EXCLUDE,BarcodePanel\\.cpp>")
            target_include_directories(barcode_mutation_silent_test PRIVATE core/tests app)
            target_link_libraries(barcode_mutation_silent_test PRIVATE pdffix_core Qt6::Widgets Qt6::Concurrent Qt6::PrintSupport Qt6::Svg)
            add_test(NAME barcode_mutation_silent_test COMMAND barcode_mutation_silent_test)
            set_tests_properties(barcode_mutation_silent_test PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
                PASS_REGULAR_EXPRESSION "summary\\(\\) == .No barcode was found on page 2")
            qt_add_executable(imposition_ui_test app/tests/imposition_ui_test.cpp)
            target_link_libraries(imposition_ui_test PRIVATE librexpress_app)
            add_test(NAME imposition_ui_test COMMAND imposition_ui_test)
            set_tests_properties(imposition_ui_test PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
            qt_add_executable(gang_layout_ui_test app/tests/gang_layout_ui_test.cpp)
            target_include_directories(gang_layout_ui_test PRIVATE core/tests)
            target_link_libraries(gang_layout_ui_test PRIVATE librexpress_app)
            add_test(NAME gang_layout_ui_test COMMAND gang_layout_ui_test)
            set_tests_properties(gang_layout_ui_test PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
            qt_add_executable(step_repeat_ui_test app/tests/step_repeat_ui_test.cpp)
            target_include_directories(step_repeat_ui_test PRIVATE core/tests)
            target_link_libraries(step_repeat_ui_test PRIVATE librexpress_app)
            add_test(NAME step_repeat_ui_test COMMAND step_repeat_ui_test)
            set_tests_properties(step_repeat_ui_test PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
            qt_add_executable(white_plate_ui_test app/tests/white_plate_ui_test.cpp)
            target_include_directories(white_plate_ui_test PRIVATE core/tests)
            target_link_libraries(white_plate_ui_test PRIVATE librexpress_app)
            add_test(NAME white_plate_ui_test COMMAND white_plate_ui_test)
            set_tests_properties(white_plate_ui_test PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
            qt_add_executable(pdfx_ui_test app/tests/pdfx_ui_test.cpp)
            target_link_libraries(pdfx_ui_test PRIVATE librexpress_app)
            target_compile_definitions(pdfx_ui_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
            add_test(NAME pdfx_ui_test COMMAND pdfx_ui_test)
            set_tests_properties(pdfx_ui_test PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
            qt_add_executable(trapping_ui_test app/tests/trapping_ui_test.cpp)
            target_include_directories(trapping_ui_test PRIVATE core/tests)
            target_link_libraries(trapping_ui_test PRIVATE librexpress_app)
            add_test(NAME trapping_ui_test COMMAND trapping_ui_test)
            set_tests_properties(trapping_ui_test PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
            qt_add_executable(crop_pages_ui_test app/tests/crop_pages_ui_test.cpp)
            target_link_libraries(crop_pages_ui_test PRIVATE librexpress_app)
            add_test(NAME crop_pages_ui_test COMMAND crop_pages_ui_test)
            set_tests_properties(crop_pages_ui_test PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
            qt_add_executable(print_test app/tests/print_test.cpp)
            target_link_libraries(print_test PRIVATE librexpress_app)
            add_test(NAME print_test COMMAND print_test)
            set_tests_properties(print_test PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
            qt_add_executable(ink_merge_ui_test app/tests/ink_merge_ui_test.cpp)
            target_include_directories(ink_merge_ui_test PRIVATE core/tests)
            target_link_libraries(ink_merge_ui_test PRIVATE librexpress_app)
            target_compile_definitions(ink_merge_ui_test PRIVATE PDFFIX_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
            add_test(NAME ink_merge_ui_test COMMAND ink_merge_ui_test)
            set_tests_properties(ink_merge_ui_test PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
            qt_add_executable(oe3a_restricted_ui_test app/tests/oe3a_restricted_ui_test.cpp)
            target_include_directories(oe3a_restricted_ui_test PRIVATE core/tests)
            target_link_libraries(oe3a_restricted_ui_test PRIVATE librexpress_app)
            add_test(NAME oe3a_restricted_ui_test COMMAND oe3a_restricted_ui_test)
            set_tests_properties(oe3a_restricted_ui_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        endif()
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET ink_component_inspector_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:ink_component_inspector_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:ink_component_inspector_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:ink_component_inspector_test>/platforms/qoffscreen.dll")
        endif()
        set_tests_properties(oe1a_properties_panel_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET oe1a_properties_panel_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:oe1a_properties_panel_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:oe1a_properties_panel_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:oe1a_properties_panel_test>/platforms/qoffscreen.dll")
        endif()
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET ui_smoke_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:ui_smoke_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:ui_smoke_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:ui_smoke_test>/platforms/qoffscreen.dll")
        endif()

        qt_add_executable(export_dialog_test app/tests/export_dialog_test.cpp)
        target_link_libraries(export_dialog_test PRIVATE librexpress_app)
        target_compile_definitions(export_dialog_test PRIVATE
            PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
        add_test(NAME export_dialog_test COMMAND export_dialog_test)
        set_tests_properties(export_dialog_test PROPERTIES TIMEOUT 120)
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET export_dialog_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:export_dialog_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:export_dialog_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:export_dialog_test>/platforms/qoffscreen.dll")
        endif()

        # Development-only, offscreen application-level export acceptance through MainWindow's
        # registered action, the real dialog/controller, and the production TIFF backend.
        qt_add_executable(export_app_integration_test app/tests/export_app_integration_test.cpp)
        target_link_libraries(export_app_integration_test PRIVATE librexpress_app)
        target_compile_definitions(export_app_integration_test PRIVATE
            PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata"
            PDFFIX_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
        add_test(NAME export_app_integration_test COMMAND export_app_integration_test)
        set_tests_properties(export_app_integration_test PROPERTIES
            TIMEOUT 900
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET export_app_integration_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:export_app_integration_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:export_app_integration_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:export_app_integration_test>/platforms/qoffscreen.dll")
        endif()

        # Phase 1 design system, accessibility contrast, persistence and rendering-independence tests.
        qt_add_executable(theme_test app/tests/theme_test.cpp)
        target_link_libraries(theme_test PRIVATE librexpress_app)
        target_compile_definitions(theme_test PRIVATE LIBREXPRESS_VERSION="${PROJECT_VERSION}"
            PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata"
            PDFFIX_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
        add_test(NAME theme_test COMMAND theme_test)
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET theme_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:theme_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:theme_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:theme_test>/platforms/qoffscreen.dll")
        endif()

        # Settings window: Cancel changes nothing, OK applies only what was changed.
        qt_add_executable(settings_dialog_test app/tests/settings_dialog_test.cpp)
        target_link_libraries(settings_dialog_test PRIVATE librexpress_app)
        add_test(NAME settings_dialog_test COMMAND settings_dialog_test)
        set_tests_properties(settings_dialog_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET settings_dialog_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:settings_dialog_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:settings_dialog_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:settings_dialog_test>/platforms/qoffscreen.dll")
        endif()

        # Renders the Settings window to PNG (not an assertion test) for visual checks of dialog buttons.
        qt_add_executable(settings_render_test app/tests/settings_render_test.cpp)
        target_link_libraries(settings_render_test PRIVATE librexpress_app)
        add_test(NAME settings_render_test COMMAND settings_render_test)
        set_tests_properties(settings_render_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET settings_render_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:settings_render_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:settings_render_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:settings_render_test>/platforms/qoffscreen.dll")
        endif()

        # Phase 2 SVG icon provider, theme recoloring, HiDPI rendering and cache tests.
        qt_add_executable(icons_test app/tests/icons_test.cpp)
        target_link_libraries(icons_test PRIVATE librexpress_app)
        add_test(NAME icons_test COMMAND icons_test)
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET icons_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:icons_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:icons_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:icons_test>/platforms/qoffscreen.dll")
        endif()

        # Phase 2 SegmentedControl, ActionRegistry, toolbar modes and Before/After/Live tests.
        qt_add_executable(segmented_control_test app/tests/segmented_control_test.cpp)
        target_link_libraries(segmented_control_test PRIVATE librexpress_app)
        target_compile_definitions(segmented_control_test PRIVATE
            PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
        add_test(NAME segmented_control_test COMMAND segmented_control_test)
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET segmented_control_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:segmented_control_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:segmented_control_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:segmented_control_test>/platforms/qoffscreen.dll")
        endif()

        # Phase 3 extracted panels, layout widths (260-400 px), accessibility and integration tests.
        qt_add_executable(images_panel_test app/tests/images_panel_test.cpp)
        target_link_libraries(images_panel_test PRIVATE librexpress_app)
        target_compile_definitions(images_panel_test PRIVATE
            PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
        add_test(NAME images_panel_test COMMAND images_panel_test)
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET images_panel_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:images_panel_test>"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:images_panel_test>/platforms/qoffscreen.dll")
        endif()

        # Phase 7.7 image selection, navigation, highlight, zoom, Before/After & Live Preview tests.
        qt_add_executable(phase7_7_integration_test app/tests/phase7_7_integration_test.cpp)
        target_link_libraries(phase7_7_integration_test PRIVATE librexpress_app)
        if(WIN32)
            target_link_libraries(phase7_7_integration_test PRIVATE psapi)
        endif()
        target_compile_definitions(phase7_7_integration_test PRIVATE
            PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
        add_test(NAME phase7_7_integration_test COMMAND phase7_7_integration_test)
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET phase7_7_integration_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:phase7_7_integration_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:phase7_7_integration_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:phase7_7_integration_test>/platforms/qoffscreen.dll")
        endif()

        # Phase 7.8 hardening, stress, cache/memory, responsiveness, cancellation & visual acceptance.
        qt_add_executable(phase7_8_acceptance_test app/tests/phase7_8_acceptance_test.cpp)
        target_link_libraries(phase7_8_acceptance_test PRIVATE librexpress_app)
        if(WIN32)
            target_link_libraries(phase7_8_acceptance_test PRIVATE psapi)
        endif()
        target_compile_definitions(phase7_8_acceptance_test PRIVATE
            PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
        add_test(NAME phase7_8_acceptance_test COMMAND phase7_8_acceptance_test)
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET phase7_8_acceptance_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:phase7_8_acceptance_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:phase7_8_acceptance_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:phase7_8_acceptance_test>/platforms/qoffscreen.dll")
        endif()
        qt_add_executable(panels_test app/tests/panels_test.cpp)
        target_link_libraries(panels_test PRIVATE librexpress_app)
        target_compile_definitions(panels_test PRIVATE
            PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
        add_test(NAME panels_test COMMAND panels_test)
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET panels_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:panels_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:panels_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:panels_test>/platforms/qoffscreen.dll")
        endif()

        # Phase 4 workspace tests: EmptyState, ZoomControl, StatusInfoBar, drag-drop and zoom sync.
        qt_add_executable(workspace_test app/tests/workspace_test.cpp)
        target_link_libraries(workspace_test PRIVATE librexpress_app)
        target_compile_definitions(workspace_test PRIVATE
            PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
        add_test(NAME workspace_test COMMAND workspace_test)
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET workspace_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:workspace_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:workspace_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:workspace_test>/platforms/qoffscreen.dll")
        endif()

        # Floating hover inspector card: placement, delay, theme, MainWindow integration and setting.
        qt_add_executable(hover_card_test app/tests/hover_card_test.cpp)
        target_link_libraries(hover_card_test PRIVATE librexpress_app)
        target_compile_definitions(hover_card_test PRIVATE
            PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
        add_test(NAME hover_card_test COMMAND hover_card_test)
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET hover_card_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:hover_card_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:hover_card_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:hover_card_test>/platforms/qoffscreen.dll")
        endif()

        # Combined Phase 7 + Hover Inspector + ICC workflow integration test.
        qt_add_executable(combined_integration_test app/tests/combined_integration_test.cpp)
        target_link_libraries(combined_integration_test PRIVATE librexpress_app)
        if(WIN32)
            target_link_libraries(combined_integration_test PRIVATE psapi)
        endif()
        target_compile_definitions(combined_integration_test PRIVATE
            PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
        add_test(NAME combined_integration_test COMMAND combined_integration_test)
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET combined_integration_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:combined_integration_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:combined_integration_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:combined_integration_test>/platforms/qoffscreen.dll")
        endif()

        # Phase 5 workspace layout, screen geometry and accessibility tests.
        qt_add_executable(workspace_layout_test app/tests/workspace_layout_test.cpp)
        target_link_libraries(workspace_layout_test PRIVATE librexpress_app)
        target_compile_definitions(workspace_layout_test PRIVATE
            PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
        add_test(NAME workspace_layout_test COMMAND workspace_layout_test)
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET workspace_layout_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:workspace_layout_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:workspace_layout_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:workspace_layout_test>/platforms/qoffscreen.dll")
        endif()

        qt_add_executable(screen_geometry_test app/tests/screen_geometry_test.cpp)
        target_link_libraries(screen_geometry_test PRIVATE librexpress_app)
        add_test(NAME screen_geometry_test COMMAND screen_geometry_test)
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET screen_geometry_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:screen_geometry_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:screen_geometry_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:screen_geometry_test>/platforms/qoffscreen.dll")
        endif()

        qt_add_executable(shortcut_manager_test app/tests/shortcut_manager_test.cpp)
        target_link_libraries(shortcut_manager_test PRIVATE librexpress_app)
        add_test(NAME shortcut_manager_test COMMAND shortcut_manager_test)
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET shortcut_manager_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:shortcut_manager_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:shortcut_manager_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:shortcut_manager_test>/platforms/qoffscreen.dll")
        endif()

        qt_add_executable(accessibility_test app/tests/accessibility_test.cpp)
        target_link_libraries(accessibility_test PRIVATE librexpress_app)
        target_compile_definitions(accessibility_test PRIVATE
            PDFFIX_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata")
        add_test(NAME accessibility_test COMMAND accessibility_test)
        if(WIN32 AND PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET accessibility_test POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:accessibility_test>"
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:accessibility_test>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Qt6_DIR}/../../../plugins/platforms/qoffscreen.dll" "$<TARGET_FILE_DIR:accessibility_test>/platforms/qoffscreen.dll")
        endif()
    endif()

    # Copy the Qt runtime next to the exe so it starts by double-click.
    if(WIN32)
        if(PDFFIX_WINDEPLOYQT)
            add_custom_command(TARGET LibreXpress POST_BUILD
                COMMAND "${PDFFIX_WINDEPLOYQT}" --no-translations "$<TARGET_FILE:LibreXpress>"
                COMMENT "Running windeployqt")
        endif()
    endif()
endif()
