cmake_minimum_required(VERSION 3.20)
project(KisakCODUnified LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(KISAK_PLATFORM win32)

if (NOT WIN32 OR NOT MSVC)
    message(FATAL_ERROR "KisakCOD unified runtimes require the Windows MSVC toolchain.")
endif()
if (MSVC_CXX_ARCHITECTURE_ID STREQUAL "x64")
    set(KISAK_UNIFIED_ARCH x64)
    set(KISAK_UNIFIED_MACHINE X64)
    set(KISAK_UNIFIED_APP_DIR app-x64)
    set(KISAK_OPENAL ON)
elseif (MSVC_CXX_ARCHITECTURE_ID STREQUAL "X86")
    set(KISAK_UNIFIED_ARCH x86)
    set(KISAK_UNIFIED_MACHINE X86)
    set(KISAK_UNIFIED_APP_DIR app)
    set(KISAK_OPENAL OFF)
else()
    message(FATAL_ERROR "Unsupported unified target architecture: ${MSVC_CXX_ARCHITECTURE_ID}")
endif()

get_filename_component(KISAK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(SRC_DIR "${KISAK_ROOT}/src")
set(DEPS_DIR "${KISAK_ROOT}/deps")
set(SCRIPTS_DIR "${KISAK_ROOT}/scripts")
set(PLATFORM_DIR "${SCRIPTS_DIR}/platform")
set(UNIFIED_OUTPUT_DIR "${CMAKE_BINARY_DIR}/${KISAK_UNIFIED_APP_DIR}" CACHE PATH
    "Isolated output folder for KisakCOD-Unified (${KISAK_UNIFIED_ARCH})")
set(KISAK_CAMPAIGN_SUPPORT_ZONE_DIR
    "${KISAK_ROOT}/../../Build/JohnShootsgood/generated-campaign/sp-mp-controller-remap-native-test/zone/english" CACHE PATH
    "Directory containing generated CoD4 campaign support fastfiles, including the controller-remapped Zach model")
set(KISAK_BLACKOUT_CHARACTER_ZONE_DIR
    "${KISAK_ROOT}/../../Build/JohnShootsgood/generated-campaign/blackout-characters-v2/out" CACHE PATH
    "Directory containing generated Blackout character and hand fastfiles")
set(KISAK_KILLHOUSE_CHARACTER_ZONE_DIR
    "${KISAK_ROOT}/../../Build/JohnShootsgood/generated-campaign/killhouse-sas-player-models/out" CACHE PATH
    "Directory containing retail F.N.G. SAS player-model support fastfile")
set(KISAK_BOG_B_CHARACTER_ZONE_FILE
	"${KISAK_ROOT}/../../Build/JohnShootsgood/generated-campaign/bog-b-usmc-player-roster-v1/out/iw3_bog_b_usmc_players.ff" CACHE FILEPATH
    "Generated Bog B only USMC player roster fastfile")
option(KISAK_REQUIRE_CAMPAIGN_CHARACTER_ZONES
    "Require generated CoD4 mission-specific character supplements when configuring" ON)

function(kisakcod_missing_campaign_character_zone MESSAGE_TEXT)
    if (KISAK_REQUIRE_CAMPAIGN_CHARACTER_ZONES)
        message(FATAL_ERROR "${MESSAGE_TEXT}")
    else()
        message(WARNING "${MESSAGE_TEXT}")
    endif()
endfunction()

# The unified target compiles the MP-derived gameplay runtime only. Its OAT
# T4 bridge provides the existing World at War MP and Zombies routes.
# OAT's ZoneCodeGenerator emits architecture-dependent C++ loaders into its
# source tree. Keep the AMD64 generator, generated code, headers, and archives
# inside the AMD64 binary tree so they cannot overwrite or be consumed by the
# shared Win32 OAT source/build tree.
if (KISAK_UNIFIED_ARCH STREQUAL "x64")
    set(_KISAK_OAT_SOURCE_DEFAULT "${KISAK_ROOT}/../../ThirdParty/References/x64_migration/iw4x-x64-oat")
else()
    set(_KISAK_OAT_SOURCE_DEFAULT "${KISAK_ROOT}/../../Git Sources/OpenAssetTools")
endif()
set(KISAK_OAT_SOURCE_ROOT "${_KISAK_OAT_SOURCE_DEFAULT}" CACHE PATH
    "Architecture-isolated OpenAssetTools source tree for this unified target")
set(OPENASSETTOOLS_ROOT "${KISAK_OAT_SOURCE_ROOT}" CACHE PATH
    "OpenAssetTools headers paired with this target's generator and archives" FORCE)
set(KISAK_OAT_LIBRARY_DIR "${KISAK_OAT_SOURCE_ROOT}/build/lib/Release_${KISAK_UNIFIED_ARCH}" CACHE PATH
    "OpenAssetTools archives for this target architecture")
set(OAT_LIB_DIR "${KISAK_OAT_LIBRARY_DIR}")
if (NOT EXISTS "${OPENASSETTOOLS_ROOT}/src/ZoneLoading/ZoneLoading.h")
    message(FATAL_ERROR "OpenAssetTools was not found at ${OPENASSETTOOLS_ROOT}")
endif()

include("${SCRIPTS_DIR}/platform_override.cmake")
include("${SCRIPTS_DIR}/extern/increment_build.cmake")
set(BUILD_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")

if (NOT DEFINED DXSDK_DIR)
    if (DEFINED ENV{DXSDK_DIR})
        set(DXSDK_DIR "$ENV{DXSDK_DIR}")
    else()
        message(FATAL_ERROR "DXSDK_DIR must point to the DirectX SDK used by KisakCOD.")
    endif()
endif()
set(DXSDK_INC_DIR "${DXSDK_DIR}/include")
if (EXISTS "${DXSDK_DIR}/release/lib/${KISAK_UNIFIED_ARCH}/d3dx9.lib")
    set(KISAK_D3DX_RELEASE "${DXSDK_DIR}/release/lib/${KISAK_UNIFIED_ARCH}/d3dx9.lib")
    set(KISAK_D3DX_DEBUG "${DXSDK_DIR}/debug/lib/${KISAK_UNIFIED_ARCH}/d3dx9d.lib")
else()
    set(KISAK_D3DX_RELEASE "${DXSDK_DIR}/lib/${KISAK_UNIFIED_ARCH}/d3dx9.lib")
    set(KISAK_D3DX_DEBUG "${DXSDK_DIR}/lib/${KISAK_UNIFIED_ARCH}/d3dx9d.lib")
endif()

function(add_kisak_unified_runtime mode)
    set(_variables
        SRCROOT DYNENTITY EFFECTSCORE AIM_ASSIST BGAME BINKLIB CGAME CGAME_MP CLIENT CLIENT_MP
        COMMON DATABASE DEVGUI GAME GAME_MP GFX_D3D GROUPVOICE GROUPVOICE_SPEEX MSSLIB ODE
        PHYSICS PHYSICS_ODE QCOMMON RAGDOLL SCRIPT SERVER SERVER_MP SOUND SOUND_BACKEND SPEEX
        STRINGED UI UI_MP UNIVERSAL WIN32_SRC XANIM ZLIB STEAM_HEADERS)
    foreach(_variable IN LISTS _variables)
        unset(${_variable})
    endforeach()

    include("${SCRIPTS_DIR}/common_files.cmake")
    if (mode STREQUAL "SP")
        include("${SCRIPTS_DIR}/sp/sp_files.cmake")
        set(_target KisakCOD-SpRuntime)
        set(_mode_define KISAK_SP)
    else()
        include("${SCRIPTS_DIR}/mp/mp_files.cmake")
        apply_platform_overrides(CLIENT_MP "${SRC_DIR}/_platform/win32")
        set(_target KisakCOD-MpRuntime)
        set(_mode_define KISAK_MP)
    endif()

    set(_sources
        ${SRCROOT} ${DYNENTITY} ${EFFECTSCORE} ${AIM_ASSIST} ${BGAME} ${BINKLIB}
        ${CGAME} ${CGAME_MP} ${CLIENT} ${CLIENT_MP} ${COMMON} ${DATABASE} ${DEVGUI}
        ${GAME} ${GAME_MP} ${GFX_D3D} ${GROUPVOICE} ${GROUPVOICE_SPEEX} ${MSSLIB} ${ODE}
        ${PHYSICS} ${PHYSICS_ODE} ${QCOMMON} ${RAGDOLL} ${SCRIPT} ${SERVER} ${SERVER_MP}
        ${SOUND} ${SOUND_BACKEND} ${SPEEX} ${STRINGED} ${UI} ${UI_MP} ${UNIVERSAL}
        ${WIN32_SRC} ${XANIM} ${ZLIB} ${STEAM_HEADERS}
        "${SRC_DIR}/unified/unified_runtime.cpp")
    list(APPEND _sources
        "${SRC_DIR}/database/db_t4_oat_adapter.cpp"
        "${SRC_DIR}/database/db_iw4_oat_adapter.cpp"
        "${SRC_DIR}/database/db_t4_frontend_ui.cpp"
        "${SRC_DIR}/database/db_t4_collision.cpp"
        "${SRC_DIR}/database/db_iw4_collision.cpp"
        "${SRC_DIR}/gfx_d3d/r_t4_preview.cpp"
        "${SRC_DIR}/sound/snd_t4_xwma.cpp"
        "${SRC_DIR}/sound/snd_t4_wave.cpp")
    if (mode STREQUAL "MP" AND KISAK_UNIFIED_ARCH STREQUAL "x64")
        list(APPEND _sources "${SRC_DIR}/database/db_t5_oat_provider.cpp"
            "${SRC_DIR}/database/db_t5_frontend_ui.cpp"
            "${SRC_DIR}/sound/snd_t5_native.cpp"
            "${SRC_DIR}/gfx_d3d/t5_frame_state.cpp"
            "${SRC_DIR}/gfx_d3d/t5_native_postfx.cpp"
            "${SRC_DIR}/gfx_d3d/t5_native_images.cpp"
            "${SRC_DIR}/gfx_d3d/t5_native_draw.cpp"
            "${SRC_DIR}/gfx_d3d/t5_model_lighting.cpp"
            "${SRC_DIR}/gfx_d3d/t5_spatial_query.cpp"
            "${SRC_DIR}/gfx_d3d/t5_gameplay_world.cpp"
            "${SRC_DIR}/gfx_d3d/t5_native_pose.cpp"
            "${SRC_DIR}/gfx_d3d/t5_character_assets.cpp"
            "${SRC_DIR}/gfx_d3d/t5_character_renderer.cpp"
            "${SRC_DIR}/gfx_d3d/t5_player.cpp"
            "${SRC_DIR}/gfx_d3d/t5_pmove_probe.cpp"
            "${SRC_DIR}/gfx_d3d/t5_entities.cpp"
            "${SRC_DIR}/gfx_d3d/t5_world_renderer.cpp"
            "${SRC_DIR}/gfx_d3d/t5_world_runtime.cpp"
            "${SRC_DIR}/gfx_d3d/t5_native_runtime.cpp")
    endif()

    add_library(${_target} SHARED ${_sources})
    add_dependencies(${_target} update_build_number)
    if (${KISAK_UNIFIED_ARCH} STREQUAL "x64")
        file(GLOB _disk32_loaders CONFIGURE_DEPENDS "${SRC_DIR}/database/db_disk32_*.cpp")
        target_sources(${_target} PRIVATE ${_disk32_loaders} "${SRC_DIR}/database/db_relocation.cpp"
            "${SRC_DIR}/database/db_xasset_disk32.cpp")
        include("${SCRIPTS_DIR}/disk32_codegen.cmake")
        kisakcod_use_disk32_mirrors(${_target})
    endif()
    target_compile_definitions(${_target} PRIVATE
        ${_mode_define} KISAK_UNIFIED_RUNTIME CINEMA USE_SEPARATE_BLIT_TEXTURE
        WIN32 _CONSOLE _MBCS _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE)
    if (mode STREQUAL "MP" AND KISAK_UNIFIED_ARCH STREQUAL "x64")
        target_compile_definitions(${_target} PRIVATE KISAK_UNIFIED_T5_PROVIDER)
    endif()
    if (KISAK_OPENAL)
        target_compile_definitions(${_target} PRIVATE KISAK_OPENAL)
        set_source_files_properties(
            "${SRC_DIR}/sound/snd_driver_load_obj.cpp"
            PROPERTIES COMPILE_DEFINITIONS "DR_WAV_IMPLEMENTATION;DR_MP3_IMPLEMENTATION")
    endif()
    target_compile_options(${_target} PRIVATE /MP /W3 /we4700 /Zi /permissive-)
    target_include_directories(${_target} PRIVATE
        "${SRC_DIR}" "${DEPS_DIR}" "${DXSDK_INC_DIR}" "${BUILD_GENERATED_DIR}"
        "${DEPS_DIR}/msslib" "${DEPS_DIR}/steamsdk" "${DEPS_DIR}/binklib")
    target_compile_definitions(${_target} PRIVATE "$<$<CONFIG:Debug>:_ITERATOR_DEBUG_LEVEL=0>")
    target_include_directories(${_target} PRIVATE
        "${OPENASSETTOOLS_ROOT}/src/Common"
        "${OPENASSETTOOLS_ROOT}/src/ZoneCommon"
        "${OPENASSETTOOLS_ROOT}/src/ZoneLoading"
        "${OPENASSETTOOLS_ROOT}/src/ObjImage"
        "${OPENASSETTOOLS_ROOT}/src/Utils")
    if (mode STREQUAL "MP" AND KISAK_UNIFIED_ARCH STREQUAL "x64")
        target_include_directories(${_target} PRIVATE "${OPENASSETTOOLS_ROOT}/src/ObjCommon")
    endif()
    target_link_options(${_target} PRIVATE /MACHINE:${KISAK_UNIFIED_MACHINE} /DEBUG:FULL)
    set_target_properties(${_target} PROPERTIES
        PREFIX ""
        OUTPUT_NAME "${_target}"
        LIBRARY_OUTPUT_DIRECTORY "${UNIFIED_OUTPUT_DIR}/$<CONFIG>"
        RUNTIME_OUTPUT_DIRECTORY "${UNIFIED_OUTPUT_DIR}/$<CONFIG>"
        ARCHIVE_OUTPUT_DIRECTORY "${UNIFIED_OUTPUT_DIR}/$<CONFIG>"
        PDB_OUTPUT_DIRECTORY "${UNIFIED_OUTPUT_DIR}/$<CONFIG>"
        COMPILE_PDB_OUTPUT_DIRECTORY "${UNIFIED_OUTPUT_DIR}/$<CONFIG>"
        COMPILE_PDB_NAME "${_target}.compile"
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

    # Match the Release OAT archives' dynamic CRT and iterator ABI in each
    # target architecture, including when compiling a Debug runtime.
    set_property(TARGET ${_target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")

    target_link_libraries(${_target} PRIVATE
        "$<$<CONFIG:Debug>:${KISAK_D3DX_DEBUG}>"
        "$<$<NOT:$<CONFIG:Debug>>:${KISAK_D3DX_RELEASE}>"
        dsound.lib d3d9.lib ddraw.lib ws2_32.lib winmm.lib
        kernel32.lib user32.lib gdi32.lib winspool.lib comdlg32.lib advapi32.lib
        shell32.lib ole32.lib oleaut32.lib uuid.lib odbc32.lib odbccp32.lib dxguid.lib)
    if (KISAK_UNIFIED_ARCH STREQUAL "x86")
        target_link_libraries(${_target} PRIVATE
            "${DEPS_DIR}/msslib/mss32.lib"
            "${DEPS_DIR}/binklib/binkw32.lib"
            "${DEPS_DIR}/steamsdk/steam_api.lib")
    else()
        if (NOT EXISTS "${DEPS_DIR}/steamsdk/steam_api64.lib" OR
            NOT EXISTS "${DEPS_DIR}/steamsdk/steam_api64.dll")
            message(FATAL_ERROR "The native x64 runtime requires the matching Steamworks import library and DLL")
        endif()
        set(KISAK_FFMPEG_ROOT
            "${CMAKE_BINARY_DIR}/vcpkg-ffmpeg-manifest/vcpkg_installed/x64-windows-static-md")
        if (NOT EXISTS "${KISAK_FFMPEG_ROOT}/share/ffmpeg/FindFFMPEG.cmake")
            message(FATAL_ERROR
                "The native x64 runtime requires the pinned FFmpeg manifest under ${KISAK_FFMPEG_ROOT}. "
                "Install its x64-windows-static-md triplet before configuring the runtime.")
        endif()
        list(APPEND CMAKE_MODULE_PATH "${KISAK_FFMPEG_ROOT}/share/ffmpeg")
        find_package(FFMPEG REQUIRED)
        target_sources(${_target} PRIVATE "${SRC_DIR}/gfx_d3d/r_bink_ffmpeg.cpp")
        set_source_files_properties(
            "${SRC_DIR}/gfx_d3d/r_cinematic.cpp"
            "${DEPS_DIR}/binklib/binktextures.cpp"
            PROPERTIES COMPILE_DEFINITIONS "__RADINEXE__")
        target_include_directories(${_target} SYSTEM PRIVATE ${FFMPEG_INCLUDE_DIRS})
        target_link_directories(${_target} PRIVATE ${FFMPEG_LIBRARY_DIRS})
        target_link_libraries(${_target} PRIVATE
            ${FFMPEG_LIBRARIES}
            "${DEPS_DIR}/steamsdk/steam_api64.lib")
        add_custom_command(TARGET ${_target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${DEPS_DIR}/steamsdk/steam_api64.dll" "$<TARGET_FILE_DIR:${_target}>"
            VERBATIM)
    endif()

    set_source_files_properties(
        "${SRC_DIR}/database/db_t4_oat_adapter.cpp"
        "${SRC_DIR}/database/db_iw4_oat_adapter.cpp"
        "${SRC_DIR}/database/db_t4_frontend_ui.cpp"
        "${SRC_DIR}/database/db_t4_collision.cpp"
        "${SRC_DIR}/database/db_iw4_collision.cpp"
        "${SRC_DIR}/gfx_d3d/r_t4_preview.cpp"
        PROPERTIES COMPILE_DEFINITIONS "ARCH_${KISAK_UNIFIED_ARCH}" COMPILE_OPTIONS "/std:c++latest")
    if (mode STREQUAL "MP" AND KISAK_UNIFIED_ARCH STREQUAL "x64")
        set_source_files_properties(
            "${SRC_DIR}/database/db_t5_oat_provider.cpp"
            "${SRC_DIR}/database/db_t5_frontend_ui.cpp"
            "${SRC_DIR}/sound/snd_t5_native.cpp"
            "${SRC_DIR}/gfx_d3d/t5_frame_state.cpp"
            "${SRC_DIR}/gfx_d3d/t5_native_postfx.cpp"
            "${SRC_DIR}/gfx_d3d/t5_native_images.cpp"
            "${SRC_DIR}/gfx_d3d/t5_native_draw.cpp"
            "${SRC_DIR}/gfx_d3d/t5_model_lighting.cpp"
            "${SRC_DIR}/gfx_d3d/t5_spatial_query.cpp"
            "${SRC_DIR}/gfx_d3d/t5_gameplay_world.cpp"
            "${SRC_DIR}/gfx_d3d/t5_native_pose.cpp"
            "${SRC_DIR}/gfx_d3d/t5_character_assets.cpp"
            "${SRC_DIR}/gfx_d3d/t5_character_renderer.cpp"
            "${SRC_DIR}/gfx_d3d/t5_player.cpp"
            "${SRC_DIR}/gfx_d3d/t5_world_renderer.cpp"
            "${SRC_DIR}/gfx_d3d/t5_world_runtime.cpp"
            "${SRC_DIR}/gfx_d3d/t5_native_runtime.cpp"
            PROPERTIES COMPILE_DEFINITIONS "ARCH_${KISAK_UNIFIED_ARCH}" COMPILE_OPTIONS "/std:c++latest")
    endif()
    set_source_files_properties(
        "${SRC_DIR}/database/db_t4_frontend_ui.cpp"
        PROPERTIES COMPILE_DEFINITIONS "ARCH_${KISAK_UNIFIED_ARCH}" COMPILE_OPTIONS "/std:c++latest")
    if (mode STREQUAL "MP")
        set_source_files_properties(
            "${SRC_DIR}/game_mp/t4_path_data.cpp"
            PROPERTIES COMPILE_DEFINITIONS "ARCH_${KISAK_UNIFIED_ARCH}" COMPILE_OPTIONS "/std:c++latest")
    endif()
    target_link_libraries(${_target} PRIVATE
        "${OAT_LIB_DIR}/ZoneLoading.lib"
        "${OAT_LIB_DIR}/ZoneCommon.lib"
        "${OAT_LIB_DIR}/ObjCommon.lib"
        "${OAT_LIB_DIR}/ObjImage.lib"
        "${OAT_LIB_DIR}/Parser.lib"
        "${OAT_LIB_DIR}/Common.lib"
        "${OAT_LIB_DIR}/Cryptography.lib"
        "${OAT_LIB_DIR}/Utils.lib"
        "${OAT_LIB_DIR}/XMemCompress.lib"
        "${OAT_LIB_DIR}/lzx.lib"
        "${OAT_LIB_DIR}/zlib.lib"
        "${OAT_LIB_DIR}/minizip.lib"
        "${OAT_LIB_DIR}/libtomcrypt.lib"
        "${OAT_LIB_DIR}/libtommath.lib"
        "${OAT_LIB_DIR}/salsa20.lib"
        mfplat mfreadwrite mfuuid wmcodecdspuuid wmvcore ole32)
endfunction()

add_kisak_unified_runtime(MP)
if (KISAK_UNIFIED_ARCH STREQUAL "x64")
    set(KISAK_OPENAL_TARGET KisakCOD-MpRuntime)
    include("${SCRIPTS_DIR}/extern/openal.cmake")
endif()

add_executable(KisakCOD-Unified WIN32 "${SRC_DIR}/unified/unified_host.cpp")
target_include_directories(KisakCOD-Unified PRIVATE "${SRC_DIR}/unified")
target_compile_definitions(KisakCOD-Unified PRIVATE WIN32 _CONSOLE _MBCS _CRT_SECURE_NO_WARNINGS)
target_compile_options(KisakCOD-Unified PRIVATE /W3 /Zi /permissive-)
target_link_options(KisakCOD-Unified PRIVATE /MACHINE:${KISAK_UNIFIED_MACHINE} /LARGEADDRESSAWARE /DEBUG:FULL)
set_target_properties(KisakCOD-Unified PROPERTIES
    OUTPUT_NAME "KisakCOD-Unified"
    RUNTIME_OUTPUT_DIRECTORY "${UNIFIED_OUTPUT_DIR}/$<CONFIG>"
    PDB_OUTPUT_DIRECTORY "${UNIFIED_OUTPUT_DIR}/$<CONFIG>"
    COMPILE_PDB_OUTPUT_DIRECTORY "${UNIFIED_OUTPUT_DIR}/$<CONFIG>"
    COMPILE_PDB_NAME "KisakCOD-Unified.compile"
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_link_libraries(KisakCOD-Unified PRIVATE shell32 advapi32 dbghelp)

set(_KISAK_IW2_TOUJANE_WAYPOINTS
    "${KISAK_ROOT}/../../References/CoD2/iw2_bot_warfare/scriptdata/mp_toujane_tdm.wp")
set(_KISAK_IW3_BOT_WAYPOINTS
    "${KISAK_ROOT}/../../ThirdParty/References/iw3_bot_warfare/scriptdata/waypoints")
set(_KISAK_T4_CASTLE_WAYPOINTS
    "${KISAK_ROOT}/../../ThirdParty/References/t4_bot_warfare/scriptdata/waypoints/mp_castle_wp.csv")
set(_KISAK_IW3_BOT_NAMES
    "${KISAK_ROOT}/../../ThirdParty/Integration/iw3_bot_warfare_kisak/scriptdata/botnames.txt")
if (NOT EXISTS "${_KISAK_IW3_BOT_NAMES}")
    message(FATAL_ERROR "Original IW3 Bot Warfare botnames resource is missing: ${_KISAK_IW3_BOT_NAMES}")
endif()
set(_KISAK_IW2_WAYPOINT_STAGE_COMMANDS)
if (EXISTS "${_KISAK_IW2_TOUJANE_WAYPOINTS}")
    list(APPEND _KISAK_IW2_WAYPOINT_STAGE_COMMANDS
        COMMAND ${CMAKE_COMMAND} -E make_directory "${UNIFIED_OUTPUT_DIR}/mp_scripts/scriptdata"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_KISAK_IW2_TOUJANE_WAYPOINTS}"
            "${UNIFIED_OUTPUT_DIR}/mp_scripts/scriptdata/mp_toujane_tdm.wp")
endif()
set(_KISAK_IW3_WAYPOINT_STAGE_COMMANDS)
if (IS_DIRECTORY "${_KISAK_IW3_BOT_WAYPOINTS}")
    list(APPEND _KISAK_IW3_WAYPOINT_STAGE_COMMANDS
        COMMAND ${CMAKE_COMMAND} -E make_directory "${UNIFIED_OUTPUT_DIR}/mp_scripts/scriptdata/waypoints"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${_KISAK_IW3_BOT_WAYPOINTS}"
            "${UNIFIED_OUTPUT_DIR}/mp_scripts/scriptdata/waypoints"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_KISAK_T4_CASTLE_WAYPOINTS}"
            "${UNIFIED_OUTPUT_DIR}/mp_scripts/scriptdata/waypoints/mp_castle_wp.csv")
else()
    message(FATAL_ERROR "Original IW3 Bot Warfare waypoint directory is missing: ${_KISAK_IW3_BOT_WAYPOINTS}")
endif()
# Rust and Highrise graphs are from iNeedBots' IW4 Bot Warfare.
set(_KISAK_IW4_BOT_WAYPOINTS
    "${KISAK_ROOT}/../../ThirdParty/References/iw4-iw5-thirdperson/iw4_bot_warfare/scriptdata/waypoints")
foreach(_KISAK_IW4_BOT_MAP IN ITEMS mp_rust mp_highrise)
    if (EXISTS "${_KISAK_IW4_BOT_WAYPOINTS}/${_KISAK_IW4_BOT_MAP}_wp.csv")
        list(APPEND _KISAK_IW3_WAYPOINT_STAGE_COMMANDS
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${_KISAK_IW4_BOT_WAYPOINTS}/${_KISAK_IW4_BOT_MAP}_wp.csv"
                "${UNIFIED_OUTPUT_DIR}/mp_scripts/scriptdata/waypoints/")
    endif()
endforeach()
add_custom_target(KisakCOD-IW3BotWarfareScripts
    COMMAND ${CMAKE_COMMAND} -E make_directory "${UNIFIED_OUTPUT_DIR}/campaign_scripts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SRC_DIR}/../scripts/iw3_campaign_bot_warfare.gsc"
        "${UNIFIED_OUTPUT_DIR}/campaign_scripts/iw3_campaign_bot_warfare.gsc"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${SRC_DIR}/../scripts/iw3_bot_warfare"
        "${UNIFIED_OUTPUT_DIR}/campaign_scripts/iw3_bot_warfare"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${UNIFIED_OUTPUT_DIR}/mp_scripts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SRC_DIR}/../scripts/iw3_multiplayer_bot_warfare.gsc"
        "${UNIFIED_OUTPUT_DIR}/mp_scripts/iw3_multiplayer_bot_warfare.gsc"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SRC_DIR}/../scripts/mp/maps/mp/jsg_t5_nuked.gsc" "${UNIFIED_OUTPUT_DIR}/mp_scripts/jsg_t5_nuked.gsc"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${UNIFIED_OUTPUT_DIR}/mp_scripts/maps/mp/gametypes"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SRC_DIR}/../scripts/mp/maps/mp/gametypes/_hud_util.gsc"
        "${UNIFIED_OUTPUT_DIR}/mp_scripts/maps/mp/gametypes/_hud_util.gsc"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SRC_DIR}/../scripts/mp/maps/mp/gametypes/_globallogic.gsc"
        "${UNIFIED_OUTPUT_DIR}/mp_scripts/maps/mp/gametypes/_globallogic.gsc"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SRC_DIR}/../scripts/mp/maps/mp/gametypes/_hud_message.gsc"
        "${UNIFIED_OUTPUT_DIR}/mp_scripts/maps/mp/gametypes/_hud_message.gsc"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SRC_DIR}/../scripts/mp/maps/mp/gametypes/_damagefeedback.gsc"
        "${UNIFIED_OUTPUT_DIR}/mp_scripts/maps/mp/gametypes/_damagefeedback.gsc"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SRC_DIR}/../scripts/mp/maps/mp/gametypes/_rank.gsc"
        "${UNIFIED_OUTPUT_DIR}/mp_scripts/maps/mp/gametypes/_rank.gsc"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SRC_DIR}/../scripts/mp/maps/mp/gametypes/_class.gsc"
        "${UNIFIED_OUTPUT_DIR}/mp_scripts/maps/mp/gametypes/_class.gsc"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SRC_DIR}/../scripts/mp/_utility.gsc"
        "${UNIFIED_OUTPUT_DIR}/mp_scripts/maps/mp/_utility.gsc"
    ${_KISAK_IW2_WAYPOINT_STAGE_COMMANDS}
    ${_KISAK_IW3_WAYPOINT_STAGE_COMMANDS}
    VERBATIM)
