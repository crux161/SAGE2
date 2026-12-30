# SPDX-License-Identifier: MPL-2.0
set(lab_scintilla "${PROJECT_SOURCE_DIR}/vendor/scintilla")
set(lab_lexilla "${PROJECT_SOURCE_DIR}/vendor/lexilla")
set(lab_scintilla_qt "${lab_scintilla}/qt/ScintillaEditBase")
file(GLOB lab_scintilla_sources "${lab_scintilla}/src/*.cxx")
file(GLOB lab_lexilla_sources "${lab_lexilla}/lexlib/*.cxx")
add_library(sagelab_scintilla STATIC
    ${lab_scintilla_sources} ${lab_lexilla_sources}
    "${lab_scintilla_qt}/PlatQt.cpp" "${lab_scintilla_qt}/ScintillaQt.cpp" "${lab_scintilla_qt}/ScintillaEditBase.cpp"
    "${lab_scintilla_qt}/ScintillaQt.h" "${lab_scintilla_qt}/ScintillaEditBase.h"
    "${lab_lexilla}/lexers/LexCPP.cxx" "${lab_lexilla}/lexers/LexJSON.cxx" "${lab_lexilla}/lexers/LexDiff.cxx")
set_target_properties(sagelab_scintilla PROPERTIES AUTOMOC ON)
target_include_directories(sagelab_scintilla SYSTEM PUBLIC
    "${lab_scintilla}/include" "${lab_scintilla}/src" "${lab_scintilla_qt}"
    "${lab_lexilla}/include" "${lab_lexilla}/lexlib")
target_include_directories(sagelab_scintilla PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/code/qt_utf8")
target_compile_definitions(sagelab_scintilla PUBLIC SCINTILLA_QT=1 EXPORT_IMPORT_API=)
target_link_libraries(sagelab_scintilla PUBLIC Qt6::Core Qt6::Gui Qt6::Widgets)
