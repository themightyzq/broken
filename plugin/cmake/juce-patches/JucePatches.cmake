# JUCE fixes this project carries until a JUCE release has them. Why, and when to delete this
# folder: README.md beside this file. The JUCE sources the project versions are never edited:
# only a JUCE copy inside the build folder is patched.
include_guard(GLOBAL)

set(ZQ_JUCE_PATCHES_DIR "${CMAKE_CURRENT_LIST_DIR}")

# An existing build folder re-configures by itself when a patch is added, changed or deleted, or
# when these scripts change. The glob's CONFIGURE_DEPENDS makes every build re-check the folder.
function(zq_juce_patches_configure_depends)
    file(GLOB patches CONFIGURE_DEPENDS "${ZQ_JUCE_PATCHES_DIR}/*.patch")
    set_property(DIRECTORY "${CMAKE_SOURCE_DIR}" APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        ${patches}
        "${ZQ_JUCE_PATCHES_DIR}/ApplyJucePatches.cmake"
        "${ZQ_JUCE_PATCHES_DIR}/JucePatches.cmake")
endfunction()

# Applies the patches to a JUCE tree inside this build folder (FetchContent's or CPM's download,
# or the mirror below), at configure time, before anything compiles. Already-applied patches are
# skipped; one that cannot be applied stops the configure.
function(zq_apply_juce_patches juce_source_dir)
    get_filename_component(juce_source_dir "${juce_source_dir}" ABSOLUTE)
    file(RELATIVE_PATH inside "${CMAKE_BINARY_DIR}" "${juce_source_dir}")
    if(inside MATCHES "^\\.\\./" OR IS_ABSOLUTE "${inside}")
        message(FATAL_ERROR
            "JUCE comes from ${juce_source_dir}, outside this build folder (a FETCHCONTENT_SOURCE_DIR_JUCE "
            "or CPM_SOURCE_CACHE setting?). The build patches only its own JUCE copy, never a shared or "
            "versioned one; clear that setting and configure again.")
    endif()
    zq_juce_patches_configure_depends()
    execute_process(
        COMMAND "${CMAKE_COMMAND}" "-DJUCE_SOURCE_DIR=${juce_source_dir}"
                -P "${ZQ_JUCE_PATCHES_DIR}/ApplyJucePatches.cmake"
        RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "Could not apply the JUCE patches in ${ZQ_JUCE_PATCHES_DIR} to ${juce_source_dir}")
    endif()
endfunction()