add_dependencies(KisakCOD-Unified KisakCOD-IW3BotWarfareScripts)

if (KISAK_UNIFIED_ARCH STREQUAL "x86")
file(GLOB _mss_dlls "${DEPS_DIR}/msslib/dlls/*.dll")
foreach(_dll IN LISTS _mss_dlls)
    add_custom_command(TARGET KisakCOD-Unified POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_dll}" "$<TARGET_FILE_DIR:KisakCOD-Unified>"
        VERBATIM)
endforeach()
file(GLOB _mss_plugins CONFIGURE_DEPENDS
    "${DEPS_DIR}/msslib/dlls/miles/*.asi"
    "${DEPS_DIR}/msslib/dlls/miles/*.flt")
if (NOT EXISTS "${DEPS_DIR}/msslib/dlls/miles/mssmp3.asi")
    message(FATAL_ERROR "Miles runtime is missing its matching MP3 provider")
endif()
add_custom_target(KisakCOD-MilesProviders
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:KisakCOD-Unified>/miles"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${_mss_plugins} "$<TARGET_FILE_DIR:KisakCOD-Unified>/miles"
    VERBATIM)
add_dependencies(KisakCOD-Unified KisakCOD-MilesProviders)
add_custom_command(TARGET KisakCOD-Unified POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${UNIFIED_OUTPUT_DIR}/mp_scripts/scriptdata"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${_KISAK_IW3_BOT_NAMES}"
        "${UNIFIED_OUTPUT_DIR}/mp_scripts/scriptdata/botnames.txt"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${UNIFIED_OUTPUT_DIR}/mp_scripts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${DEPS_DIR}/steamsdk/steam_api.dll" "$<TARGET_FILE_DIR:KisakCOD-Unified>"
    VERBATIM)
