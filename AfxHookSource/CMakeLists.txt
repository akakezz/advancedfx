cmake_minimum_required (VERSION 3.24)

project ("AfxHookSource")

###############################################################################
## BEGIN Shaders

add_custom_target(AfxHookSourceShaders
)

macro(add_shader name profile)
    add_custom_command(
        WORKING_DIRECTORY "${shaderbuilder_BINARY_DIR}"
        OUTPUT
            "${CMAKE_CURRENT_SOURCE_DIR}/../shaders/build/${name}.acs"
            "${CMAKE_CURRENT_SOURCE_DIR}/../shaders/build/${name}.h"
        DEPENDS
            shaderbuilder
            "${CMAKE_CURRENT_SOURCE_DIR}/../shaders/${name}.fxc"
        COMMAND
            ShaderBuilder.exe --profile "${profile}" --in "${CMAKE_CURRENT_SOURCE_DIR}/../shaders/${name}.fxc" --outPrefix "${CMAKE_CURRENT_SOURCE_DIR}/../shaders/build/${name}"
    )
    target_sources(AfxHookSourceShaders
        PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/../shaders/build/${name}.acs"
            "${CMAKE_CURRENT_SOURCE_DIR}/../shaders/build/${name}.h"
    )
endmacro()

add_shader("afx_line_vs20" "vs_2_0")
add_shader("afx_line_ps20" "ps_2_0")
add_shader("afx_drawtexture_ps20" "ps_2_0")

if(CMAKE_GENERATOR_PLATFORM STREQUAL "Win32")
    add_shader("afx_pgldraw_vs20" "vs_2_0")
    add_shader("afx_pgldraw_ps20" "ps_2_0")
    add_shader("afx_depth_ps20" "ps_2_0")
endif()

## END Shaders
###############################################################################

###############################################################################
## BEGIN protobuf

