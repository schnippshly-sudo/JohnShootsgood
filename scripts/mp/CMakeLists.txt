message("----- KisakCOD Client(MP) -----")

# Set project name to mp
project(KisakCOD-mp)

# Include all common files between mp/sp/dedi
include(${SCRIPTS_DIR}/common_files.cmake)

# Include all files specific to mp
include(mp_files.cmake)

# Create the source groups
include(${SCRIPTS_DIR}/source_groups.cmake)

# message(${SRC_DIR})
include (${PLATFORM_DIR}/${KISAK_PLATFORM}/platform.cmake)

# Add the new executable
add_executable(${PROJECT_NAME}
    ${SRCROOT}
    ${DYNENTITY} 
    ${EFFECTSCORE} 
    ${AIM_ASSIST} 
    ${BGAME} 
    ${BINKLIB} 
    ${CGAME} 
    ${CGAME_MP} 
    ${CLIENT} 
    ${CLIENT_MP} 
    ${COMMON} 
    ${DATABASE} 
    ${DEVGUI} 
    ${GAME} 
    ${GAME_MP} 
    ${GFX_D3D} 
    ${GROUPVOICE} 
    ${GROUPVOICE_SPEEX} 
    ${MSSLIB} 
    ${ODE} 
    ${PHYSICS} 
    ${PHYSICS_ODE} 
    ${QCOMMON} 
    ${RAGDOLL} 
    ${SCRIPT} 
    ${SERVER} 
    ${SERVER_MP} 
    ${SOUND}
    ${SOUND_BACKEND}
    ${SPEEX}
    ${STRINGED} 
    ${UI} 
    ${UI_MP} 
    ${UNIVERSAL} 
    ${WIN32_SRC}
    ${XANIM} 
    ${ZLIB} 
    ${STEAM_HEADERS}
    ${SRC_DIR}/database/db_t4_oat_adapter.cpp
    ${SRC_DIR}/database/db_t4_frontend_ui.cpp
    ${SRC_DIR}/database/db_t4_collision.cpp
    ${SRC_DIR}/gfx_d3d/r_t4_preview.cpp
    ${SRC_DIR}/sound/snd_t4_xwma.cpp
    ${SRC_DIR}/sound/snd_t4_wave.cpp
)

# OpenAssetTools' native T4 loader is linked only into the MP target. Its zone
# and asset pools remain isolated from KisakCOD's IW3 database.
set(OPENASSETTOOLS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../References/OpenAssetTools" CACHE PATH
    "Path to the OpenAssetTools source and build tree")
set(OAT_DEBUG_LIB_DIR "${OPENASSETTOOLS_ROOT}/build/lib/Debug_x86")
if (NOT EXISTS "${OPENASSETTOOLS_ROOT}/src/ZoneLoading/ZoneLoading.h")
    message(FATAL_ERROR "OpenAssetTools was not found at ${OPENASSETTOOLS_ROOT}")
endif()

target_include_directories(${PROJECT_NAME} PRIVATE
    "${OPENASSETTOOLS_ROOT}/src/Common"
    "${OPENASSETTOOLS_ROOT}/src/ZoneCommon"
    "${OPENASSETTOOLS_ROOT}/src/ZoneLoading"
    "${OPENASSETTOOLS_ROOT}/src/Utils"
)

target_link_libraries(${PROJECT_NAME} PRIVATE
    "${OAT_DEBUG_LIB_DIR}/ZoneLoading.lib"
    "${OAT_DEBUG_LIB_DIR}/ZoneCommon.lib"
    "${OAT_DEBUG_LIB_DIR}/ObjCommon.lib"
    "${OAT_DEBUG_LIB_DIR}/Parser.lib"
    "${OAT_DEBUG_LIB_DIR}/Common.lib"
    "${OAT_DEBUG_LIB_DIR}/Cryptography.lib"
    "${OAT_DEBUG_LIB_DIR}/Utils.lib"
    "${OAT_DEBUG_LIB_DIR}/XMemCompress.lib"
    "${OAT_DEBUG_LIB_DIR}/lzx.lib"
    "${OAT_DEBUG_LIB_DIR}/zlib.lib"
    "${OAT_DEBUG_LIB_DIR}/minizip.lib"
    "${OAT_DEBUG_LIB_DIR}/libtomcrypt.lib"
    "${OAT_DEBUG_LIB_DIR}/libtommath.lib"
    "${OAT_DEBUG_LIB_DIR}/salsa20.lib"
    mfplat
    mfreadwrite
    mfuuid
    wmcodecdspuuid
    wmvcore
    ole32
)

set_source_files_properties(${SRC_DIR}/database/db_t4_oat_adapter.cpp PROPERTIES
    COMPILE_DEFINITIONS "ARCH_x86"
    COMPILE_OPTIONS "/std:c++latest"
)
set_source_files_properties(${SRC_DIR}/database/db_t4_frontend_ui.cpp PROPERTIES
    COMPILE_DEFINITIONS "ARCH_x86"
    COMPILE_OPTIONS "/std:c++latest"
)

set_source_files_properties(${SRC_DIR}/database/db_t4_collision.cpp PROPERTIES
    COMPILE_DEFINITIONS "ARCH_x86"
    COMPILE_OPTIONS "/std:c++latest"
)

set_source_files_properties(${SRC_DIR}/gfx_d3d/r_t4_preview.cpp PROPERTIES
    COMPILE_DEFINITIONS "ARCH_x86"
    COMPILE_OPTIONS "/std:c++latest"
)

# Add multiplayer flag
target_compile_definitions(${PROJECT_NAME} PUBLIC KISAK_MP CINEMA USE_SEPARATE_BLIT_TEXTURE)

# T4 zones and their renderer geometry can exceed the default 2 GiB x86
# address space during map transitions. Permit the larger user address space
# provided to 32-bit processes by 64-bit Windows.
if (MSVC)
    target_link_options(${PROJECT_NAME} PRIVATE /LARGEADDRESSAWARE)
endif()

# Feature flag to swap the sound backend from Miles/MSS to OpenAL (see SOUND_BACKEND above).
if (KISAK_OPENAL)
    target_compile_definitions(${PROJECT_NAME} PUBLIC KISAK_OPENAL)

    # Generate the dr_wav/dr_mp3 single-header implementations in exactly this one TU (see
    # comment in snd_driver_load_obj.cpp). Must stay scoped to this file only, not target-wide,
    # since dr_wav.h/dr_mp3.h are also included (declarations only) elsewhere in the sound module.
    set_source_files_properties(${SRC_DIR}/sound/snd_driver_load_obj.cpp PROPERTIES
        COMPILE_DEFINITIONS "DR_WAV_IMPLEMENTATION;DR_MP3_IMPLEMENTATION"
    )
endif()

# We need all of the pre/post-build commands
include(${SCRIPTS_DIR}/pre_build.cmake)
include(${SCRIPTS_DIR}/post_build.cmake)

if (USE_ASAN)
    target_compile_options(${PROJECT_NAME} PRIVATE /fsanitize=address)
    target_link_options(${PROJECT_NAME} PRIVATE /fsanitize=address)
else()
# Tracy
    include(${SCRIPTS_DIR}/extern/tracy.cmake)
endif()

# OpenAL (sound backend, only needed when KISAK_OPENAL is enabled)
if (KISAK_OPENAL)
    include(${SCRIPTS_DIR}/extern/openal.cmake)
endif()