add_custom_command(TARGET KisakCOD-Unified POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${DEPS_DIR}/binklib/binkw32.dll" "$<TARGET_FILE_DIR:KisakCOD-Unified>"
    VERBATIM)
endif()
add_custom_command(TARGET KisakCOD-Unified POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${UNIFIED_OUTPUT_DIR}/mp_scripts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SRC_DIR}/../scripts/iw3_multiplayer_bot_warfare.gsc"
        "${UNIFIED_OUTPUT_DIR}/mp_scripts/iw3_multiplayer_bot_warfare.gsc"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SRC_DIR}/../scripts/mp/maps/mp/jsg_t5_nuked.gsc" "${UNIFIED_OUTPUT_DIR}/mp_scripts/jsg_t5_nuked.gsc"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${UNIFIED_OUTPUT_DIR}/mp_scripts/maps/mp/gametypes"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SRC_DIR}/../scripts/mp/maps/mp/gametypes/_hud_util.gsc"
        "${UNIFIED_OUTPUT_DIR}/mp_scripts/maps/mp/gametypes/_hud_util.gsc"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SRC_DIR}/../scripts/mp/maps/mp/gametypes/_globallogic.gsc"
        "${UNIFIED_OUTPUT_DIR}/mp_scripts/maps/mp/gametypes/_globallogic.gsc"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SRC_DIR}/../scripts/mp/maps/mp/gametypes/_hud_message.gsc"
        "${UNIFIED_OUTPUT_DIR}/mp_scripts/maps/mp/gametypes/_hud_message.gsc"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SRC_DIR}/../scripts/mp/maps/mp/gametypes/_damagefeedback.gsc"
        "${UNIFIED_OUTPUT_DIR}/mp_scripts/maps/mp/gametypes/_damagefeedback.gsc"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SRC_DIR}/../scripts/mp/maps/mp/gametypes/_rank.gsc"
        "${UNIFIED_OUTPUT_DIR}/mp_scripts/maps/mp/gametypes/_rank.gsc"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SRC_DIR}/../scripts/mp/maps/mp/gametypes/_class.gsc"
        "${UNIFIED_OUTPUT_DIR}/mp_scripts/maps/mp/gametypes/_class.gsc"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SRC_DIR}/../scripts/mp/_utility.gsc"
        "${UNIFIED_OUTPUT_DIR}/mp_scripts/maps/mp/_utility.gsc"
    VERBATIM)