if(CMAKE_GENERATOR_PLATFORM STREQUAL "Win32")
    #find_package(protobuf CONFIG REQUIRED)
    include(${protobuf_SOURCE_DIR}/cmake/protobuf-generate.cmake)

    add_library(AfxHookSourceProtobufs OBJECT "${CMAKE_CURRENT_SOURCE_DIR}/../deps/release/prop/protobuf/csgo/netmessages.proto")

    target_link_libraries(AfxHookSourceProtobufs PUBLIC protobuf::libprotobuf)

    set(PROTO_BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/csgo")

    target_include_directories(AfxHookSourceProtobufs PUBLIC "$<BUILD_INTERFACE:${PROTO_BINARY_DIR}>")

    protobuf_generate(
        TARGET AfxHookSourceProtobufs
        IMPORT_DIRS "${protobuf_SOURCE_DIR}/src" "${CMAKE_CURRENT_SOURCE_DIR}/../deps/release/prop/protobuf/csgo"
        PROTOC_OUT_DIR "${PROTO_BINARY_DIR}")
endif()

## END protobuf
###############################################################################


add_library(AfxHookSource MODULE)

# Use the existing HLAE GUI/device backend for the TF2 camera workspace.
include(FetchContent)

# Source 1 / TF2 SendTable and PacketEntities decoder. Pin the exact source
# revision so demo interpretation cannot silently change with upstream main.
set(TFDEMO_BUILD_C_API OFF CACHE BOOL "" FORCE)
set(TFDEMO_BUILD_NET OFF CACHE BOOL "" FORCE)
set(TFDEMO_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(TFDEMO_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(TFDEMO_BUILD_FUZZERS OFF CACHE BOOL "" FORCE)
set(TFDEMO_INSTALL OFF CACHE BOOL "" FORCE)
# Keep the parser static even if the parent build enables BUILD_SHARED_LIBS.
if(DEFINED BUILD_SHARED_LIBS)
    set(_AFX_RESTORE_BUILD_SHARED_LIBS "${BUILD_SHARED_LIBS}")
    set(_AFX_RESTORE_BUILD_SHARED_LIBS_DEFINED TRUE)
endif()
set(BUILD_SHARED_LIBS OFF)
FetchContent_Declare(tf_demo_parser_cpp
    GIT_REPOSITORY https://github.com/davenonymous/tf-demo-parser-cpp.git
    GIT_TAG b2195ca9ded8ab3b8d16c8b09775857d8418e2fb
    GIT_SHALLOW FALSE
)
FetchContent_MakeAvailable(tf_demo_parser_cpp)
if(_AFX_RESTORE_BUILD_SHARED_LIBS_DEFINED)
    set(BUILD_SHARED_LIBS "${_AFX_RESTORE_BUILD_SHARED_LIBS}")
else()
    unset(BUILD_SHARED_LIBS)
endif()
unset(_AFX_RESTORE_BUILD_SHARED_LIBS)
unset(_AFX_RESTORE_BUILD_SHARED_LIBS_DEFINED)

FetchContent_Declare(afx_imgui
    URL https://github.com/ocornut/imgui/archive/refs/tags/v1.89.9-docking.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
    URL_HASH SHA256=2481489ce9091239b3cab8a330d0409ffdd9ee607ad1f3fe3a0b0b751c27a8eb
)
FetchContent_MakeAvailable(afx_imgui)
target_sources(AfxHookSource PRIVATE
    "${afx_imgui_SOURCE_DIR}/imgui.cpp"
    "${afx_imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${afx_imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${afx_imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${afx_imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp"
)
target_include_directories(AfxHookSource PRIVATE "${afx_imgui_SOURCE_DIR}" "${afx_imgui_SOURCE_DIR}/backends" "${CMAKE_SOURCE_DIR}/shared/overlay/third_party/imgui_neo_sequencer" "${CMAKE_SOURCE_DIR}/shared/overlay/third_party/imguizmo")
target_compile_definitions(AfxHookSource PRIVATE AFX_ENABLE_GUI=1)
if(CMAKE_GENERATOR_PLATFORM STREQUAL "x64")
    install(FILES "${afx_imgui_SOURCE_DIR}/LICENSE.txt" DESTINATION bin/licenses RENAME imgui.txt COMPONENT x64-source1)
else()
    install(FILES "${afx_imgui_SOURCE_DIR}/LICENSE.txt" DESTINATION bin/licenses RENAME imgui.txt)
endif()
if(CMAKE_GENERATOR_PLATFORM STREQUAL "x64")
    install(FILES
        "${tf_demo_parser_cpp_SOURCE_DIR}/LICENSE.txt"
        "${tf_demo_parser_cpp_SOURCE_DIR}/licenses/tf-demo-parser.txt"
        DESTINATION bin/licenses COMPONENT x64-source1
    )
else()
    install(FILES
        "${tf_demo_parser_cpp_SOURCE_DIR}/LICENSE.txt"
        "${tf_demo_parser_cpp_SOURCE_DIR}/licenses/tf-demo-parser.txt"
        DESTINATION bin/licenses
    )
endif()

add_dependencies(AfxHookSource
    OpenEXR
    AfxHookSourceShaders
)

target_compile_definitions(AfxHookSource PRIVATE
    AFX_INTEROP
    AFX_MIRV_PGL
    _CRT_SECURE_NO_WARNINGS
)

# generate PDB in release too:
target_compile_options(AfxHookSource PRIVATE $<$<AND:$<CXX_COMPILER_ID:MSVC>,$<CONFIG:RELEASE>>:/Zi>)
target_link_options(AfxHookSource PRIVATE $<$<AND:$<CXX_COMPILER_ID:MSVC>,$<CONFIG:RELEASE>>:/DEBUG /DEBUG /OPT:REF /OPT:ICF>)

target_include_directories(AfxHookSource PRIVATE
    ./
    ../deps/release/prop/AfxHookSource
    ../
    ../deps/release/prop
    "${AFX_OPENEXR_INCLUDE_DIRECTORIES}"
    "${CMAKE_CURRENT_BINARY_DIR}"
)

target_link_directories(AfxHookSource PRIVATE
    "${AFX_OPENEXR_LINK_DIRECTORIES}"
)

target_link_libraries(AfxHookSource PRIVATE
    tfdemo::tfdemo
    gdi32
    d3d11 dxgi d3dcompiler
    "${AFX_OPENEXR_LINK_LIBRARIES}"
)

target_sources(AfxHookSource PRIVATE

    csgo/hooks/engine/cmd.cpp
    csgo/hooks/engine/cmd.h

    tf2/ClientToolsTf2.cpp
    tf2/ClientToolsTf2.h

    addresses.cpp
    addresses.h

    AfxShaders.cpp
    AfxShaders.h
    AfxStreams.cpp
    GpuScreenCapture.cpp
    GpuScreenCapture.h
    ../shared/GpuSamplerSchedule.h
    ../shared/GpuCaptureFifo.h
    Tf2RenderPass.h
    Tf2RenderPass.inl
    Tf2Flex.h
    Tf2Flex.cpp
    Tf2PovSpectate.inl
    Tf2SniperPov.inl
    AfxStreams.h
    CampathDrawer.cpp
    CampathDrawer.h
    CampathLabelLayout.cpp
    CampathLabelLayout.h
    EntityIndexDrawer.cpp
    EntityIndexDrawer.h
    ClientTools.cpp
    ClientTools.h
    d3d9Hooks.cpp
    d3d9Hooks.h
    D3D9ImageBuffer.h
    CameraOverlay.cpp
    CameraOverlay.h
    CameraOverlayDemoLibrary.cpp
    CameraOverlayDemoLibrary.h
    CameraOverlaySequencer.cpp
    CameraOverlayRecording.cpp
    CameraOverlayRecording.h
    CameraOverlayPlayerRepairTrack.cpp
    CameraOverlayPlayerRepairTrack.h
    CameraOverlayWorkRangeTrack.cpp
    CameraOverlayWorkRangeTrack.h
    CameraOverlayCommandMarkerTrack.cpp
    CameraOverlayCommandMarkerTrack.h
    CameraOverlayDemoEventTrack.cpp
    CameraOverlayDemoEventTrack.h
    CameraOverlaySequencer.h
    CameraOverlayDemoLibraryContext.h
    ../shared/overlay/third_party/imgui_neo_sequencer/imgui_neo_sequencer.cpp
    ../shared/overlay/third_party/imgui_neo_sequencer/imgui_neo_internal.cpp
    ../shared/overlay/third_party/imguizmo/ImGuizmo.cpp
    Gui.cpp
    Gui.h
    aiming.cpp
    aiming.h
    hlaeFolder.cpp
    hlaeFolder.h
    Scrub001Observer.cpp
    Scrub001Observer.h
    main.cpp
    MaterialSystemHooks.cpp
    MaterialSystemHooks.h
    MirvCalcs.cpp
    MirvCalcs.h
    MirvCam.cpp
    MirvCam.h
    MirvCommands.cpp
    MirvTime.cpp
    MirvTime.h
    MirvQueueCmd.cpp
    MirvQueueCmd.h
    RenderView.cpp
    RenderView.h
    ReShadeAdvancedfx.cpp
    ReShadeAdvancedfx.h
    stdafx.h
    WrpConsole.cpp
    WrpConsole.h
    WrpGlobals.cpp
    WrpGlobals.h
    WrpVEngineClient.cpp
    WrpVEngineClient.h

    ../deps/release/Detours/src/detours.cpp
    ../deps/release/Detours/src/detours.h
    ../deps/release/Detours/src/detver.h
    ../deps/release/Detours/src/disasm.cpp
    ../deps/release/Detours/src/disolarm.cpp
    ../deps/release/Detours/src/disolarm64.cpp
    ../deps/release/Detours/src/disolia64.cpp
    ../deps/release/Detours/src/disolx64.cpp
    ../deps/release/Detours/src/disolx86.cpp
    ../deps/release/Detours/src/image.cpp
    ../deps/release/Detours/src/modules.cpp

    ../deps/release/prop/AfxHookSource/bm/sdk_src/public/appframework/IAppSystem.h
    ../deps/release/prop/AfxHookSource/bm/sdk_src/public/interfaces/interfaces.h
    ../deps/release/prop/AfxHookSource/bm/sdk_src/public/tier0/memalloc.h
    ../deps/release/prop/AfxHookSource/bm/sdk_src/public/tier1/convar.cpp
    ../deps/release/prop/AfxHookSource/bm/sdk_src/public/tier1/convar.h
    ../deps/release/prop/AfxHookSource/bm/sdk_src/public/tier1/iconvar.h
    ../deps/release/prop/AfxHookSource/bm/sdk_src/public/cdll_int.h
    ../deps/release/prop/AfxHookSource/bm/sdk_src/public/icvar.h

    ../deps/release/prop/AfxHookSource/csgo/bitbuf/demofilebitbuf.cpp
    ../deps/release/prop/AfxHookSource/csgo/bitbuf/demofilebitbuf.h
    ../deps/release/prop/AfxHookSource/csgo/sdk_src/public/appframework/IAppSystem.h
    ../deps/release/prop/AfxHookSource/csgo/sdk_src/public/interfaces/interfaces.h
    ../deps/release/prop/AfxHookSource/csgo/sdk_src/public/tier0/memalloc.h
    ../deps/release/prop/AfxHookSource/csgo/sdk_src/public/tier1/convar.cpp
    ../deps/release/prop/AfxHookSource/csgo/sdk_src/public/tier1/convar.h
    ../deps/release/prop/AfxHookSource/csgo/sdk_src/public/tier1/iconvar.h
    ../deps/release/prop/AfxHookSource/csgo/sdk_src/public/icvar.h

    ../deps/release/prop/AfxHookSource/css/sdk_src/public/engine/ishadowmgr.h
    ../deps/release/prop/AfxHookSource/css/sdk_src/public/tier1/KeyValues.h
    ../deps/release/prop/AfxHookSource/css/sdk_src/public/toolframework/itoolentity.h
    ../deps/release/prop/AfxHookSource/css/sdk_src/public/toolframework/itoolframework.h
    ../deps/release/prop/AfxHookSource/css/sdk_src/public/vstdlib/IKeyValuesSystem.h
    ../deps/release/prop/AfxHookSource/css/sdk_src/public/basehandle.h
    ../deps/release/prop/AfxHookSource/css/sdk_src/public/const.h
    ../deps/release/prop/AfxHookSource/css/sdk_src/public/iclientrenderable.h
    ../deps/release/prop/AfxHookSource/css/sdk_src/public/ihandleentity.h
    ../deps/release/prop/AfxHookSource/css/sdk_src/tier1/KeyValues.cpp

    ../deps/release/prop/AfxHookSource/cssV34/sdk_src/public/engine/ishadowmgr.h
    ../deps/release/prop/AfxHookSource/cssV34/sdk_src/public/tier1/KeyValues.h
    ../deps/release/prop/AfxHookSource/cssV34/sdk_src/public/toolframework/itoolentity.h
    ../deps/release/prop/AfxHookSource/cssV34/sdk_src/public/toolframework/itoolframework.h
    ../deps/release/prop/AfxHookSource/cssV34/sdk_src/public/tools/bonelist.cpp
    ../deps/release/prop/AfxHookSource/cssV34/sdk_src/public/tools/bonelist.h
    ../deps/release/prop/AfxHookSource/cssV34/sdk_src/public/vstdlib/ikeyvaluessystem.h
    ../deps/release/prop/AfxHookSource/cssV34/sdk_src/public/basehandle.h
    ../deps/release/prop/AfxHookSource/cssV34/sdk_src/public/const.h
    ../deps/release/prop/AfxHookSource/cssV34/sdk_src/public/iclientrenderable.h
    ../deps/release/prop/AfxHookSource/cssV34/sdk_src/public/ihandleentity.h
    ../deps/release/prop/AfxHookSource/cssV34/sdk_src/tier1/KeyValues.cpp

    ../deps/release/prop/AfxHookSource/garrysmod/sdk_src/public/engine/ishadowmgr.h
    ../deps/release/prop/AfxHookSource/garrysmod/sdk_src/public/tier1/KeyValues.h
    ../deps/release/prop/AfxHookSource/garrysmod/sdk_src/public/toolframework/itoolentity.h
    ../deps/release/prop/AfxHookSource/garrysmod/sdk_src/public/toolframework/itoolframework.h
    ../deps/release/prop/AfxHookSource/garrysmod/sdk_src/public/vstdlib/IKeyValuesSystem.h
    ../deps/release/prop/AfxHookSource/garrysmod/sdk_src/public/basehandle.h
    ../deps/release/prop/AfxHookSource/garrysmod/sdk_src/public/const.h
    ../deps/release/prop/AfxHookSource/garrysmod/sdk_src/public/iclientrenderable.h
    ../deps/release/prop/AfxHookSource/garrysmod/sdk_src/public/ihandleentity.h
    ../deps/release/prop/AfxHookSource/garrysmod/sdk_src/tier1/KeyValues.cpp

    ../deps/release/prop/AfxHookSource/insurgency2/public/cdll_int.h

    ../deps/release/prop/AfxHookSource/l4d2/sdk_src/public/appframework/IAppSystem.h
    ../deps/release/prop/AfxHookSource/l4d2/sdk_src/public/interfaces/interfaces.h
    ../deps/release/prop/AfxHookSource/l4d2/sdk_src/public/tier0/memalloc.h
    ../deps/release/prop/AfxHookSource/l4d2/sdk_src/public/tier1/convar.cpp
    ../deps/release/prop/AfxHookSource/l4d2/sdk_src/public/tier1/convar.h
    ../deps/release/prop/AfxHookSource/l4d2/sdk_src/public/tier1/iconvar.h
    ../deps/release/prop/AfxHookSource/l4d2/sdk_src/public/icvar.h

    ../deps/release/prop/AfxHookSource/swarm/sdk_src/public/appframework/IAppSystem.h
    ../deps/release/prop/AfxHookSource/swarm/sdk_src/public/interfaces/interfaces.h
    ../deps/release/prop/AfxHookSource/swarm/sdk_src/public/tier0/memalloc.h
    ../deps/release/prop/AfxHookSource/swarm/sdk_src/public/tier1/convar.cpp
    ../deps/release/prop/AfxHookSource/swarm/sdk_src/public/tier1/convar.h
    ../deps/release/prop/AfxHookSource/swarm/sdk_src/public/tier1/iconvar.h
    ../deps/release/prop/AfxHookSource/swarm/sdk_src/public/icvar.h

    ../deps/release/prop/AfxHookSource/tf2/sdk_src/public/engine/ishadowmgr.h
    ../deps/release/prop/AfxHookSource/tf2/sdk_src/public/tier1/KeyValues.h
    ../deps/release/prop/AfxHookSource/tf2/sdk_src/public/toolframework/itoolentity.h
    ../deps/release/prop/AfxHookSource/tf2/sdk_src/public/toolframework/itoolframework.h
    ../deps/release/prop/AfxHookSource/tf2/sdk_src/public/tools/bonelist.cpp
    ../deps/release/prop/AfxHookSource/tf2/sdk_src/public/tools/bonelist.h
    ../deps/release/prop/AfxHookSource/tf2/sdk_src/public/vstdlib/IKeyValuesSystem.h
    ../deps/release/prop/AfxHookSource/tf2/sdk_src/public/basehandle.h
    ../deps/release/prop/AfxHookSource/tf2/sdk_src/public/const.h
    ../deps/release/prop/AfxHookSource/tf2/sdk_src/public/iclientrenderable.h
    ../deps/release/prop/AfxHookSource/tf2/sdk_src/public/ihandleentity.h
    ../deps/release/prop/AfxHookSource/tf2/sdk_src/tier1/KeyValues.cpp

    ../deps/release/prop/AfxHookSource/SourceInterfaces.cpp
    ../deps/release/prop/AfxHookSource/SourceInterfaces.h
    ../deps/release/prop/AfxHookSource/SourceSdkShared.cpp
    ../deps/release/prop/AfxHookSource/SourceSdkShared.h

    ../deps/release/rapidxml/rapidxml.hpp
    ../deps/release/rapidxml/rapidxml_iterators.hpp
    ../deps/release/rapidxml/rapidxml_print.hpp
    ../deps/release/rapidxml/rapidxml_utils.hpp

    ../shared/hooks/gameOverlayRenderer.cpp
    ../shared/hooks/gameOverlayRenderer.h
    ../shared/vcpp/AfxAddr.cpp
    ../shared/vcpp/AfxAddr.h
    ../shared/AfxCommandLine.cpp
    ../shared/AfxCommandLine.h
    ../shared/AfxConsole.cpp
    ../shared/AfxConsole.h
    ../shared/AfxDetours.cpp
    ../shared/AfxDetours.h
    ../shared/AfxGameRecord.cpp
    ../shared/AfxGameRecord.h
    ../shared/AfxMath.cpp
    ../shared/AfxMath.h
    ../shared/AfxOutStreams.cpp
    ../shared/AfxOutStreams.h
    ../shared/binutils.cpp
    ../shared/binutils.h
    ../shared/bvhexport.cpp
    ../shared/bvhexport.h
    ../shared/bvhimport.cpp
    ../shared/bvhimport.h
    ../shared/CamIO.cpp
    ../shared/CamIO.h
    ../shared/CamPath.cpp
    ../shared/CamPath.h
    ../shared/CameraRig.h
    ../shared/CommandSystem.cpp
    ../shared/CommandSystem.h
    ../shared/DemoTimeline.cpp
    ../shared/DemoTimelineAnalysis.cpp
    ../shared/DemoEntityState.cpp
    ../shared/DemoTimeline.h
    ../shared/DemoLibrary.cpp
    ../shared/DemoLibrary.h
    ../shared/DemoLibraryCatalog.cpp
    ../shared/DemoLibrarySettings.cpp
    ../shared/DemoLibrarySearch.cpp
    ../shared/DemoLibraryInternal.h
    ../shared/DemoLibraryCache.cpp
    ../shared/DemoLibraryCache.h
    ../shared/DemoPlaybackClock.cpp
    ../shared/DemoPlaybackClock.h
    ../shared/Tf2SniperPov.h
    ../shared/DemoSeekState.cpp
    ../shared/DemoSeekState.h
    ../shared/DemoBookmarks.cpp
    ../shared/DemoBookmarks.h
    ../shared/DemoCollections.cpp
    ../shared/DemoCollections.h
    ../shared/PlayerRepair.cpp
    ../shared/PlayerRepair.h
    ../shared/EasySampler.cpp
    ../shared/EasySampler.h
    ../shared/FileTools.cpp
    ../shared/FileTools.h
    ../shared/FovScaling.cpp
    ../shared/FovScaling.h
    ../shared/GrowingBufferPoolThreadSafe.h
    ../shared/ImageTransformer.cpp
    ../shared/ImageTransformer.h
    ../shared/MirvCamIO.cpp
    ../shared/MirvCamIO.h
    ../shared/MirvCampath.cpp
    ../shared/MirvCampath.h
    ../shared/MirvInput.cpp
    ../shared/MirvInput.h
	../shared/MirvSkip.cpp
	../shared/MirvSkip.h
    ../shared/OpenExrOutput.cpp
    ../shared/OpenExrOutput.h
    ../shared/OutVideoStreamCreators.h
    ../shared/RawOutput.cpp
    ../shared/RawOutput.h
    ../shared/RecordingSettings.cpp
    ../shared/RecordingSettings.h
    ../shared/RefCounted.h
    ../shared/RefCountedThreadSafe.h
    ../shared/StringTools.cpp
    ../shared/StringTools.h
    ../shared/ThreadPool.h
    ../shared/TRefCounted.h
)

# This is far form proper, but it will do for now:
source_group("AfxHookSource" REGULAR_EXPRESSION "/AfxHookSource/")
source_group("AfxHookSource/tf2" REGULAR_EXPRESSION "/AfxHookSource/tf2/")
source_group("deps" REGULAR_EXPRESSION "/deps/")
source_group("deps/release" REGULAR_EXPRESSION "/deps/release/")
source_group("deps/release/Detours" REGULAR_EXPRESSION "/deps/release/Detours/")
source_group("deps/release/Detours/src" REGULAR_EXPRESSION "/deps/release/Detours/src/")
source_group("deps/release/prop" REGULAR_EXPRESSION "/deps/release/prop/")
source_group("deps/release/prop/AfxHookSource" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/")
source_group("deps/release/prop/AfxHookSource/bm" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/bm/")
source_group("deps/release/prop/AfxHookSource/bm/sdk_src" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/bm/sdk_src/")
source_group("deps/release/prop/AfxHookSource/bm/sdk_src/public" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/bm/sdk_src/public/")
source_group("deps/release/prop/AfxHookSource/bm/sdk_src/public/appframework" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/bm/sdk_src/public/appframework/")
source_group("deps/release/prop/AfxHookSource/bm/sdk_src/public/interfaces" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/bm/sdk_src/public/interfaces/")
source_group("deps/release/prop/AfxHookSource/bm/sdk_src/public/tier0" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/bm/sdk_src/public/tier0/")
source_group("deps/release/prop/AfxHookSource/bm/sdk_src/public/tier1" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/bm/sdk_src/public/tier1/")
source_group("deps/release/prop/AfxHookSource/csgo" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/csgo/")
source_group("deps/release/prop/AfxHookSource/csgo/bitbuf" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/csgo/bitbuf/")
source_group("deps/release/prop/AfxHookSource/csgo/sdk_src" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/csgo/sdk_src/")
source_group("deps/release/prop/AfxHookSource/csgo/sdk_src/public" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/csgo/sdk_src/public/")
source_group("deps/release/prop/AfxHookSource/csgo/sdk_src/public/appframework" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/csgo/sdk_src/public/appframework/")
source_group("deps/release/prop/AfxHookSource/csgo/sdk_src/public/interfaces" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/csgo/sdk_src/public/interfaces/")
source_group("deps/release/prop/AfxHookSource/csgo/sdk_src/public/tier0" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/csgo/sdk_src/public/tier0/")
source_group("deps/release/prop/AfxHookSource/csgo/sdk_src/public/tier1" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/csgo/sdk_src/public/tier1/")
source_group("deps/release/prop/AfxHookSource/css" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/css/")
source_group("deps/release/prop/AfxHookSource/css/sdk_src" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/css/sdk_src/")
source_group("deps/release/prop/AfxHookSource/css/sdk_src/public" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/css/sdk_src/public/")
source_group("deps/release/prop/AfxHookSource/css/sdk_src/public/engine" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/css/sdk_src/public/engine/")
source_group("deps/release/prop/AfxHookSource/css/sdk_src/public/tier1" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/css/sdk_src/public/tier1/")
source_group("deps/release/prop/AfxHookSource/css/sdk_src/public/toolframework" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/css/sdk_src/public/toolframework/")
source_group("deps/release/prop/AfxHookSource/css/sdk_src/public/vstdlib" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/css/sdk_src/public/vstdlib/")
source_group("deps/release/prop/AfxHookSource/css/sdk_src/tier1" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/css/sdk_src/tier1/")
source_group("deps/release/prop/AfxHookSource/cssV34" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/cssV34/")
source_group("deps/release/prop/AfxHookSource/cssV34/sdk_src" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/cssV34/sdk_src/")
source_group("deps/release/prop/AfxHookSource/cssV34/sdk_src/public" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/cssV34/sdk_src/public/")
source_group("deps/release/prop/AfxHookSource/cssV34/sdk_src/public/engine" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/cssV34/sdk_src/public/engine/")
source_group("deps/release/prop/AfxHookSource/cssV34/sdk_src/public/tier1" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/cssV34/sdk_src/public/tier1/")
source_group("deps/release/prop/AfxHookSource/cssV34/sdk_src/public/toolframework" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/cssV34/sdk_src/public/toolframework/")
source_group("deps/release/prop/AfxHookSource/cssV34/sdk_src/public/tools" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/cssV34/sdk_src/public/tools/")
source_group("deps/release/prop/AfxHookSource/cssV34/sdk_src/public/vstdlib" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/cssV34/sdk_src/public/vstdlib/")
source_group("deps/release/prop/AfxHookSource/cssV34/sdk_src/tier1" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/cssV34/sdk_src/tier1/")
source_group("deps/release/prop/AfxHookSource/garrysmod" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/garrysmod/")
source_group("deps/release/prop/AfxHookSource/garrysmod/sdk_src" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/garrysmod/sdk_src/")
source_group("deps/release/prop/AfxHookSource/garrysmod/sdk_src/public" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/garrysmod/sdk_src/public/")
source_group("deps/release/prop/AfxHookSource/garrysmod/sdk_src/public/engine" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/garrysmod/sdk_src/public/engine/")
source_group("deps/release/prop/AfxHookSource/garrysmod/sdk_src/public/tier1" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/garrysmod/sdk_src/public/tier1/")
source_group("deps/release/prop/AfxHookSource/garrysmod/sdk_src/public/toolframework" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/garrysmod/sdk_src/public/toolframework/")
source_group("deps/release/prop/AfxHookSource/garrysmod/sdk_src/public/vstdlib" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/garrysmod/sdk_src/public/vstdlib/")
source_group("deps/release/prop/AfxHookSource/garrysmod/sdk_src/tier1" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/garrysmod/sdk_src/tier1/")
source_group("deps/release/prop/AfxHookSource/insurgency2" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/insurgency2/")
source_group("deps/release/prop/AfxHookSource/insurgency2/sdk_src" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/insurgency2/sdk_src/")
source_group("deps/release/prop/AfxHookSource/insurgency2/sdk_src/public" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/insurgency2/sdk_src/public/")
source_group("deps/release/prop/AfxHookSource/l4d2" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/l4d2/")
source_group("deps/release/prop/AfxHookSource/l4d2/sdk_src" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/l4d2/sdk_src/")
source_group("deps/release/prop/AfxHookSource/l4d2/sdk_src/public" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/l4d2/sdk_src/public/")
source_group("deps/release/prop/AfxHookSource/l4d2/sdk_src/public/appframework" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/l4d2/sdk_src/public/appframework/")
source_group("deps/release/prop/AfxHookSource/l4d2/sdk_src/public/interfaces" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/l4d2/sdk_src/public/interfaces/")
source_group("deps/release/prop/AfxHookSource/l4d2/sdk_src/public/tier0" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/l4d2/sdk_src/public/tier0/")
source_group("deps/release/prop/AfxHookSource/l4d2/sdk_src/public/tier1" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/l4d2/sdk_src/public/tier1/")
source_group("deps/release/prop/AfxHookSource/swarm" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/swarm/")
source_group("deps/release/prop/AfxHookSource/swarm/sdk_src" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/swarm/sdk_src/")
source_group("deps/release/prop/AfxHookSource/swarm/sdk_src/public" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/swarm/sdk_src/public/")
source_group("deps/release/prop/AfxHookSource/swarm/sdk_src/public/appframework" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/swarm/sdk_src/public/appframework/")
source_group("deps/release/prop/AfxHookSource/swarm/sdk_src/public/interfaces" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/swarm/sdk_src/public/interfaces/")
source_group("deps/release/prop/AfxHookSource/swarm/sdk_src/public/tier0" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/swarm/sdk_src/public/tier0/")
source_group("deps/release/prop/AfxHookSource/swarm/sdk_src/public/tier1" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/swarm/sdk_src/public/tier1/")
source_group("deps/release/prop/AfxHookSource/tf2/" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/tf2/")
source_group("deps/release/prop/AfxHookSource/tf2/sdk_src" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/tf2/sdk_src/")
source_group("deps/release/prop/AfxHookSource/tf2/sdk_src/public" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/tf2/sdk_src/public/")
source_group("deps/release/prop/AfxHookSource/tf2/sdk_src/public/engine" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/tf2/sdk_src/public/engine/")
source_group("deps/release/prop/AfxHookSource/tf2/sdk_src/public/tier1" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/tf2/sdk_src/public/tier1/")
source_group("deps/release/prop/AfxHookSource/tf2/sdk_src/public/toolframework" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/tf2/sdk_src/public/toolframework/")
source_group("deps/release/prop/AfxHookSource/tf2/sdk_src/public/tools" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/tf2/sdk_src/public/tools/")
source_group("deps/release/prop/AfxHookSource/tf2/sdk_src/public/vstdlib" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/tf2/sdk_src/public/vstdlib/")
source_group("deps/release/prop/AfxHookSource/tf2/sdk_src/tier1" REGULAR_EXPRESSION "/deps/release/prop/AfxHookSource/tf2/sdk_src/public/tier1/")
source_group("deps/release/rapidxml" REGULAR_EXPRESSION "/deps/release/rapidxml/")
source_group("shared" REGULAR_EXPRESSION "/shared/")
source_group("shared/hooks" REGULAR_EXPRESSION "/shared/hooks/")
source_group("shared/vcpp" REGULAR_EXPRESSION "/shared/vcpp/")

if(CMAKE_GENERATOR_PLATFORM STREQUAL "x64")
    add_custom_command(
	    WORKING_DIRECTORY ${AfxHookSource_BINARY_DIR}
	    OUTPUT "${AfxHookSource_BINARY_DIR}/afx_iface_passthrough_x64.obj"
	    COMMAND ${nasm_SOURCE_DIR}/nasm.exe -f win64 -o "${AfxHookSource_BINARY_DIR}/afx_iface_passthrough_x64.obj" "${AfxHookSource_SOURCE_DIR}/afx_iface_passthrough_x64.asm"
	    DEPENDS "${nasm_SOURCE_DIR}/nasm.exe"
            "${AfxHookSource_SOURCE_DIR}/afx_iface_passthrough_x64.asm"
        VERBATIM
    )

    add_custom_target(AfxHookSourceIfacePassThrough
        DEPENDS "${AfxHookSource_BINARY_DIR}/afx_iface_passthrough_x64.obj"
    )

    add_dependencies(AfxHookSource
        AfxHookSourceIfacePassThrough
    )

    target_link_libraries(AfxHookSource PRIVATE
       "${AfxHookSource_BINARY_DIR}/afx_iface_passthrough_x64.obj"
    )
endif()

if(CMAKE_GENERATOR_PLATFORM STREQUAL "Win32")
    target_include_directories(AfxHookSource PRIVATE
        "${protobuf_SOURCE_DIR}/src"
        AfxHookSourceProtobufs
    )

    target_link_directories(AfxHookSource PRIVATE
        AfxHookSourceProtobufs
    )

    target_link_libraries(AfxHookSource PRIVATE
        AfxHookSourceProtobufs
    )

    target_sources(AfxHookSource PRIVATE
        csgo/hooks/client/csgo_spectatortools.cpp
        csgo/AfxInterfaces.h
        csgo/AfxMaterials.cpp
        csgo/AfxMaterials.h
        csgo/ClientToolsCsgo.cpp
        csgo/ClientToolsCsgo.h
        csgo/Panorama.cpp
        csgo/Panorama.h
        
        css/ClientToolsCss.cpp
        css/ClientToolsCss.h
        
        cssV34/ClientToolsCssV34.cpp
        cssV34/ClientToolsCssV34.h

        garrysmod/ClientToolsGarrysmod.cpp
        garrysmod/ClientToolsGarrysmod.h
        
        momentum/ClientToolsMom.cpp
        momentum/ClientToolsMom.h

        AfxInterop.cpp
        AfxInterop.h
        asmClassTools.h
        csgo_Audio.cpp
        csgo_Audio.h
        csgo_c_baseanimatingoverlay.cpp
        csgo_c_baseanimatingoverlay.h
        csgo_CBasePlayer.cpp
        csgo_CBasePlayer.h
        csgo_CCSGameMovement.cpp
        csgo_CCSGameMovement.h
        csgo_CHudDeathNotice.cpp
        csgo_CHudDeathNotice.h
        csgo_CRendering3dView.cpp
        csgo_CRendering3dView.h
        csgo_CSkyBoxView.cpp
        csgo_CSkyBoxView.h
        csgo_CViewRender.cpp
        csgo_CViewRender.h
        csgo_GameEvents.cpp
        csgo_GameEvents.h
        csgo_models_replace.cpp
        csgo_models_replace.h
        csgo_net_chan.cpp
        csgo_net_chan.h
        csgo_S_StartSound.cpp
        csgo_S_StartSound.h
        csgo_SndMixTimeScalePatch.cpp
        csgo_SndMixTimeScalePatch.h
        csgo_Stdshader_dx9_Hooks.cpp
        csgo_Stdshader_dx9_Hooks.h
        csgo_view.cpp
        csgo_view.h
        csgo_vphysics.cpp
        csgo_vphysics.h
        MatRenderContextHook.cpp
        MatRenderContextHook.h
        mirv_voice.cpp
        mirv_voice.h
        MirvPgl.cpp
        MirvPgl.h
        MirvWav.cpp
        MirvWav.h

        ../shared/AfxColorLut.cpp
        ../shared/AfxColorLut.h

    	../shared/MirvDeathMsgFilter.cpp
	    ../shared/MirvDeathMsgFilter.h
    )

    source_group("AfxHookSource/csgo" REGULAR_EXPRESSION "/AfxHookSource/csgo/")
    source_group("AfxHookSource/csgo/hooks" REGULAR_EXPRESSION "/AfxHookSource/csgo/hooks/")
    source_group("AfxHookSource/csgo/hooks/client" REGULAR_EXPRESSION "/AfxHookSource/csgo/hooks/client/")
    source_group("AfxHookSource/csgo/hooks/engine" REGULAR_EXPRESSION "/AfxHookSource/csgo/hooks/engine/")
    source_group("AfxHookSource/css" REGULAR_EXPRESSION "/AfxHookSource/css/")
    source_group("AfxHookSource/cssV34" REGULAR_EXPRESSION "/AfxHookSource/cssV34/")
    source_group("AfxHookSource/garrysmod" REGULAR_EXPRESSION "/AfxHookSource/garrysmod/")
    source_group("AfxHookSource/momentum" REGULAR_EXPRESSION "/AfxHookSource/momentum/")
endif()

target_link_libraries(AfxHookSource PRIVATE shell32 dwmapi imm32)

# Preserve the notices for the adapted UI and its bundled widgets.
if(CMAKE_GENERATOR_PLATFORM STREQUAL "x64")
    install(FILES "${CMAKE_SOURCE_DIR}/shared/overlay/LICENSE.paper.txt" DESTINATION bin/licenses COMPONENT x64-source1)
    install(FILES "${CMAKE_SOURCE_DIR}/shared/overlay/third_party/imgui_filebrowser/LICENSE" DESTINATION bin/licenses RENAME imgui-filebrowser.txt COMPONENT x64-source1)
    install(FILES "${CMAKE_SOURCE_DIR}/shared/overlay/third_party/imguizmo/LICENSE" DESTINATION bin/licenses RENAME imguizmo.txt COMPONENT x64-source1)
else()
    install(FILES "${CMAKE_SOURCE_DIR}/shared/overlay/LICENSE.paper.txt" DESTINATION bin/licenses)
    install(FILES "${CMAKE_SOURCE_DIR}/shared/overlay/third_party/imgui_filebrowser/LICENSE" DESTINATION bin/licenses RENAME imgui-filebrowser.txt)
    install(FILES "${CMAKE_SOURCE_DIR}/shared/overlay/third_party/imguizmo/LICENSE" DESTINATION bin/licenses RENAME imguizmo.txt)
endif()
