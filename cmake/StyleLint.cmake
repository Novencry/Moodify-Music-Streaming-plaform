# Source style lint. Included from CMakeLists.txt it defines the StyleLint
# target (MusicPlayer depends on it, so every build runs it); run with
# `cmake -DSRC_DIR=<src> -P StyleLint.cmake` it performs the checks.
#
# Rules (each error names the fix):
#   a  gradient stops written "stop:0, color" (Qt drops the whole gradient)
#   b  Qt::WA_TranslucentBackground outside src/theme/
#   c  segmented toggles not built from SegmentedTrack + SegmentButton
#   d  QSS border-radius larger than half of the block's height
#   e  QSS properties Qt does not implement (silently dropped)
#   f  rgb()/rgba() with the wrong argument count (silently dropped)
#   g  QSS font-size without a unit, font-weight with a unit (silently dropped)
#   h  QSS selector #objectName that no C++ ever sets
#   i  QSS [property=...] selector that no C++ ever sets
#   j  border-radius larger than half of the widget's setFixedSize/Height
#   k  accent green hardcoded in C++ or in per-widget QSS
#   l  user-visible text in QStringLiteral instead of tr() (never translated)
#   m  a dialog that only reports a success (use PlayerController::noticeShown)
#   n  tr("%n ...(s)") plural with no English forms in translations/moodify_en.ts
#   o  translated sentence fragment glued onto other text (translate whole sentences)
#   p  em dash in text or comments

cmake_policy(SET CMP0057 NEW)

if(NOT CMAKE_SCRIPT_MODE_FILE)
    add_custom_target(StyleLint ALL
        COMMAND "${CMAKE_COMMAND}" "-DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}/src"
                -P "${CMAKE_CURRENT_LIST_FILE}"
        COMMENT "Linting source style rules"
        VERBATIM)
    return()
endif()

if(NOT SRC_DIR)
    message(FATAL_ERROR "StyleLint: pass -DSRC_DIR=<path to src>")
endif()

file(GLOB_RECURSE lint_files "${SRC_DIR}/*.cpp" "${SRC_DIR}/*.h")

set(violations "")

# English plural forms; rule n checks every "%n ...(s)" string has one.
set(lint_en_ts "")
if(EXISTS "${SRC_DIR}/../translations/moodify_en.ts")
    file(READ "${SRC_DIR}/../translations/moodify_en.ts" lint_en_ts)
endif()

# Properties Qt Style Sheets implement. Anything else is dropped without a warning.
set(qss_known_properties
    alternate-background-color background background-attachment background-clip
    background-color background-image background-origin background-position
    background-repeat border border-bottom border-bottom-color
    border-bottom-left-radius border-bottom-right-radius border-bottom-style
    border-bottom-width border-color border-image border-left border-left-color
    border-left-style border-left-width border-radius border-right border-right-color
    border-right-style border-right-width border-style border-top border-top-color
    border-top-left-radius border-top-right-radius border-top-style border-top-width
    border-width bottom button-layout color dialogbuttonbox-buttons-have-icons font
    font-family font-size font-style font-weight gridline-color height icon icon-size
    image image-position left letter-spacing lineedit-password-character
    lineedit-password-mask-delay margin margin-bottom margin-left margin-right
    margin-top max-height max-width messagebox-text-interaction-flags min-height
    min-width outline outline-bottom-left-radius outline-bottom-right-radius
    outline-color outline-offset outline-radius outline-style outline-top-left-radius
    outline-top-right-radius padding padding-bottom padding-left padding-right
    padding-top paint-alternating-row-colors-for-empty-area placeholder-text-color
    position right selection-background-color selection-color show-decoration-selected
    spacing subcontrol-origin subcontrol-position text-align text-decoration
    text-transform titlebar-show-tooltips-on-buttons top widget-animation-duration
    width word-spacing accessible-description accessible-name)

function(lint_line_of content needle out_var)
    string(FIND "${content}" "${needle}" pos)
    string(SUBSTRING "${content}" 0 ${pos} before)
    string(REGEX MATCHALL "\n" newlines "${before}")
    list(LENGTH newlines count)
    math(EXPR line "${count} + 1")
    set(${out_var} ${line} PARENT_SCOPE)