if (EXISTS "${_KISAK_IW2_TOUJANE_WAYPOINTS}")
    add_custom_command(TARGET KisakCOD-Unified POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${UNIFIED_OUTPUT_DIR}/mp_scripts/scriptdata"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_KISAK_IW2_TOUJANE_WAYPOINTS}"
            "${UNIFIED_OUTPUT_DIR}/mp_scripts/scriptdata/mp_toujane_tdm.wp"
        VERBATIM)
else()
    message(STATUS "IW2 Toujane Bot Warfare graph not found; runtime navigation data will not be staged")
endif()
add_custom_command(TARGET KisakCOD-Unified POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${UNIFIED_OUTPUT_DIR}/campaign_scripts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SRC_DIR}/../scripts/iw3_campaign_bot_warfare.gsc"
        "${UNIFIED_OUTPUT_DIR}/campaign_scripts/iw3_campaign_bot_warfare.gsc"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SRC_DIR}/../scripts/iw3_campaign_bot_internal.gsc"
        "${UNIFIED_OUTPUT_DIR}/campaign_scripts/iw3_campaign_bot_internal.gsc"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${SRC_DIR}/../scripts/iw3_bot_warfare"
        "${UNIFIED_OUTPUT_DIR}/campaign_scripts/iw3_bot_warfare"
    VERBATIM)
