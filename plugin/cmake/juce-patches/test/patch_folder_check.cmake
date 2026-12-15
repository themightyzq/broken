# The juce_patch_folder test: zq_add_patched_juce_subdirectory on a stand-in JUCE submodule, in a
# throwaway project (no compiler needed). Proves an empty patch folder configures (the day JUCE ships
# a fix and its .patch is deleted), a JUCE change re-makes the mirror (files JUCE deleted do not
# linger), and the build re-configures by itself when JUCE's CMakeLists.txt or a patch changes.
#
#   cmake -DZQ_JUCE_PATCHES_DIR=<this folder> -DWORK_DIR=<scratch folder> -P patch_folder_check.cmake
cmake_minimum_required(VERSION 3.22)

if(NOT ZQ_JUCE_PATCHES_DIR OR NOT WORK_DIR)
    message(FATAL_ERROR "usage: cmake -DZQ_JUCE_PATCHES_DIR=<dir> -DWORK_DIR=<dir> -P patch_folder_check.cmake")
endif()

set(root "${WORK_DIR}/juce-patch-folder-check")
file(REMOVE_RECURSE "${root}")

# A patch folder holding the scripts and no .patch file.
file(COPY "${ZQ_JUCE_PATCHES_DIR}/JucePatches.cmake" "${ZQ_JUCE_PATCHES_DIR}/ApplyJucePatches.cmake"
     DESTINATION "${root}/project/patches")

# A stand-in JUCE: what add_subdirectory needs, plus one file a later JUCE deletes.
file(WRITE "${root}/project/juce/CMakeLists.txt" "project(JUCE VERSION 8.0.0 LANGUAGES NONE)\n")
file(WRITE "${root}/project/juce/modules/kept.h" "// kept\n")
file(WRITE "${root}/project/juce/modules/removed_later.h" "// JUCE deletes this in the next version\n")

file(WRITE "${root}/project/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.22)
project(PatchFolderCheck LANGUAGES NONE)
include(patches/JucePatches.cmake)
zq_add_patched_juce_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/juce)
]=])

set(failures 0)
macro(check condition message)
    if(${condition})
        message(STATUS "ok   ${message}")
    else()
        message(STATUS "FAIL ${message}")
        math(EXPR failures "${failures} + 1")
    endif()
endmacro()

function(configure out_result out_log)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -S "${root}/project" -B "${root}/build" -G "Unix Makefiles"
        RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE log)
    set(${out_result} "${result}" PARENT_SCOPE)
    set(${out_log} "${log}" PARENT_SCOPE)
endfunction()

# 1. No .patch file at all: the configure must still work.
configure(result log)
if(result EQUAL 0)
    set(empty_ok TRUE)
else()
    set(empty_ok FALSE)
    message(STATUS "configure output:\n${log}")
endif()
check(empty_ok "an empty patch folder configures")

set(mirror "${root}/build/juce-patched")
if(EXISTS "${mirror}/modules/removed_later.h")
    set(mirrored TRUE)
else()
    set(mirrored FALSE)
endif()
check(mirrored "the mirror holds the stand-in JUCE")

# 2. The build re-configures by itself when JUCE's CMakeLists.txt or a patch changes.
set(depends_file "${root}/build/CMakeFiles/Makefile.cmake")
set(depends "")
if(EXISTS "${depends_file}")
    file(READ "${depends_file}" depends)
endif()
string(FIND "${depends}" "${root}/project/juce/CMakeLists.txt" at_juce)
string(FIND "${depends}" "${root}/project/patches/ApplyJucePatches.cmake" at_apply)
if(NOT at_juce EQUAL -1)
    set(dep_juce TRUE)
else()
    set(dep_juce FALSE)
endif()
if(NOT at_apply EQUAL -1)
    set(dep_apply TRUE)
else()
    set(dep_apply FALSE)
endif()
check(dep_juce "JUCE's own CMakeLists.txt re-runs the configure when it changes")
check(dep_apply "the patch script re-runs the configure when it changes")
string(FIND "${depends}" "VerifyGlobs.cmake" at_glob)
if(NOT at_glob EQUAL -1)
    set(dep_glob TRUE)
else()
    set(dep_glob FALSE)
endif()
check(dep_glob "adding or deleting a .patch file re-runs the configure (globbed with CONFIGURE_DEPENDS)")

# 3. A new JUCE version deletes a file: after the re-configure the mirror must not keep it.
file(REMOVE "${root}/project/juce/modules/removed_later.h")
file(WRITE "${root}/project/juce/CMakeLists.txt" "project(JUCE VERSION 8.0.1 LANGUAGES NONE)\n")
configure(result log)
if(result EQUAL 0)
    set(reconfigured TRUE)
else()
    set(reconfigured FALSE)
    message(STATUS "configure output:\n${log}")
endif()
check(reconfigured "the build re-configures after the JUCE change")
if(EXISTS "${mirror}/modules/removed_later.h")
    set(gone FALSE)
else()
    set(gone TRUE)
endif()
check(gone "a file the new JUCE deleted is gone from the mirror")
if(EXISTS "${mirror}/modules/kept.h")
    set(kept TRUE)
else()
    set(kept FALSE)
endif()
check(kept "the files JUCE kept are still in the mirror")

file(REMOVE_RECURSE "${root}")
if(failures GREATER 0)
    message(FATAL_ERROR "juce_patch_folder: ${failures} check(s) failed")
endif()
message(STATUS "juce_patch_folder: all checks passed")
