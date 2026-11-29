cmake_minimum_required(VERSION 3.20)
project(KisakCODUnified LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(KISAK_PLATFORM win32)

get_filename_component(KISAK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(SRC_DIR "${KISAK_ROOT}/src")
set(DEPS_DIR "${KISAK_ROOT}/deps")
set(SCRIPTS_DIR "${KISAK_ROOT}/scripts")
set(PLATFORM_DIR "${SCRIPTS_DIR}/platform")
set(UNIFIED_OUTPUT_DIR "${CMAKE_BINARY_DIR}/app" CACHE PATH "Isolated output folder for KisakCOD-Unified")
set(KISAK_CAMPAIGN_SUPPORT_ZONE_DIR
    "${KISAK_ROOT}/../../Build/JohnShootsgood/unified/war-pig/app/zone/english" CACHE PATH
    "Directory containing the three generated CoD4 campaign support fastfiles")

# The unified target compiles the MP-derived gameplay runtime only. Its OAT
# T4 bridge provides the existing World at War MP and Zombies routes.
set(OPENASSETTOOLS_ROOT "${KISAK_ROOT}/../References/OpenAssetTools" CACHE PATH
    "Path to OpenAssetTools source and build tree")
set(OAT_LIB_DIR "${OPENASSETTOOLS_ROOT}/build/lib/Release_x86")
if (NOT EXISTS "${OPENASSETTOOLS_ROOT}/src/ZoneLoading/ZoneLoading.h")
    message(FATAL_ERROR "OpenAssetTools was not found at ${OPENASSETTOOLS_ROOT}")
endif()

if (NOT WIN32 OR NOT MSVC)
    message(FATAL_ERROR "KisakCOD unified runtimes currently require the Win32 MSVC toolchain.")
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
set(DXSDK_LIB_DIR "${DXSDK_DIR}/lib/x86")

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
        "${SRC_DIR}/database/db_t4_frontend_ui.cpp"
        "${SRC_DIR}/database/db_t4_collision.cpp"
        "${SRC_DIR}/gfx_d3d/r_t4_preview.cpp"
        "${SRC_DIR}/sound/snd_t4_xwma.cpp"
        "${SRC_DIR}/sound/snd_t4_wave.cpp")

    add_library(${_target} SHARED ${_sources})
    add_dependencies(${_target} update_build_number)
    target_compile_definitions(${_target} PRIVATE
        ${_mode_define} KISAK_UNIFIED_RUNTIME CINEMA USE_SEPARATE_BLIT_TEXTURE
        WIN32 _CONSOLE _MBCS _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE)
    target_compile_options(${_target} PRIVATE /MP /W3 /we4700 /Zi /permissive-)
    target_include_directories(${_target} PRIVATE
        "${SRC_DIR}" "${DEPS_DIR}" "${DXSDK_INC_DIR}" "${BUILD_GENERATED_DIR}"
        "${DEPS_DIR}/msslib" "${DEPS_DIR}/steamsdk" "${DEPS_DIR}/binklib")
    target_compile_definitions(${_target} PRIVATE "$<$<CONFIG:Debug>:_ITERATOR_DEBUG_LEVEL=0>")
    target_include_directories(${_target} PRIVATE
        "${OPENASSETTOOLS_ROOT}/src/Common"
        "${OPENASSETTOOLS_ROOT}/src/ZoneCommon"
        "${OPENASSETTOOLS_ROOT}/src/ZoneLoading"
        "${OPENASSETTOOLS_ROOT}/src/Utils")
    target_link_directories(${_target} PRIVATE
        "${DXSDK_LIB_DIR}" "${DEPS_DIR}/msslib" "${DEPS_DIR}/steamsdk" "${DEPS_DIR}/binklib")
    target_link_options(${_target} PRIVATE /MACHINE:X86 /DEBUG:FULL)
    set_target_properties(${_target} PROPERTIES
        PREFIX ""
        OUTPUT_NAME "${_target}"
        LIBRARY_OUTPUT_DIRECTORY "${UNIFIED_OUTPUT_DIR}/$<CONFIG>"
        RUNTIME_OUTPUT_DIRECTORY "${UNIFIED_OUTPUT_DIR}/$<CONFIG>"
        ARCHIVE_OUTPUT_DIRECTORY "${UNIFIED_OUTPUT_DIR}/$<CONFIG>"
        PDB_OUTPUT_DIRECTORY "${UNIFIED_OUTPUT_DIR}/$<CONFIG>"
        COMPILE_PDB_OUTPUT_DIRECTORY "${UNIFIED_OUTPUT_DIR}/$<CONFIG>"
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

    # The supplied OpenAssetTools Release_x86 archives use the dynamic release
    # CRT and iterator ABI. Match that ABI in both isolated runtime modules.
    set_property(TARGET ${_target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")

    set(_d3dx_lib "$<$<CONFIG:Debug>:d3dx9d.lib>" "$<$<NOT:$<CONFIG:Debug>>:d3dx9.lib>")
    target_link_libraries(${_target} PRIVATE
        mss32.lib dsound.lib ${_d3dx_lib} d3d9.lib ddraw.lib ws2_32.lib winmm.lib
        kernel32.lib user32.lib gdi32.lib winspool.lib comdlg32.lib advapi32.lib
        shell32.lib ole32.lib oleaut32.lib uuid.lib odbc32.lib odbccp32.lib
        binkw32.lib steam_api.lib dxguid.lib)

    set_source_files_properties(
        "${SRC_DIR}/database/db_t4_oat_adapter.cpp"
        "${SRC_DIR}/database/db_t4_frontend_ui.cpp"
        "${SRC_DIR}/database/db_t4_collision.cpp"
        "${SRC_DIR}/gfx_d3d/r_t4_preview.cpp"
        PROPERTIES COMPILE_DEFINITIONS "ARCH_x86" COMPILE_OPTIONS "/std:c++latest")
    set_source_files_properties(
        "${SRC_DIR}/database/db_t4_frontend_ui.cpp"
        PROPERTIES COMPILE_DEFINITIONS "ARCH_x86" COMPILE_OPTIONS "/std:c++latest")
    if (mode STREQUAL "MP")
        set_source_files_properties(
            "${SRC_DIR}/game_mp/t4_path_data.cpp"
            PROPERTIES COMPILE_DEFINITIONS "ARCH_x86" COMPILE_OPTIONS "/std:c++latest")
    endif()
    target_link_libraries(${_target} PRIVATE
        "${OAT_LIB_DIR}/ZoneLoading.lib"
        "${OAT_LIB_DIR}/ZoneCommon.lib"
        "${OAT_LIB_DIR}/ObjCommon.lib"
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

add_executable(KisakCOD-Unified WIN32 "${SRC_DIR}/unified/unified_host.cpp")
target_include_directories(KisakCOD-Unified PRIVATE "${SRC_DIR}/unified")
target_compile_definitions(KisakCOD-Unified PRIVATE WIN32 _CONSOLE _MBCS _CRT_SECURE_NO_WARNINGS)
target_compile_options(KisakCOD-Unified PRIVATE /W3 /Zi /permissive-)
target_link_options(KisakCOD-Unified PRIVATE /MACHINE:X86 /LARGEADDRESSAWARE /DEBUG:FULL)
set_target_properties(KisakCOD-Unified PROPERTIES
    OUTPUT_NAME "KisakCOD-Unified"
    RUNTIME_OUTPUT_DIRECTORY "${UNIFIED_OUTPUT_DIR}/$<CONFIG>"
    PDB_OUTPUT_DIRECTORY "${UNIFIED_OUTPUT_DIR}/$<CONFIG>"
    COMPILE_PDB_OUTPUT_DIRECTORY "${UNIFIED_OUTPUT_DIR}/$<CONFIG>"
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_link_libraries(KisakCOD-Unified PRIVATE shell32 advapi32 dbghelp)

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
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${DEPS_DIR}/steamsdk/steam_api.dll" "$<TARGET_FILE_DIR:KisakCOD-Unified>"
    VERBATIM)
add_custom_command(TARGET KisakCOD-Unified POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${DEPS_DIR}/binklib/binkw32.dll" "$<TARGET_FILE_DIR:KisakCOD-Unified>"
    VERBATIM)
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

add_dependencies(KisakCOD-Unified KisakCOD-MpRuntime)