set(_campaign_support_zones
    iw3_campaign_mp_models.ff
    iw3_campaign_sp_actor_models.ff
    iw3_campaign_mp_models_shocks.ff
    iw3_campaign_dog_reactions.ff
    iw3_xmodel_compatibility.ff)
foreach(_zone IN LISTS _campaign_support_zones)
    if (EXISTS "${KISAK_CAMPAIGN_SUPPORT_ZONE_DIR}/${_zone}")
        add_custom_command(TARGET KisakCOD-Unified POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${UNIFIED_OUTPUT_DIR}/zone/english"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${KISAK_CAMPAIGN_SUPPORT_ZONE_DIR}/${_zone}"
                "${UNIFIED_OUTPUT_DIR}/zone/english/${_zone}"
            VERBATIM)
    else()
        message(WARNING "Campaign support fastfile is missing: ${KISAK_CAMPAIGN_SUPPORT_ZONE_DIR}/${_zone}")
    endif()
endforeach()

# These model-only packages are loaded only for Blackout by the campaign
# server path. Keep them out of the general campaign support-zone set.
set(_blackout_character_zones
    iw3_blackout_char_sas_hugh.ff
    iw3_blackout_char_sas_mac.ff
    iw3_blackout_char_sas_peter.ff
    iw3_blackout_char_sas_todd.ff
    iw3_blackout_char_sas_zied.ff
    iw3_blackout_char_russian_loyalist_a.ff
    iw3_blackout_char_russian_loyalist_b.ff
    iw3_blackout_char_russian_loyalist_c.ff
    iw3_hands_sas_woodland.ff
    iw3_hands_sas_black_kit.ff)
