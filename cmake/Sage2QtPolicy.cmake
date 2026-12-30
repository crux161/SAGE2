function(sage2_require_shared_qt)
    get_target_property(widgets_type Qt6::Widgets TYPE)
    if(NOT widgets_type STREQUAL "SHARED_LIBRARY")
        message(FATAL_ERROR "SAGE Lab requires shared Qt6::Widgets (SHARED_LIBRARY); found ${widgets_type}")
    endif()
endfunction()

function(sage2_reject_qscintilla)
    find_path(sage2_qscintilla_headers NAMES Qsci/qsciscintilla.h Qsci/qsciglobal.h
        HINTS ${ARGN} NO_CACHE)
    find_library(sage2_qscintilla_library NAMES qscintilla2_qt6 qscintilla2-qt6
        NO_CACHE)
    if(sage2_qscintilla_headers OR sage2_qscintilla_library)
        message(FATAL_ERROR "SAGE Lab refuses QScintilla. Use the pinned Scintilla and Lexilla sources.")
    endif()
endfunction()