# For a JUCE git submodule, in place of add_subdirectory(JUCE). The submodule is versioned with
# the project, so it stays untouched: its files are mirrored into <build>/juce-patched (copying
# only files whose timestamps changed, on every configure, so moving the submodule is picked up),
# the files a patch changes are patched in a staging folder and copied over only when their text
# differs (a re-configure recompiles nothing), and JUCE is added from the mirror.
# When JUCE itself changes (its CMakeLists.txt, which carries the version, or the submodule's
# commit), the configure re-runs by itself and the mirror is made again from scratch, so files the
# new JUCE deleted do not linger in it.
function(zq_add_patched_juce_subdirectory submodule_dir)
    get_filename_component(submodule_dir "${submodule_dir}" ABSOLUTE)
    set(mirror "${CMAKE_BINARY_DIR}/juce-patched")
    set(stage "${CMAKE_BINARY_DIR}/juce-patch-stage")
    set(mirror_id_file "${CMAKE_BINARY_DIR}/juce-patched.id")

    zq_juce_patches_configure_depends()

    # Which JUCE this is: the hash of its CMakeLists.txt, plus the submodule's commit when it is a
    # git checkout (a JUCE copy without .git has only the hash).
    file(MD5 "${submodule_dir}/CMakeLists.txt" juce_id)
    set(juce_depends "${submodule_dir}/CMakeLists.txt")
    if(EXISTS "${submodule_dir}/.git")
        find_program(ZQ_GIT_EXECUTABLE NAMES git)
        if(ZQ_GIT_EXECUTABLE)
            execute_process(COMMAND "${ZQ_GIT_EXECUTABLE}" -C "${submodule_dir}" rev-parse HEAD --absolute-git-dir
                OUTPUT_VARIABLE git_out RESULT_VARIABLE git_result ERROR_QUIET
                OUTPUT_STRIP_TRAILING_WHITESPACE)
            if(git_result EQUAL 0)
                string(REPLACE "\n" ";" git_lines "${git_out}")
                list(GET git_lines 0 juce_head)
                list(GET git_lines 1 juce_git_dir)
                string(APPEND juce_id " ${juce_head}")
                if(EXISTS "${juce_git_dir}/HEAD")
                    list(APPEND juce_depends "${juce_git_dir}/HEAD")
                endif()
            endif()
        endif()
    endif()
    set_property(DIRECTORY "${CMAKE_SOURCE_DIR}" APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${juce_depends})

    # A build folder made before this rule has a mirror and no id: adopt the mirror as it is
    # rather than rebuild all of JUCE once for nothing.
    if(EXISTS "${mirror_id_file}")
        file(READ "${mirror_id_file}" mirrored_id)
        if(NOT mirrored_id STREQUAL juce_id)
            message(STATUS "JUCE changed: making ${mirror} again from scratch")
            file(REMOVE_RECURSE "${mirror}")
        endif()
    elseif(EXISTS "${mirror}")
        message(STATUS "Adopting the existing JUCE mirror in ${mirror}")
    endif()

    file(GLOB patches "${ZQ_JUCE_PATCHES_DIR}/*.patch")
    set(patched_files "")
    foreach(patch IN LISTS patches)
        file(STRINGS "${patch}" lines REGEX "^\\+\\+\\+ b/")
        foreach(line IN LISTS lines)
            string(REGEX REPLACE "^\\+\\+\\+ b/" "" path "${line}")
            list(APPEND patched_files "${path}")
        endforeach()
    endforeach()
    list(REMOVE_DUPLICATES patched_files)

    # Top-level folders the build never reads, the submodule's .git pointer file, and the files
    # the patches change (they come from the stage). REGEX matches the full source path, which
    # CMake lowercases first on macOS and Windows.
    set(exclusions)
    foreach(rel IN LISTS patched_files ITEMS .git .github examples docs)
        string(REGEX REPLACE "([][+.*()^$?|\\\\])" "\\\\\\1" escaped "${submodule_dir}/${rel}")
        if(APPLE OR WIN32)
            string(TOLOWER "${escaped}" escaped)
        endif()
        list(APPEND exclusions REGEX "^${escaped}$" EXCLUDE)
    endforeach()
    file(COPY "${submodule_dir}/" DESTINATION "${mirror}" ${exclusions})

    file(REMOVE_RECURSE "${stage}")
    foreach(path IN LISTS patched_files)
        get_filename_component(dir "${stage}/${path}" DIRECTORY)
        file(MAKE_DIRECTORY "${dir}")
        file(COPY_FILE "${submodule_dir}/${path}" "${stage}/${path}")
    endforeach()
    # No patch (the folder kept for its test after JUCE shipped the fixes): nothing to apply.
    if(patched_files)
        zq_apply_juce_patches("${stage}")
    endif()
    foreach(path IN LISTS patched_files)
        get_filename_component(dir "${mirror}/${path}" DIRECTORY)
        file(MAKE_DIRECTORY "${dir}")
        file(COPY_FILE "${stage}/${path}" "${mirror}/${path}" ONLY_IF_DIFFERENT)
    endforeach()

    file(WRITE "${mirror_id_file}" "${juce_id}")

    add_subdirectory("${mirror}" "${CMAKE_BINARY_DIR}/juce-build")
endfunction()