foreach(_zone IN LISTS _blackout_character_zones)
    if (EXISTS "${KISAK_BLACKOUT_CHARACTER_ZONE_DIR}/${_zone}")
        add_custom_command(TARGET KisakCOD-Unified POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${UNIFIED_OUTPUT_DIR}/zone/english"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${KISAK_BLACKOUT_CHARACTER_ZONE_DIR}/${_zone}"
                "${UNIFIED_OUTPUT_DIR}/zone/english/${_zone}"
            VERBATIM)
    else()
        kisakcod_missing_campaign_character_zone("Blackout character fastfile is missing: ${KISAK_BLACKOUT_CHARACTER_ZONE_DIR}/${_zone}")
    endif()
endforeach()

# F.N.G. campaign players use the native CoD4 MP Killhouse SAS archetypes.
# Keep their model-only supplement scoped to Killhouse instead of treating it
# as a shared campaign or Blackout character package.
set(KISAK_KILLHOUSE_CHARACTER_ZONE_FILE
    "${KISAK_KILLHOUSE_CHARACTER_ZONE_DIR}/iw3_killhouse_sas_player_models.ff")
if (EXISTS "${KISAK_KILLHOUSE_CHARACTER_ZONE_FILE}")
    add_custom_command(TARGET KisakCOD-Unified POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${UNIFIED_OUTPUT_DIR}/zone/english"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${KISAK_KILLHOUSE_CHARACTER_ZONE_FILE}"
            "${UNIFIED_OUTPUT_DIR}/zone/english/iw3_killhouse_sas_player_models.ff"
        VERBATIM)
else()
    kisakcod_missing_campaign_character_zone("F.N.G. SAS player-model fastfile is missing: ${KISAK_KILLHOUSE_CHARACTER_ZONE_FILE}")
endif()

# Bog B's converted USMC player roster is mission scoped and must not enter
# the shared campaign support package.
if (EXISTS "${KISAK_BOG_B_CHARACTER_ZONE_FILE}")
    add_custom_command(TARGET KisakCOD-Unified POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${UNIFIED_OUTPUT_DIR}/zone/english"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${KISAK_BOG_B_CHARACTER_ZONE_FILE}"
            "${UNIFIED_OUTPUT_DIR}/zone/english/iw3_bog_b_usmc_players.ff"
        VERBATIM)
else()
    kisakcod_missing_campaign_character_zone("Bog B USMC player fastfile is missing: ${KISAK_BOG_B_CHARACTER_ZONE_FILE}")
endif()

# Cargo's retail map references Mark's SP body, which is stored in other
# campaign fastfiles. Stage the generated model-only supplement with this
# unified candidate when the local asset build has produced it.
set(KISAK_CARGOSHIP_MARK_SUPPORT_ZONE_FILE
    "${CMAKE_BINARY_DIR}/cargoship-model-zone-build/out/iw3_campaign_sp_cargoship_mark.ff" CACHE FILEPATH
    "Generated model-only CoD4 Cargo Ship support fastfile")