endfunction()

# Line of the first occurrence of a selector that is not a prefix of a longer name.
function(lint_line_of_name content needle out_var)
    set(offset 0)
    set(found 0)
    foreach(attempt RANGE 1000)
        string(SUBSTRING "${content}" ${offset} -1 tail)
        string(FIND "${tail}" "${needle}" rel)
        if(rel EQUAL -1)
            break()
        endif()
        math(EXPR found "${offset} + ${rel}")
        string(LENGTH "${needle}" needle_length)
        math(EXPR after "${found} + ${needle_length}")
        string(SUBSTRING "${content}" ${after} 1 next_char)
        if(NOT next_char MATCHES "[A-Za-z0-9_]")
            break()
        endif()
        set(offset ${after})
    endforeach()
    string(SUBSTRING "${content}" 0 ${found} before)
    string(REGEX MATCHALL "\n" newlines "${before}")
    list(LENGTH newlines count)
    math(EXPR line "${count} + 1")
    set(${out_var} ${line} PARENT_SCOPE)
endfunction()

function(lint_line_at content pos out_var)
    string(SUBSTRING "${content}" 0 ${pos} before)
    string(REGEX MATCHALL "\n" newlines "${before}")
    list(LENGTH newlines count)
    math(EXPR line "${count} + 1")
    set(${out_var} ${line} PARENT_SCOPE)
endfunction()

# Neutralise the characters that make CMake split or group list elements while
# keeping every offset: QSS semicolons become backticks, brackets become angles.
function(lint_neutralise content out_var)
    string(REPLACE ";" "`" text "${content}")
    string(REPLACE "[" "<" text "${text}")
    string(REPLACE "]" ">" text "${text}")
    set(${out_var} "${text}" PARENT_SCOPE)
endfunction()

# Offsets of each needle in text, searching forward so repeated needles map to
# successive occurrences. Writes a list parallel to the needles.
function(lint_positions text out_var)
    set(scan_from 0)
    set(positions "")
    foreach(needle IN LISTS ARGN)
        string(SUBSTRING "${text}" ${scan_from} -1 tail)
        string(FIND "${tail}" "${needle}" rel)
        if(rel EQUAL -1)
            list(APPEND positions 0)
            continue()
        endif()
        math(EXPR pos "${scan_from} + ${rel}")
        list(APPEND positions ${pos})
        string(LENGTH "${needle}" needle_length)
        math(EXPR scan_from "${pos} + ${needle_length}")
    endforeach()
    set(${out_var} "${positions}" PARENT_SCOPE)
endfunction()

# Pass 1: every source in one string (which names and properties C++ sets) and
# the smallest QSS border-radius declared for each #objectName.
set(all_sources "")
foreach(file IN LISTS lint_files)
    file(READ "${file}" content)
    string(APPEND all_sources "${content}\n")
    lint_neutralise("${content}" neutral)
    string(REGEX MATCHALL "[^{}]+{[^{}]*}" rules "${neutral}")
    foreach(rule IN LISTS rules)
        string(REGEX MATCH "border-radius:[ \t]*([0-9]+)px" radius_decl "${rule}")
        if(NOT radius_decl)
            continue()
        endif()
        set(rule_radius ${CMAKE_MATCH_1})
        string(FIND "${rule}" "{" brace)
        string(SUBSTRING "${rule}" 0 ${brace} selector)
        if(selector MATCHES "::")
            continue()
        endif()
        string(REGEX MATCHALL "Q[A-Za-z0-9]+#[A-Za-z][A-Za-z0-9_]*" selector_ids "${selector}")
        foreach(selector_id IN LISTS selector_ids)
            string(REGEX REPLACE "^[^#]*#" "" object_name "${selector_id}")
            if(NOT DEFINED lint_min_radius_${object_name} OR rule_radius LESS lint_min_radius_${object_name})
                set(lint_min_radius_${object_name} ${rule_radius})
            endif()
        endforeach()
    endforeach()
endforeach()