# The test for the oversized-block patch (macOS only): a tiny stereo VST3 built with this
# project's JUCE (never installed, never shipped) and a host that announces 512-sample blocks,
# then sends bigger ones. It goes red on unpatched JUCE: see test/vst3_oversize_check.cpp.
function(zq_add_vst3_oversize_test)
    if(NOT APPLE)
        return()
    endif()

    # juce_patch_folder: the patch scripts on a stand-in JUCE (test/patch_folder_check.cmake). An
    # empty patch folder configures, and a JUCE change re-configures and re-makes the mirror.
    add_test(NAME juce_patch_folder
        COMMAND "${CMAKE_COMMAND}" "-DZQ_JUCE_PATCHES_DIR=${ZQ_JUCE_PATCHES_DIR}"
                "-DWORK_DIR=${CMAKE_BINARY_DIR}/juce-patch-test"
                -P "${ZQ_JUCE_PATCHES_DIR}/test/patch_folder_check.cmake")

    juce_add_plugin(ZQJuceOversizeProbe
        COMPANY_NAME "ZQ SFX"
        PRODUCT_NAME "ZQ JUCE Oversize Probe"
        BUNDLE_ID "com.zqsfx.test.oversizeprobe"
        PLUGIN_MANUFACTURER_CODE ZQSF
        PLUGIN_CODE Zovs
        FORMATS VST3
        IS_SYNTH FALSE
        NEEDS_MIDI_INPUT FALSE
        NEEDS_MIDI_OUTPUT FALSE
        COPY_PLUGIN_AFTER_BUILD FALSE)
    target_sources(ZQJuceOversizeProbe PRIVATE "${ZQ_JUCE_PATCHES_DIR}/test/oversize_probe.cpp")
    target_compile_definitions(ZQJuceOversizeProbe PUBLIC
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
    target_link_libraries(ZQJuceOversizeProbe
        PRIVATE juce::juce_audio_processors
        PUBLIC juce::juce_recommended_config_flags)

    juce_add_console_app(zq_vst3_oversize_check PRODUCT_NAME "zq_vst3_oversize_check")
    target_sources(zq_vst3_oversize_check PRIVATE "${ZQ_JUCE_PATCHES_DIR}/test/vst3_oversize_check.cpp")
    target_compile_definitions(zq_vst3_oversize_check PRIVATE
        JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_AU=0 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(zq_vst3_oversize_check
        PRIVATE juce::juce_audio_processors
        PUBLIC juce::juce_recommended_config_flags)
    # The fast checks build only the programs CTest runs, so the host pulls the probe in.
    add_dependencies(zq_vst3_oversize_check ZQJuceOversizeProbe_VST3)
    # Outside every <target>_artefacts folder, so no script that collects a project's bundles
    # (install, release zip, the Hub installer) can pick the test VST3 up. Set on the shared-code
    # target only: JUCE derives the VST3 target's folder from it (adding /VST3), and its
    # moduleinfo step looks there.
    set(test_out "${CMAKE_BINARY_DIR}/juce-patch-test/$<CONFIG>")
    set_target_properties(ZQJuceOversizeProbe zq_vst3_oversize_check PROPERTIES
        ARCHIVE_OUTPUT_DIRECTORY "${test_out}"
        LIBRARY_OUTPUT_DIRECTORY "${test_out}"
        RUNTIME_OUTPUT_DIRECTORY "${test_out}")

    add_test(NAME juce_vst3_oversized_block
        COMMAND zq_vst3_oversize_check "$<TARGET_BUNDLE_DIR:ZQJuceOversizeProbe_VST3>")
    # Guard Malloc puts every allocation against an unmapped page, so the first write past a
    # buffer's end crashes the test instead of quietly damaging the heap.
    set_tests_properties(juce_vst3_oversized_block PROPERTIES
        TIMEOUT 300
        ENVIRONMENT "DYLD_INSERT_LIBRARIES=/usr/lib/libgmalloc.dylib")
endfunction()