if (EXISTS "${KISAK_CARGOSHIP_MARK_SUPPORT_ZONE_FILE}")
    add_custom_command(TARGET KisakCOD-Unified POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${UNIFIED_OUTPUT_DIR}/zone/english"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${KISAK_CARGOSHIP_MARK_SUPPORT_ZONE_FILE}"
            "${UNIFIED_OUTPUT_DIR}/zone/english/iw3_campaign_sp_cargoship_mark.ff"
        VERBATIM)
else()
    message(WARNING "Cargo Ship Mark support fastfile is missing: ${KISAK_CARGOSHIP_MARK_SUPPORT_ZONE_FILE}")
endif()

set(KISAK_CARGOSHIP_BORIS_SUPPORT_ZONE_FILE
    "${CMAKE_BINARY_DIR}/cargoship-boris-legacy-build-complete/zone/english/iw3_campaign_sp_cargoship_boris.ff" CACHE FILEPATH
    "Generated model-only CoD4 Cargo Ship support fastfile")
if (EXISTS "${KISAK_CARGOSHIP_BORIS_SUPPORT_ZONE_FILE}")
    add_custom_command(TARGET KisakCOD-Unified POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${UNIFIED_OUTPUT_DIR}/zone/english"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${KISAK_CARGOSHIP_BORIS_SUPPORT_ZONE_FILE}"
            "${UNIFIED_OUTPUT_DIR}/zone/english/iw3_campaign_sp_cargoship_boris.ff"
        VERBATIM)
else()
    message(WARNING "Cargo Ship Boris support fastfile is missing: ${KISAK_CARGOSHIP_BORIS_SUPPORT_ZONE_FILE}")
endif()

