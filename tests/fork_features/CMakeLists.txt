cmake_minimum_required(VERSION 3.24)
project(advancedfx_fork_feature_tests LANGUAGES CXX)

# Release builds define NDEBUG; regression fixtures rely on assert expressions
# executing their setup and checks, so explicitly re-enable assertions for tests.
if(MSVC)
    add_compile_options(/UNDEBUG)
else()
    add_compile_options(-UNDEBUG)
endif()

# Use the exact parser revision used by the production AfxHookSource target.
include(FetchContent)
set(TFDEMO_BUILD_C_API OFF CACHE BOOL "" FORCE)
set(TFDEMO_BUILD_NET OFF CACHE BOOL "" FORCE)
set(TFDEMO_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(TFDEMO_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(TFDEMO_BUILD_FUZZERS OFF CACHE BOOL "" FORCE)
set(TFDEMO_INSTALL OFF CACHE BOOL "" FORCE)
if(DEFINED BUILD_SHARED_LIBS)
    set(_AFX_TEST_RESTORE_BUILD_SHARED_LIBS "${BUILD_SHARED_LIBS}")
    set(_AFX_TEST_RESTORE_BUILD_SHARED_LIBS_DEFINED TRUE)
endif()
set(BUILD_SHARED_LIBS OFF)
FetchContent_Declare(tf_demo_parser_cpp
    GIT_REPOSITORY https://github.com/davenonymous/tf-demo-parser-cpp.git
    GIT_TAG b2195ca9ded8ab3b8d16c8b09775857d8418e2fb
    GIT_SHALLOW FALSE
)
FetchContent_MakeAvailable(tf_demo_parser_cpp)
if(_AFX_TEST_RESTORE_BUILD_SHARED_LIBS_DEFINED)
    set(BUILD_SHARED_LIBS "${_AFX_TEST_RESTORE_BUILD_SHARED_LIBS}")
else()
    unset(BUILD_SHARED_LIBS)
endif()
unset(_AFX_TEST_RESTORE_BUILD_SHARED_LIBS)
unset(_AFX_TEST_RESTORE_BUILD_SHARED_LIBS_DEFINED)
set(CMAKE_CXX_STANDARD 17)
enable_testing()

# Build-profile table and optional real-engine.dll verification for global demo timescale.
add_executable(cinematic_timebuilds_tests native/cinematic_timebuilds.cpp)
target_include_directories(cinematic_timebuilds_tests PRIVATE ../..)
add_test(NAME cinematic_timebuilds_regressions COMMAND cinematic_timebuilds_tests)

add_executable(cinematic_tests native/camera_core.cpp ../../shared/CamPath.cpp ../../shared/AfxMath.cpp ../../shared/MirvCampath.cpp)
target_include_directories(cinematic_tests PRIVATE ../.. ../../AfxHookSource)
if(NOT MSVC)
    target_compile_definitions(cinematic_tests PRIVATE abstract=)
    target_compile_options(cinematic_tests PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/support/msvc_crt_compat.h)
endif()
add_test(NAME camera_core COMMAND cinematic_tests)

if(UNIX AND DEFINED AFX_IMGUI_SOURCE_DIR)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME camera_overlay_gui COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/overlay_interactions.py" --imgui-dir "${AFX_IMGUI_SOURCE_DIR}" --build-dir "${CMAKE_CURRENT_BINARY_DIR}/overlay-gui")
endif()

add_executable(sequencer_tests native/sequencer.cpp ../../shared/PlayerRepair.cpp ../../shared/CommandSystem.cpp ../../shared/DemoTimeline.cpp ../../shared/DemoTimelineAnalysis.cpp ../../shared/AfxMath.cpp ../../shared/AfxConsole.cpp)
target_include_directories(sequencer_tests PRIVATE ../.. ../../AfxHookSource)
if(NOT MSVC)
    target_compile_definitions(sequencer_tests PRIVATE abstract=)
    target_compile_options(sequencer_tests PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/support/msvc_crt_compat.h)
endif()
add_test(NAME sequencer_core COMMAND sequencer_tests)

add_executable(scene_cache_tests native/scene_cache.cpp ../../shared/AfxMath.cpp)
if(NOT MSVC)
    target_compile_definitions(scene_cache_tests PRIVATE abstract=)
    target_compile_options(scene_cache_tests PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/support/msvc_crt_compat.h)
endif()
target_include_directories(scene_cache_tests PRIVATE ../.. ../../AfxHookSource)
add_test(NAME scene_cache_core COMMAND scene_cache_tests)

# Independent persistence tests for the Demo Library, native TF2 bookmarks,
# and curated collections. Network entity reconstruction is deliberately not
# linked here; the test executable fails if the parser-backed hooks are called.
add_executable(demo_storage_tests
    native/demo_storage.cpp
    ../../shared/DemoBookmarks.cpp
    ../../shared/DemoCollections.cpp
    ../../shared/DemoLibrary.cpp
    ../../shared/DemoLibrarySearch.cpp
    ../../shared/DemoLibraryCatalog.cpp
    ../../shared/DemoLibrarySettings.cpp
    ../../shared/DemoLibraryCache.cpp
    ../../shared/DemoTimeline.cpp
    ../../shared/DemoTimelineAnalysis.cpp
)
target_include_directories(demo_storage_tests PRIVATE ../.. ../../AfxHookSource)
if(NOT MSVC)
    target_compile_definitions(demo_storage_tests PRIVATE abstract=)
    target_compile_options(demo_storage_tests PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/support/msvc_crt_compat.h)
endif()
add_test(NAME demo_storage_regressions COMMAND demo_storage_tests)

# Parser-backed network reconstruction regression. Unlike the persistence
# target above, this links the real tfdemo parser and production EntityState pass.
add_executable(demo_entity_state_parser_tests
    native/demo_entity_state.cpp
    ../../shared/DemoEntityState.cpp
    ../../shared/DemoTimeline.cpp
    ../../shared/DemoTimelineAnalysis.cpp
)
target_include_directories(demo_entity_state_parser_tests PRIVATE
    ../..
    ../../AfxHookSource
    "${tf_demo_parser_cpp_SOURCE_DIR}/tests"
)
target_link_libraries(demo_entity_state_parser_tests PRIVATE tfdemo::tfdemo)
if(NOT MSVC)
    target_compile_definitions(demo_entity_state_parser_tests PRIVATE abstract=)
    target_compile_options(demo_entity_state_parser_tests PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/support/msvc_crt_compat.h)
endif()
add_test(NAME demo_entity_state_parser_regressions COMMAND demo_entity_state_parser_tests)

# CPU-only world-space label slot allocator used by CampathDrawer.
add_executable(campath_label_layout_tests
    native/campath_label_layout.cpp
    ../../AfxHookSource/CampathLabelLayout.cpp
)
target_include_directories(campath_label_layout_tests PRIVATE ../.. ../../AfxHookSource)
add_test(NAME campath_label_layout_regressions COMMAND campath_label_layout_tests)

# Pure demo/client time conversion used by the engine-facing MirvCommands adapters.
add_executable(demo_playback_clock_tests
    native/demo_playback_clock.cpp
    ../../shared/DemoPlaybackClock.cpp
)
target_include_directories(demo_playback_clock_tests PRIVATE ../.. ../../AfxHookSource)
add_test(NAME demo_playback_clock_regressions COMMAND demo_playback_clock_tests)

# Portable Sniper POV condition-bit semantics used by the TF2/TF2C render hook.
add_executable(tf2_sniper_pov_tests native/tf2_sniper_pov.cpp)
target_include_directories(tf2_sniper_pov_tests PRIVATE ../..)
add_test(NAME tf2_sniper_pov_conditions COMMAND tf2_sniper_pov_tests)

# POV deathcam and player-overlay policy is kept portable so its demo/HLTV/player
# scope can be regression-tested independently from the engine-facing hooks.
add_executable(tf2_pov_fix_tests native/tf2_pov_fixes.cpp)
target_include_directories(tf2_pov_fix_tests PRIVATE ../..)
add_test(NAME tf2_pov_demo_fixes COMMAND tf2_pov_fix_tests)

# Pure campath demo-seek progression used by the engine-facing MirvCommands adapter.
add_executable(demo_seek_state_tests
    native/demo_seek_state.cpp
    ../../shared/DemoSeekState.cpp
)
target_include_directories(demo_seek_state_tests PRIVATE ../..)
add_test(NAME demo_seek_state_regressions COMMAND demo_seek_state_tests)

if(UNIX)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME overlay_source_extract COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/overlay_source_extract_checks.py")
    add_test(NAME camera_project_transitions COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/camera_project.py" --build-dir "${CMAKE_CURRENT_BINARY_DIR}/camera-project-transitions")
    add_test(NAME tf2_native_render COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/tf2_native_render.py" --sanitize --build-dir "${CMAKE_CURRENT_BINARY_DIR}/tf2-native-render")
    add_test(NAME recording_outputs COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/recording_outputs.py" --sanitize --build-dir "${CMAKE_CURRENT_BINARY_DIR}/recording-outputs")
    add_test(NAME tf2_attachment_sampling COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/tf2_attachment_sampling.py" --sanitize --build-dir "${CMAKE_CURRENT_BINARY_DIR}/tf2-attachment-sampling")
    add_test(NAME camera_interactions COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/camera_interactions.py" --sanitize --build-dir "${CMAKE_CURRENT_BINARY_DIR}/camera-interactions")
    add_test(NAME scene_capture_stage COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/scene_capture_stage.py")
    add_test(NAME scene_pose_native COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/scene_pose.py" --build-dir "${CMAKE_CURRENT_BINARY_DIR}/scene-pose-native")
    add_test(NAME overlay_input_native COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/overlay_input.py" --build-dir "${CMAKE_CURRENT_BINARY_DIR}/overlay-input-native")
endif()

if(UNIX)
    add_test(NAME dense_path_drawer COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/path_drawer.py")
endif()

if(MSVC)
    # The source uses MSVC-qualified member overrides; the Unix Python fixture
    # makes only that syntax adaptation before compiling the same test source.
    add_executable(sampler_tests native/sampler.cpp ../../shared/EasySampler.cpp)
    target_include_directories(sampler_tests PRIVATE ../.. ../../AfxHookSource)
    add_test(NAME sampler_core COMMAND sampler_tests)
endif()

add_executable(camera_motion_tests native/camera_motion.cpp ../../shared/AfxMath.cpp)
target_include_directories(camera_motion_tests PRIVATE ../.. ../../AfxHookSource)
if(NOT MSVC)
    target_compile_definitions(camera_motion_tests PRIVATE abstract=)
    target_compile_options(camera_motion_tests PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/support/msvc_crt_compat.h)
endif()
add_test(NAME camera_motion_core COMMAND camera_motion_tests)

if(UNIX)
    add_test(NAME gpu_capture_device COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/gpu_capture_device.py" --sanitize --build-dir "${CMAKE_CURRENT_BINARY_DIR}/gpu-capture-device")
    add_test(NAME sampler_backend_equivalence COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/sampler_backends.py" --sanitize --build-dir "${CMAKE_CURRENT_BINARY_DIR}/sampler-backends")
    add_test(NAME recording_fastpath COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/recording_fastpath.py" --sanitize --build-dir "${CMAKE_CURRENT_BINARY_DIR}/recording-fastpath")
    add_test(NAME capture_lifetime COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/capture_lifetime.py" --sanitize --build-dir "${CMAKE_CURRENT_BINARY_DIR}/capture-lifetime")
    add_test(NAME ffmpeg_diagnostics COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/ffmpeg_diagnostics.py" --sanitize --build-dir "${CMAKE_CURRENT_BINARY_DIR}/ffmpeg-diagnostics")
    add_test(NAME image_matte COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/image_matte.py" --sanitize --build-dir "${CMAKE_CURRENT_BINARY_DIR}/image-matte")
    add_test(NAME nvenc_color_alpha COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/nvenc_color_alpha.py" --build-dir "${CMAKE_CURRENT_BINARY_DIR}/nvenc-color-alpha")
    add_test(NAME player_holdout COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/player_holdout.py" --sanitize --build-dir "${CMAKE_CURRENT_BINARY_DIR}/player-holdout")
    add_test(NAME recorder_sound COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/recorder_sound.py")
    add_test(NAME recording_profile_persistence COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/recording_profile_persistence.py" --sanitize --build-dir "${CMAKE_CURRENT_BINARY_DIR}/recording-profile-persistence")
endif()

add_executable(campath_visualization_tests native/campath_visualization.cpp ../../shared/CamPath.cpp ../../shared/AfxMath.cpp)
target_include_directories(campath_visualization_tests PRIVATE ../.. ../../AfxHookSource)
if(NOT MSVC)
    target_compile_definitions(campath_visualization_tests PRIVATE abstract=)
    target_compile_options(campath_visualization_tests PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/support/msvc_crt_compat.h -UNDEBUG)
else()
    target_compile_options(campath_visualization_tests PRIVATE /UNDEBUG)
endif()
add_test(NAME campath_visualization COMMAND campath_visualization_tests)
