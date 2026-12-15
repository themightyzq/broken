# Applies every *.patch in this folder to a JUCE source tree, then checks each one is really in.
#
#   cmake -DJUCE_SOURCE_DIR=<JUCE tree> -P ApplyJucePatches.cmake
#
# Safe to run again: a patch already in the tree is skipped. A patch that neither applies nor is
# already there stops the configure, so a JUCE update that changed the patched code cannot slip
# through unpatched. Why this folder exists, and when to delete it: README.md beside this file.
cmake_minimum_required(VERSION 3.22)

if(NOT JUCE_SOURCE_DIR OR NOT IS_DIRECTORY "${JUCE_SOURCE_DIR}/modules")
    message(FATAL_ERROR "ApplyJucePatches: JUCE_SOURCE_DIR='${JUCE_SOURCE_DIR}' is not a JUCE tree")
endif()

find_program(ZQ_GIT_EXECUTABLE NAMES git REQUIRED)

file(GLOB zq_patches "${CMAKE_CURRENT_LIST_DIR}/*.patch")
list(SORT zq_patches)

# git apply looks for an enclosing repository and, inside one, reads paths from that
# repository's top and silently skips files outside the current folder. The ceiling stops it
# climbing above the JUCE tree (a JUCE copy inside a project's build folder would otherwise be
# "patched" as a no-op). JUCE ships these sources with CRLF line endings and the patch files are
# stored with LF, so whitespace at line ends is ignored when matching.
get_filename_component(zq_parent "${JUCE_SOURCE_DIR}" DIRECTORY)
set(zq_git ${CMAKE_COMMAND} -E env "GIT_CEILING_DIRECTORIES=${zq_parent}"
    ${ZQ_GIT_EXECUTABLE} apply --ignore-whitespace)

foreach(zq_patch IN LISTS zq_patches)
    get_filename_component(zq_name "${zq_patch}" NAME)

    execute_process(COMMAND ${zq_git} --reverse --check "${zq_patch}"
        WORKING_DIRECTORY "${JUCE_SOURCE_DIR}"
        RESULT_VARIABLE zq_already OUTPUT_QUIET ERROR_QUIET)

    if(NOT zq_already EQUAL 0)
        execute_process(COMMAND ${zq_git} "${zq_patch}"
            WORKING_DIRECTORY "${JUCE_SOURCE_DIR}"
            RESULT_VARIABLE zq_result ERROR_VARIABLE zq_error)
        if(NOT zq_result EQUAL 0)
            message(FATAL_ERROR
                "JUCE patch ${zq_name} does not apply to ${JUCE_SOURCE_DIR}:\n${zq_error}\n"
                "If JUCE was updated and the new version already has this fix, delete the patch "
                "file (see README.md in ${CMAKE_CURRENT_LIST_DIR}).")
        endif()
        message(STATUS "JUCE patch applied: ${zq_name}")
    endif()

    # Proof, not trust: the patch must now read as applied, and every line it adds must be in the
    # file it names (git can report success having touched nothing if it resolved paths wrongly).
    execute_process(COMMAND ${zq_git} --reverse --check "${zq_patch}"
        WORKING_DIRECTORY "${JUCE_SOURCE_DIR}"
        RESULT_VARIABLE zq_in ERROR_VARIABLE zq_error)
    if(NOT zq_in EQUAL 0)
        message(FATAL_ERROR "JUCE patch ${zq_name} is not in ${JUCE_SOURCE_DIR} after applying:\n${zq_error}")
    endif()

    file(STRINGS "${zq_patch}" zq_lines)
    set(zq_target "")
    foreach(zq_line IN LISTS zq_lines)
        if(zq_line MATCHES "^\\+\\+\\+ b/(.+)$")
            set(zq_target "${JUCE_SOURCE_DIR}/${CMAKE_MATCH_1}")
            if(NOT EXISTS "${zq_target}")
                message(FATAL_ERROR "JUCE patch ${zq_name} names ${CMAKE_MATCH_1}, which is not in ${JUCE_SOURCE_DIR}")
            endif()
            file(READ "${zq_target}" zq_text)
        elseif(zq_line MATCHES "^\\+(.*[^ \t\r].*)$" AND NOT zq_target STREQUAL "")
            string(STRIP "${CMAKE_MATCH_1}" zq_added)
            string(FIND "${zq_text}" "${zq_added}" zq_at)
            if(zq_at EQUAL -1)
                message(FATAL_ERROR "JUCE patch ${zq_name}: '${zq_added}' is missing from ${zq_target}")
            endif()
        endif()
    endforeach()
endforeach()