option(KISAK_BUILD_PORTABILITY_TESTS "Build the production portability contract tests" OFF)
if (KISAK_BUILD_PORTABILITY_TESTS)
    enable_testing()
    add_executable(PortabilityContractsTest
        "${KISAK_ROOT}/tests/portability_contracts_test.cpp"
        "${SRC_DIR}/database/db_relocation.cpp"
        "${SRC_DIR}/EffectsCore/fx_archive_disk32.cpp"
        "${SRC_DIR}/EffectsCore/fx_archive_system_disk32.cpp"
        "${SRC_DIR}/EffectsCore/fx_archive_buffers_disk32.cpp")
    target_include_directories(PortabilityContractsTest PRIVATE "${SRC_DIR}")
    add_test(NAME PortabilityContracts COMMAND PortabilityContractsTest)

    add_executable(XAnimRawReaderContractsTest
        "${KISAK_ROOT}/tests/xanim_load_test.cpp"
        "${SRC_DIR}/xanim/buf_cursor.cpp")
    target_include_directories(XAnimRawReaderContractsTest PRIVATE "${SRC_DIR}")
    target_compile_features(XAnimRawReaderContractsTest PRIVATE cxx_std_20)
    add_test(NAME XAnimRawReaderContracts COMMAND XAnimRawReaderContractsTest)

    add_executable(XModelRawReaderContractsTest
        "${KISAK_ROOT}/tests/xmodel_load_test.cpp"
        "${SRC_DIR}/xanim/buf_cursor.cpp")
    target_include_directories(XModelRawReaderContractsTest PRIVATE "${SRC_DIR}")
    target_compile_features(XModelRawReaderContractsTest PRIVATE cxx_std_20)
    add_test(NAME XModelRawReaderContracts COMMAND XModelRawReaderContractsTest)

    add_executable(WorkerQueueAtomicTests
        "${KISAK_ROOT}/tests/worker_queue_atomic_tests.cpp")
    target_include_directories(WorkerQueueAtomicTests PRIVATE "${SRC_DIR}")
    target_compile_features(WorkerQueueAtomicTests PRIVATE cxx_std_20)
    add_test(NAME WorkerQueueAtomic COMMAND WorkerQueueAtomicTests)

    add_executable(MaterialNativeContractsTest
        "${KISAK_ROOT}/tests/material_native_contracts_test.cpp")
    target_include_directories(MaterialNativeContractsTest PRIVATE "${SRC_DIR}" "${DEPS_DIR}")
    target_compile_features(MaterialNativeContractsTest PRIVATE cxx_std_20)
    set_target_properties(MaterialNativeContractsTest PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_test(NAME MaterialNativeContracts COMMAND MaterialNativeContractsTest)

    # Compile the debugger's production parser, evaluator, watcher, call-stack,
    # and script-window list bodies against the native records used by MP.
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
    set(_debugger_slice "")
    function(kisakcod_append_debugger_slice FILE TAG)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${SRC_DIR}/script/${FILE}")
        file(READ "${SRC_DIR}/script/${FILE}" _source)
        string(FIND "${_source}" "//SCRIPT_DEBUGGER_${TAG}_BEGIN" _begin)
        string(FIND "${_source}" "//SCRIPT_DEBUGGER_${TAG}_END" _end)
        if (_begin EQUAL -1 OR _end LESS_EQUAL _begin)
            message(FATAL_ERROR "Production debugger slice ${TAG} is missing")
        endif()
        math(EXPR _length "${_end} - ${_begin}")
        string(SUBSTRING "${_source}" ${_begin} ${_length} _body)
        set(_debugger_slice "${_debugger_slice}${_body}\n" PARENT_SCOPE)
    endfunction()
    kisakcod_append_debugger_slice(scr_vm.h VM_TYPES)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/script_debugger_types.inc" "${_debugger_slice}")
    set(_debugger_slice "")
    kisakcod_append_debugger_slice(scr_parsetree.cpp ORDINARY_NODES)
    kisakcod_append_debugger_slice(scr_parsetree.cpp SCR_ALLOCDEBUGEXPR)
    kisakcod_append_debugger_slice(scr_parsetree.cpp DEBUGGER_NODE0)
    kisakcod_append_debugger_slice(scr_parsetree.cpp DEBUGGER_NODE1)
    kisakcod_append_debugger_slice(scr_parsetree.cpp DEBUGGER_NODE2)
    kisakcod_append_debugger_slice(scr_parsetree.cpp DEBUGGER_NODE3)
    kisakcod_append_debugger_slice(scr_parsetree.cpp DEBUGGER_NODE4)
    kisakcod_append_debugger_slice(scr_parsetree.cpp DEBUGGER_PREPEND_NODE)
    kisakcod_append_debugger_slice(scr_parsetree.cpp DEBUGGER_BUFFER)
    kisakcod_append_debugger_slice(scr_parsetree.cpp DEBUGGER_STRING)
    kisakcod_append_debugger_slice(scr_parsetree.cpp LINKED_LIST_END)
    kisakcod_append_debugger_slice(scr_parsetree.cpp PREPEND_NODE)
    kisakcod_append_debugger_slice(scr_parsetree.cpp APPEND_NODE)
    kisakcod_append_debugger_slice(scr_compiler2.cpp COUNT)
    kisakcod_append_debugger_slice(scr_evaluate.cpp SCR_COMPILEEXPRESSION)
    kisakcod_append_debugger_slice(scr_evaluate.cpp SCR_COMPILEPRIMITIVEEXPRESSION)
    kisakcod_append_debugger_slice(scr_evaluate.cpp SCR_COMPILEVARIABLEEXPRESSION)
    kisakcod_append_debugger_slice(scr_evaluate.cpp SCR_COMPILEPRIMITIVEEXPRESSIONFIELDOBJECT)
    kisakcod_append_debugger_slice(scr_evaluate.cpp SCR_COMPILEPRIMITIVEEXPRESSIONLIST)
    kisakcod_append_debugger_slice(scr_evaluate.cpp SCR_COMPILECALLEXPRESSION)
    kisakcod_append_debugger_slice(scr_evaluate.cpp SCR_GETBUILTIN)
    kisakcod_append_debugger_slice(scr_evaluate.cpp SCR_COMPILEFUNCTION)
    kisakcod_append_debugger_slice(scr_evaluate.cpp SCR_COMPILECALLEXPRESSIONLIST)
    kisakcod_append_debugger_slice(scr_evaluate.cpp SCR_COMPILEMETHOD)
    kisakcod_append_debugger_slice(scr_evaluate.cpp SCR_GETVALUE)
    kisakcod_append_debugger_slice(scr_evaluate.cpp SCR_PREEVALBUILTIN)
    kisakcod_append_debugger_slice(scr_evaluate.cpp SCR_POSTEVALBUILTIN)
    kisakcod_append_debugger_slice(scr_evaluate.cpp SCR_EVALFUNCTION)
    kisakcod_append_debugger_slice(scr_evaluate.cpp SCR_EVALMETHOD)
    kisakcod_append_debugger_slice(scr_variable.cpp ENTITY_FIELD)
    kisakcod_append_debugger_slice(scr_variable.cpp EQUALITY)
    kisakcod_append_debugger_slice(scr_debugger.cpp WATCH_EQUAL)
    kisakcod_append_debugger_slice(scr_debugger.cpp SORT_CHILDREN)
    kisakcod_append_debugger_slice(../ui/ui_component.cpp WATCH_POST)
    kisakcod_append_debugger_slice(scr_compiler2.cpp BUILTIN_TYPES)
    kisakcod_append_debugger_slice(scr_compiler2.cpp CACHE_TYPE)
    kisakcod_append_debugger_slice(scr_compiler2.cpp UNCACHE_TYPE)
    kisakcod_append_debugger_slice(scr_compiler2.cpp METHOD_CACHE)
    kisakcod_append_debugger_slice(../ui/ui_component.cpp WATCH_CHILD_ARRAYS)
    kisakcod_append_debugger_slice(../ui/ui_component.cpp CALLSTACK_UPDATE)
    kisakcod_append_debugger_slice(../ui/ui_component.cpp SCRIPT_LIST_ADD)
    kisakcod_append_debugger_slice(../ui/ui_component.cpp SCRIPT_LIST_DELETE)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/script_debugger_slice.inc" "${_debugger_slice}")
    add_executable(ScriptDebuggerPointerTest "${KISAK_ROOT}/tests/script_debugger_pointer_test.cpp")
    target_include_directories(ScriptDebuggerPointerTest PRIVATE "${SRC_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/generated")
    target_compile_definitions(ScriptDebuggerPointerTest PRIVATE KISAK_MP KISAK_DEDI_HEADLESS=1)
    if (CMAKE_SIZEOF_VOID_P EQUAL 8)
        target_compile_definitions(ScriptDebuggerPointerTest PRIVATE KISAK_REQUIRE_HIGH_POINTERS)
    endif()
    target_compile_features(ScriptDebuggerPointerTest PRIVATE cxx_std_20)
    if (MSVC)
        target_compile_options(ScriptDebuggerPointerTest PRIVATE /W0)
    else()
        target_compile_options(ScriptDebuggerPointerTest PRIVATE -w)
    endif()
    add_test(NAME ScriptDebuggerPointerContracts COMMAND ScriptDebuggerPointerTest)

    if (CMAKE_SIZEOF_VOID_P EQUAL 8)
        add_executable(DvarPointerTests
            "${KISAK_ROOT}/tests/dvar_pointer_tests.cpp"
            "${SRC_DIR}/universal/dvar.cpp")
        target_include_directories(DvarPointerTests PRIVATE "${SRC_DIR}" "${DEPS_DIR}")
        target_compile_features(DvarPointerTests PRIVATE cxx_std_20)
        target_compile_definitions(DvarPointerTests PRIVATE KISAK_MP)
        if (MSVC)
            target_compile_options(DvarPointerTests PRIVATE /Gy)
            target_link_options(DvarPointerTests PRIVATE /OPT:REF)
        endif()
        add_test(NAME DvarPointerRoundTrips COMMAND DvarPointerTests)
    endif()

    if (CMAKE_SIZEOF_VOID_P EQUAL 8 AND MSVC)
        add_executable(DevGuiNativeContractsTest
            "${KISAK_ROOT}/tests/devgui_native_contracts_test.cpp")
        target_include_directories(DevGuiNativeContractsTest PRIVATE "${SRC_DIR}" "${DEPS_DIR}")
        target_compile_features(DevGuiNativeContractsTest PRIVATE cxx_std_20)
        target_compile_definitions(DevGuiNativeContractsTest PRIVATE KISAK_MP)
        set_target_properties(DevGuiNativeContractsTest PROPERTIES
            MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
        add_test(NAME DevGuiNativeContracts COMMAND DevGuiNativeContractsTest)
    endif()
endif()

option(KISAK_BUILD_SESSION_ROSTER_TESTS "Build focused tests for the shared session roster" OFF)
if (KISAK_BUILD_SESSION_ROSTER_TESTS)
    enable_testing()
    add_executable(SessionRosterTest
        "${KISAK_ROOT}/tests/session_roster_test.cpp"
        "${SRC_DIR}/qcommon/session_roster.cpp"
        "${SRC_DIR}/qcommon/session_roster.h")
    target_include_directories(SessionRosterTest PRIVATE "${SRC_DIR}")
    set_target_properties(SessionRosterTest PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/session-roster-tests/$<CONFIG>"
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_test(NAME SessionRosterOwnership COMMAND SessionRosterTest)
endif()

# Keep the existing Win32 pair on the default host build. The AMD64 host can
# be built on its own for crash diagnostics while the MP runtime is ported.
if (KISAK_UNIFIED_ARCH STREQUAL "x86")
    add_dependencies(KisakCOD-Unified KisakCOD-MpRuntime)
endif()