foreach(file IN LISTS lint_files)
    file(READ "${file}" content)
    file(RELATIVE_PATH rel "${SRC_DIR}/.." "${file}")

    # Rule a: Qt silently drops a whole QSS gradient written "stop:0, color".
    if(content MATCHES "qlineargradient|qradialgradient")
        string(REGEX MATCH "stop:[ \t]*[0-9.]+[ \t]*," bad_stop "${content}")
        if(bad_stop)
            lint_line_of("${content}" "${bad_stop}" line)
            string(APPEND violations
                "  ${rel}:${line}: '${bad_stop}' in a gradient. Qt drops the whole gradient without a warning; use \"stop:0 color\" without a comma.\n")
        endif()
    endif()

    # Rule b: popups are rounded by one owner, never by a translucent window.
    if(NOT rel MATCHES "^src/theme/")
        string(FIND "${content}" "Qt::WA_TranslucentBackground" translucent_pos)
        if(NOT translucent_pos EQUAL -1)
            lint_line_of("${content}" "Qt::WA_TranslucentBackground" line)
            string(APPEND violations
                "  ${rel}:${line}: Qt::WA_TranslucentBackground outside src/theme/. Rounded popups go through MoodifyStyle in src/theme/Theme.cpp (call Theme::roundPopup(widget, radius)).\n")
        endif()
    endif()
    # Rule c: segmented toggles are SegmentedTrack + SegmentButton, which paint
    # the pill concentric with the track. A "Segment" button from any other
    # class, or a frame named "Segmented", is styled by QSS and squares or clips.
    if(NOT rel MATCHES "^src/theme/")
        string(REGEX MATCH "QStringLiteral\\(\"Segmented\"\\)" segmented_name "${content}")
        if(segmented_name)
            lint_line_of("${content}" "${segmented_name}" line)
            string(APPEND violations
                "  ${rel}:${line}: frame named \"Segmented\". Use SegmentedTrack (src/widgets/SegmentedTrack.h) and name it \"SegmentedTrack\".\n")
        endif()
        string(REGEX MATCH "QStringLiteral\\(\"Segment\"\\)" segment_name "${content}")
        if(segment_name AND NOT content MATCHES "#include \"SegmentButton.h\"")
            lint_line_of("${content}" "${segment_name}" line)
            string(APPEND violations
                "  ${rel}:${line}: hand-built segment button. Create it with SegmentButton (src/widgets/SegmentButton.h) inside a SegmentedTrack so the pill fits its track.\n")
        endif()
    endif()

    # QSS candidates: every {...} block, plus per-widget setStyleSheet strings
    # written as a bare declaration list.
    lint_neutralise("${content}" neutral)
    string(REGEX MATCHALL "{[^{}]*}" qss_blocks "${neutral}")
    lint_positions("${neutral}" qss_block_pos ${qss_blocks})
    string(REGEX MATCHALL "setStyleSheet\\(QStringLiteral\\((\"[^\"]*\"[ \t\r\n]*)+\\)\\)" local_sheets "${neutral}")
    lint_positions("${neutral}" local_sheet_pos ${local_sheets})
    set(candidate_texts ${qss_blocks})
    set(candidate_pos ${qss_block_pos})
    set(candidate_is_sheet "")
    foreach(block IN LISTS qss_blocks)
        list(APPEND candidate_is_sheet 0)
    endforeach()
    set(sheet_index 0)
    foreach(sheet IN LISTS local_sheets)
        list(GET local_sheet_pos ${sheet_index} sheet_pos)
        math(EXPR sheet_index "${sheet_index} + 1")
        if(NOT sheet MATCHES "{")
            list(APPEND candidate_texts "{${sheet}}")
            list(APPEND candidate_pos ${sheet_pos})
            list(APPEND candidate_is_sheet 1)
        endif()
    endforeach()

    set(candidate_index 0)
    foreach(block IN LISTS candidate_texts)
        list(GET candidate_pos ${candidate_index} block_pos)
        list(GET candidate_is_sheet ${candidate_index} block_is_sheet)
        math(EXPR candidate_index "${candidate_index} + 1")

        # Rule d: Qt silently drops a QSS border-radius larger than half the
        # box, leaving square corners. Checked per rule block that declares a height.
        string(REGEX MATCH "border-radius:[ \t]*([0-9]+)px" radius_decl "${block}")
        if(radius_decl)
            set(radius ${CMAKE_MATCH_1})
            # QSS heights are content heights: add vertical padding and border.
            set(extra 0)
            string(REGEX MATCH "padding:[ \t]*([0-9]+)px" padding_decl "${block}")
            if(padding_decl)
                math(EXPR extra "${extra} + 2 * ${CMAKE_MATCH_1}")
            endif()
            string(REGEX MATCH "border:[ \t]*([0-9]+)px" border_decl "${block}")
            if(border_decl)
                math(EXPR extra "${extra} + 2 * ${CMAKE_MATCH_1}")
            endif()
            foreach(dimension height min-height max-height)
                string(REGEX MATCH "(^|[^-a-z])${dimension}:[ \t]*([0-9]+)px" size_decl "${block}")
                if(size_decl)
                    math(EXPR size "${CMAKE_MATCH_2} + ${extra}")
                    math(EXPR twice "${radius} * 2")
                    if(twice GREATER size)
                        string(FIND "${block}" "${radius_decl}" inner)
                        math(EXPR decl_pos "${block_pos} + ${inner}")
                        lint_line_at("${neutral}" ${decl_pos} line)
                        string(APPEND violations
                            "  ${rel}:${line}: border-radius ${radius}px with ${dimension} ${size}px. Qt drops a radius above half the height and draws square corners; use at most ${size}/2.\n")
                    endif()
                endif()
            endforeach()
        endif()

        # Only blocks that declare a core QSS property are checked below, so
        # ordinary C++ blocks are never mistaken for stylesheets.
        if(NOT block_is_sheet AND NOT block MATCHES "(background|background-color|border|border-radius|padding|font-size|font-weight)[ \t]*:")
            continue()
        endif()

        # Rule e: properties Qt does not implement are dropped without a warning.
        set(scan_text "${block}")
        string(REGEX REPLACE "q(linear|radial|conical)gradient\\([^()]*(\\([^()]*\\)[^()]*)*\\)" "G" scan_text "${scan_text}")
        string(REGEX REPLACE "url\\([^)]*\\)" "U" scan_text "${scan_text}")
        string(REGEX MATCHALL "[{`\" \t\r\n]([a-z][a-z-]*)[ \t]*:" property_matches "${scan_text}")
        foreach(property_match IN LISTS property_matches)
            string(REGEX REPLACE "^[^a-z]*([a-z-]+)[ \t]*:$" "\\1" property "${property_match}")
            if(property IN_LIST qss_known_properties OR property MATCHES "^qproperty-")
                continue()
            endif()
            set(hint "Qt drops it without a warning; use the Qt API instead.")
            if(property STREQUAL "opacity")
                set(hint "QSS opacity only works on QToolTip; use QGraphicsOpacityEffect.")
            elseif(property STREQUAL "box-shadow")
                set(hint "Use QGraphicsDropShadowEffect.")
            elseif(property STREQUAL "cursor")
                set(hint "Use QWidget::setCursor().")
            elseif(property STREQUAL "transition")
                set(hint "Use QVariantAnimation or QPropertyAnimation.")
            elseif(property STREQUAL "gap")
                set(hint "Use QLayout::setSpacing().")
            elseif(property STREQUAL "line-height")
                set(hint "QSS has no line-height; set it in rich text or paint the lines yourself.")
            endif()
            string(FIND "${block}" "${property}" inner)
            math(EXPR decl_pos "${block_pos} + ${inner}")
            lint_line_at("${neutral}" ${decl_pos} line)
            string(APPEND violations
                "  ${rel}:${line}: '${property}' is not a Qt style sheet property. ${hint}\n")
        endforeach()

        # Rule f: rgb() takes 3 arguments, rgba() takes 4; Qt drops other forms.
        string(REGEX MATCHALL "rgba?\\([^()]*\\)" color_calls "${block}")
        foreach(color_call IN LISTS color_calls)
            string(REGEX MATCHALL "," commas "${color_call}")
            list(LENGTH commas comma_count)
            if(color_call MATCHES "^rgba")
                set(wanted 3)
                set(form "rgba(r, g, b, a)")
            else()
                set(wanted 2)
                set(form "rgb(r, g, b)")
            endif()
            if(NOT comma_count EQUAL wanted)
                string(FIND "${block}" "${color_call}" inner)
                math(EXPR decl_pos "${block_pos} + ${inner}")
                lint_line_at("${neutral}" ${decl_pos} line)
                string(APPEND violations
                    "  ${rel}:${line}: '${color_call}' has the wrong argument count. Qt drops the whole declaration without a warning; write ${form} with commas.\n")
            endif()
        endforeach()

        # Rule g: units Qt requires or forbids.
        string(REGEX MATCH "font-size:[ \t]*[0-9.]+[ \t]*[`}\"]" bare_font_size "${block}")
        if(bare_font_size)
            string(FIND "${block}" "font-size" inner)
            math(EXPR decl_pos "${block_pos} + ${inner}")
            lint_line_at("${neutral}" ${decl_pos} line)
            string(APPEND violations
                "  ${rel}:${line}: font-size without a unit. Qt drops it and keeps the inherited size; write the size in px (for example 13px).\n")
        endif()
        string(REGEX MATCH "font-weight:[ \t]*[0-9]+[ \t]*(px|pt|em)" unit_weight "${block}")
        if(unit_weight)
            string(FIND "${block}" "font-weight" inner)
            math(EXPR decl_pos "${block_pos} + ${inner}")
            lint_line_at("${neutral}" ${decl_pos} line)
            string(APPEND violations
                "  ${rel}:${line}: '${unit_weight}' gives font-weight a unit. Qt drops it; write a bare number (for example 600) or a keyword (bold).\n")
        endif()

        # Rule k (QSS half): per-widget QSS cannot follow the dynamic accent.
        if(NOT rel MATCHES "^src/theme/")
            string(REGEX MATCH "#1[Dd][Bb]954|#1[Ee][Dd]760" accent_literal "${block}")
            if(accent_literal)
                string(FIND "${block}" "${accent_literal}" inner)
                math(EXPR decl_pos "${block_pos} + ${inner}")
                lint_line_at("${neutral}" ${decl_pos} line)
                string(APPEND violations
                    "  ${rel}:${line}: accent green ${accent_literal} in per-widget QSS never follows the theme accent. Give the widget an objectName and style it in Theme::styleSheet(), which maps #1DB954 to the accent.\n")
            endif()
        endif()
    endforeach()

    # Rule h: a styled #objectName must be set somewhere, or the rule is dead.
    string(REGEX MATCHALL "Q[A-Za-z0-9]+#[A-Za-z][A-Za-z0-9_]*" selector_ids "${neutral}")
    list(REMOVE_DUPLICATES selector_ids)
    foreach(selector_id IN LISTS selector_ids)
        string(REGEX REPLACE "^[^#]*#" "" object_name "${selector_id}")
        string(FIND "${all_sources}" "\"${object_name}\"" name_pos)
        if(name_pos EQUAL -1)
            lint_line_of_name("${content}" "${selector_id}" line)
            string(APPEND violations
                "  ${rel}:${line}: selector '${selector_id}' styles an object name that no code ever sets. Fix the typo, or call setObjectName(QStringLiteral(\"${object_name}\")) on the widget, or delete the rule.\n")
        endif()
    endforeach()

    # Rule i: a styled [property=...] must be set somewhere.
    string(REGEX MATCHALL "Q[A-Za-z0-9]+(#[A-Za-z0-9_]+)?<[A-Za-z][A-Za-z0-9_]*=" property_selectors "${neutral}")
    list(REMOVE_DUPLICATES property_selectors)
    foreach(property_selector IN LISTS property_selectors)
        string(REGEX REPLACE "^.*<([A-Za-z0-9_]+)=$" "\\1" property_name "${property_selector}")
        string(FIND "${all_sources}" "\"${property_name}\"" property_pos)
        if(property_pos EQUAL -1)
            lint_line_of("${neutral}" "${property_selector}" line)
            string(REPLACE "<" "[" property_selector "${property_selector}")
            string(APPEND violations
                "  ${rel}:${line}: selector '${property_selector}' styles a dynamic property that no code ever sets. Fix the typo, or call setProperty(\"${property_name}\", value) on the widget, or delete the rule.\n")
        endif()
    endforeach()

    # Rule j: a rounded widget with a fixed size must be at least twice its radius.
    # j1: per-widget stylesheet radius against the same variable's setFixedSize/Height.
    string(REGEX MATCHALL "[A-Za-z_][A-Za-z0-9_]*->setStyleSheet\\(QStringLiteral\\((\"[^\"]*\"[ \t\r\n]*)+\\)\\)" owned_sheets "${neutral}")
    foreach(owned_sheet IN LISTS owned_sheets)
        string(REGEX MATCH "border-radius:[ \t]*([0-9]+)px" radius_decl "${owned_sheet}")
        if(NOT radius_decl)
            continue()
        endif()
        set(radius ${CMAKE_MATCH_1})
        string(REGEX REPLACE "->.*$" "" owner "${owned_sheet}")
        set(owner_min "")
        string(REGEX MATCH "${owner}->setFixedSize\\(([0-9]+),[ \t]*([0-9]+)\\)" fixed_size "${neutral}")
        if(fixed_size)
            if(CMAKE_MATCH_1 LESS CMAKE_MATCH_2)
                set(owner_min ${CMAKE_MATCH_1})
            else()
                set(owner_min ${CMAKE_MATCH_2})
            endif()
        endif()
        string(REGEX MATCH "${owner}->setFixedHeight\\(([0-9]+)\\)" fixed_height "${neutral}")
        if(fixed_height AND (owner_min STREQUAL "" OR CMAKE_MATCH_1 LESS owner_min))
            set(owner_min ${CMAKE_MATCH_1})
        endif()
        math(EXPR twice "${radius} * 2")
        if(NOT owner_min STREQUAL "" AND twice GREATER owner_min)
            lint_line_of("${neutral}" "${owned_sheet}" line)
            string(APPEND violations
                "  ${rel}:${line}: ${owner} has border-radius ${radius}px but a fixed size of ${owner_min}px. Qt drops a radius above half the box and draws square corners; use at most ${owner_min}/2.\n")
        endif()
    endforeach()
    # j2: objectName styled with a radius in QSS against the same variable's fixed size.
    string(REGEX MATCHALL "[A-Za-z_][A-Za-z0-9_]*->setObjectName\\(QStringLiteral\\(\"[A-Za-z0-9_]+\"\\)\\)" named_widgets "${neutral}")
    foreach(named_widget IN LISTS named_widgets)
        string(REGEX REPLACE "->.*$" "" owner "${named_widget}")
        string(REGEX REPLACE "^.*QStringLiteral\\(\"([A-Za-z0-9_]+)\"\\)\\)$" "\\1" object_name "${named_widget}")
        if(NOT DEFINED lint_min_radius_${object_name})
            continue()
        endif()
        set(radius ${lint_min_radius_${object_name}})
        set(owner_min "")
        string(REGEX MATCH "${owner}->setFixedSize\\(([0-9]+),[ \t]*([0-9]+)\\)" fixed_size "${neutral}")
        if(fixed_size)
            if(CMAKE_MATCH_1 LESS CMAKE_MATCH_2)
                set(owner_min ${CMAKE_MATCH_1})
            else()
                set(owner_min ${CMAKE_MATCH_2})
            endif()
        endif()
        string(REGEX MATCH "${owner}->setFixedHeight\\(([0-9]+)\\)" fixed_height "${neutral}")
        if(fixed_height AND (owner_min STREQUAL "" OR CMAKE_MATCH_1 LESS owner_min))
            set(owner_min ${CMAKE_MATCH_1})
        endif()
        math(EXPR twice "${radius} * 2")
        if(NOT owner_min STREQUAL "" AND twice GREATER owner_min)
            lint_line_of("${content}" "${named_widget}" line)
            string(APPEND violations
                "  ${rel}:${line}: #${object_name} is styled with border-radius ${radius}px in QSS but ${owner} has a fixed size of ${owner_min}px. Qt drops a radius above half the box and draws square corners; enlarge the widget or lower the radius.\n")
        endif()
    endforeach()

    # Rule k (C++ half): #1ED760 is the stylesheet's accent hover mapping; C++
    # painting must ask the theme instead of hardcoding it.
    if(NOT rel MATCHES "^src/theme/")
        string(REGEX MATCH "#1[Ee][Dd]760" hover_green "${content}")
        if(hover_green)
            lint_line_of("${content}" "${hover_green}" line)
            string(APPEND violations
                "  ${rel}:${line}: #1ED760 hardcoded in C++ does not follow the theme accent. Use Theme::accentBright() (or Theme::accent()).\n")
        endif()
    endif()

    # Rule l: user-visible text must go through tr() (or
    # QCoreApplication::translate outside a QObject) or it never translates.
    string(REGEX MATCHALL "(ModalDialog::[a-zA-Z]+\\([^;]*|QFileDialog::get[a-zA-Z]+\\([^;]*|(setText|setToolTip|setPlaceholderText|setWindowTitle|addAction|addMenu|noticeShown|statusChanged)\\()QStringLiteral\\(\"[A-Z][a-z']+[\" ,.!?]" untranslated_hits "${content}")
    foreach(hit IN LISTS untranslated_hits)
        if(hit MATCHES "QStringLiteral\\(\"Moodify\"$")
            continue()
        endif()
        lint_line_of("${content}" "${hit}" line)
        string(APPEND violations
            "  ${rel}:${line}: user-visible text in QStringLiteral(...) is not translatable. Use tr(\"...\") (QCoreApplication::translate(\"Context\", \"...\") outside a QObject).\n")
    endforeach()

    # Rule m: a dialog the user must dismiss only to learn that something
    # worked. Successes go to the player bar; dialogs are for errors and choices.
    string(REGEX MATCHALL "ModalDialog::inform\\([^;]*tr\\(\"[^\"]*([Ss]aved|[Ii]mported|[Ee]xported|[Cc]opied|[Dd]one|[Cc]leared|[Rr]emoved|[Dd]eleted)\"" success_hits "${content}")
    foreach(hit IN LISTS success_hits)
        lint_line_of("${content}" "${hit}" line)
        string(APPEND violations
            "  ${rel}:${line}: a dialog that only reports a success. Show it with emit PlayerController::instance()->noticeShown(text) and keep ModalDialog for errors and decisions.\n")
    endforeach()

    # Rule n: "%n ...(s)" reads "1 track(s)" unless English plural forms exist.
    string(REGEX MATCHALL "tr\\(\"[^\"]*%n[^\"]*\\(s\\)[^\"]*\"" plural_hits "${content}")
    foreach(hit IN LISTS plural_hits)
        string(REGEX REPLACE "^tr\\(\"(.*)\"$" "\\1" plural_text "${hit}")
        string(FIND "${lint_en_ts}" "<source>${plural_text}</source>" plural_pos)
        if(plural_pos EQUAL -1)
            lint_line_of("${content}" "${hit}" line)
            string(APPEND violations
                "  ${rel}:${line}: \"${plural_text}\" has no English plural forms, so it shows \"(s)\". Add it to translations/moodify_en.ts (lupdate -pluralonly src -ts <temp>.ts, then copy the entry).\n")
        endif()
    endforeach()

    # Rule o: a translated piece glued to other text, like tr(" (host)"), cannot
    # be reordered or conjugated by a translator.
    string(REGEX MATCHALL "tr\\(\"[ .,;:][^\"]*\"" fragment_hits "${content}")
    foreach(hit IN LISTS fragment_hits)
        lint_line_of("${content}" "${hit}" line)
        string(APPEND violations
            "  ${rel}:${line}: ${hit}) is a sentence fragment. Translate the whole sentence with %1 placeholders instead of appending pieces.\n")
    endforeach()

    # Rule p: no em dashes. Raw strings are exempt: patterns match them in titles.
    string(REGEX REPLACE "R\"\\([^\n]*" "" dash_text "${content}")
    string(FIND "${dash_text}" "—" dash_pos)
    if(NOT dash_pos EQUAL -1)
        string(SUBSTRING "${dash_text}" 0 ${dash_pos} dash_before)
        string(REGEX MATCHALL "\n" dash_lines "${dash_before}")
        list(LENGTH dash_lines line)
        math(EXPR line "${line} + 1")
        string(APPEND violations
            "  ${rel}:${line}: em dash. Split the sentence, or use a comma, colon or parentheses.\n")
    endif()
endforeach()

if(violations)
    message(FATAL_ERROR "StyleLint failed:\n${violations}")
endif()
