# Terra Nova: Freefall -- standalone build of the decompiled Terra Nova: Strike Force Centauri.
#
# 32-bit only for now: the decompiled C keeps the original's struct layouts, which assume 32-bit
# pointers.  Needs a GNU-compatible C compiler (MinGW-w64 GCC or Clang) and Python 3.
#
#   Windows (MSYS2 "MINGW32" shell):  cmake -B build -G Ninja && cmake --build build
#   Cross-compiling from Linux:       cmake -B build -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-i686.cmake
#   Linux 32-bit (for testing):       cmake -B build -DCMAKE_TOOLCHAIN_FILE=cmake/linux-i386.cmake
cmake_minimum_required(VERSION 3.16)
project(TerraNovaFreefall VERSION 1.1.0 LANGUAGES C ASM)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "Terra Nova: Freefall builds as a 32-bit program for now "
                      "(use a 32-bit compiler, e.g. MSYS2's MINGW32 shell or cmake/mingw-w64-i686.cmake).")
endif()
if(MSVC)
  message(FATAL_ERROR "The MSVC compiler can't build this code yet (it uses GNU C extensions and GNU "
                      "assembler syntax). Use MinGW-w64 (MSYS2) or Clang.")
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)

option(FREEFALL_WARNINGS "Show compiler warnings of the decompiled code" OFF)
option(FREEFALL_SYSTEM_SDL "Use an installed SDL3 (find_package) instead of building it from source" OFF)
if(WIN32)
  set(rife_default ON)
else()
  set(rife_default OFF)
endif()
option(FREEFALL_RIFE "Build tnfree-rife.dll, the optional video smoothing helper (C++, Vulkan; rife/)" ${rife_default})

# ---- SDL3 (window, input, sound, timers).  By default its source is downloaded and built as a
# static library, so tnfree.exe stays a single file.  For an offline build, point
# FETCHCONTENT_SOURCE_DIR_SDL3 at an unpacked SDL3 source folder.
if(FREEFALL_SYSTEM_SDL)
  find_package(SDL3 REQUIRED CONFIG)
  set(FREEFALL_SDL_TARGET SDL3::SDL3)
else()
  include(FetchContent)
  set(SDL_SHARED OFF CACHE BOOL "" FORCE)
  set(SDL_STATIC ON CACHE BOOL "" FORCE)
  set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
  set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(SDL_TESTS OFF CACHE BOOL "" FORCE)
  set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(SDL3
    URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.18/SDL3-3.4.18.tar.gz
    URL_HASH SHA256=9c75cf16330322c217dedd2e0609f1124f1b54b8633e763467b4684d0f4334a3)
  FetchContent_MakeAvailable(SDL3)
  set(FREEFALL_SDL_TARGET SDL3::SDL3-static)
endif()
# ---- FluidSynth 2.6.1 (LGPL-2.1), the SoundFont music (port/audio/sfsynth.c): downloaded and built as a
# static library without its audio drivers, threads or other libraries.  For an offline build,
# point FETCHCONTENT_SOURCE_DIR_FLUIDSYNTH at its source folder (with the gcem submodule).
option(FREEFALL_FLUIDSYNTH "Build the SoundFont music (FluidSynth, C++)" ON)
if(FREEFALL_FLUIDSYNTH)
  enable_language(CXX)
  include(FetchContent)
  set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
  set(osal embedded CACHE STRING "" FORCE)
  foreach(opt alsa aufile dbus ipv6 jack ladspa libsndfile midishare network oss dsound wasapi waveout
          winmidi sdl3 pulseaudio pipewire readline threads openmp signalsmith systemd unicode opensles
          oboe coreaudio coremidi framework portaudio dart kai)
    set(enable-${opt} OFF CACHE BOOL "" FORCE)
  endforeach()
  set(enable-native-dls ON CACHE BOOL "" FORCE)     # Windows' gm.dls; needs C++17
  set(enable-floats ON CACHE BOOL "" FORCE)
  FetchContent_Declare(fluidsynth
    GIT_REPOSITORY https://github.com/FluidSynth/fluidsynth.git
    GIT_TAG 71e85b2ca6bf48641ba7e2261d8f2640ae473773       # v2.6.1
    GIT_SUBMODULES gcem)
  FetchContent_GetProperties(fluidsynth)
  if(NOT fluidsynth_POPULATED)
    if(POLICY CMP0169)
      cmake_policy(SET CMP0169 OLD)     # FetchContent_Populate: only its library, not its programs
    endif()
    FetchContent_Populate(fluidsynth)
    add_subdirectory(${fluidsynth_SOURCE_DIR} ${fluidsynth_BINARY_DIR} EXCLUDE_FROM_ALL)
    if(MINGW)
      # Freefall links FluidSynth statically. Its DLL version resource is
      # unused and windres splits its include paths in folders with spaces.
      get_target_property(fluid_sources libfluidsynth-OBJ SOURCES)
      list(FILTER fluid_sources EXCLUDE REGEX "VersionInfoLib[.]rc$")
      set_property(TARGET libfluidsynth-OBJ PROPERTY SOURCES "${fluid_sources}")
    endif()
  endif()
endif()
set(FREEFALL_GAME_DIR "" CACHE PATH "The game's TNOVA folder (with __FF.EXE), for 'ctest'")

# ---- generated glue: the original's data layout, function map, stubs (tools/gen_port.py)
if(WIN32)
  set(SYM_PREFIX --prefix _)       # 32-bit Windows puts '_' in front of C symbols
else()
  set(SYM_PREFIX)
endif()
file(GLOB SYMBOL_CSVS CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/symbols/*.csv ${CMAKE_SOURCE_DIR}/port/symbols-port.csv)
file(GLOB_RECURSE PORT_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/port/*.c)
set(GEN ${CMAKE_BINARY_DIR}/gen)
add_custom_command(
  OUTPUT ${GEN}/tn_image.S ${GEN}/tn_funcmap.c ${GEN}/tn_stubs.c
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/gen_port.py ${GEN} ${SYM_PREFIX}
          --port-dir ${CMAKE_SOURCE_DIR}/port
  DEPENDS ${CMAKE_SOURCE_DIR}/tools/gen_port.py ${SYMBOL_CSVS} ${PORT_SOURCES}
  COMMENT "Generating the original data layout and function map")

# ---- the decompiled game (shared with the verification harness in verify/)
file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/src/*.c)

# ---- version: FREEFALL_RELEASE_LABEL ("pre-release", "test build", empty for a release) and the git commit
set(FREEFALL_RELEASE_LABEL "Multiplayer Preview 1" CACHE STRING "Text after the version number (empty for a release)")
set(FREEFALL_COMMIT "$ENV{GITHUB_SHA}")
if(NOT FREEFALL_COMMIT)
  execute_process(COMMAND git rev-parse HEAD WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                  OUTPUT_VARIABLE FREEFALL_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
endif()
if(FREEFALL_COMMIT)
  string(SUBSTRING "${FREEFALL_COMMIT}" 0 7 FREEFALL_COMMIT)
else()
  set(FREEFALL_COMMIT "unknown")
endif()
string(STRIP "${PROJECT_VERSION} ${FREEFALL_RELEASE_LABEL}" FREEFALL_VERSION_FULL)
if(FREEFALL_RELEASE_LABEL)
  set(FREEFALL_RC_FLAGS "VS_FF_PRERELEASE")
else()
  set(FREEFALL_RC_FLAGS "0x0L")
endif()
configure_file(port/res/version.h.in ${GEN}/version.h @ONLY)

# ---- the help screen's fonts (port/ui/help.c), built into tnfree
set(FONT_DIR ${CMAKE_SOURCE_DIR}/third_party/liberation-fonts)
add_custom_command(
  OUTPUT ${GEN}/fonts.c
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/embed.py ${GEN}/fonts.c
          port_font_sans=${FONT_DIR}/LiberationSans-Regular.ttf
          port_font_sans_bold=${FONT_DIR}/LiberationSans-Bold.ttf
  DEPENDS ${CMAKE_SOURCE_DIR}/tools/embed.py ${FONT_DIR}/LiberationSans-Regular.ttf
          ${FONT_DIR}/LiberationSans-Bold.ttf
  COMMENT "Embedding the help screen's fonts")

# ---- the Freefall logo line (the help screen), the logo without its star line (the options
# screen and the first-start question) and the wide main menu's sides (owner's art, made by
# tools/menu-wide.py), built into tnfree (port/ui/options.c, port/ui/help.c, port/ui/menuwide.c)
add_custom_command(
  OUTPUT ${GEN}/logo.c
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/embed.py ${GEN}/logo.c
          port_logo_line=${CMAKE_SOURCE_DIR}/port/res/logo-line.png
          port_logo_nostar=${CMAKE_SOURCE_DIR}/port/res/logo-nostar.png
          port_menu_wide=${CMAKE_SOURCE_DIR}/port/res/menu-wide.png
  DEPENDS ${CMAKE_SOURCE_DIR}/tools/embed.py ${CMAKE_SOURCE_DIR}/port/res/logo-line.png
          ${CMAKE_SOURCE_DIR}/port/res/logo-nostar.png ${CMAKE_SOURCE_DIR}/port/res/menu-wide.png
  COMMENT "Embedding the Freefall logo and the wide main menu")

# ---- the options screen's preview pictures (owner's stills of the game, dist/Previews), built
# into tnfree (port/ui/options.c; a Previews folder next to tnfree.exe goes over them)
file(GLOB PREVIEW_PICS CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/dist/Previews/*.jpg
     ${CMAKE_SOURCE_DIR}/dist/Previews/*.png)
add_custom_command(
  OUTPUT ${GEN}/previews.S ${GEN}/previews.c
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/embed_previews.py ${GEN} ${SYM_PREFIX}
          ${PREVIEW_PICS}
  DEPENDS ${CMAKE_SOURCE_DIR}/tools/embed_previews.py ${PREVIEW_PICS}
  COMMENT "Embedding the options screen's preview pictures")

set(CAR_ART ${CMAKE_SOURCE_DIR}/port/res/diegocar)
add_custom_command(
  OUTPUT ${GEN}/diegocar_art.c
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/embed.py ${GEN}/diegocar_art.c
          diego0=${CAR_ART}/0145.png diego1=${CAR_ART}/0146.png
          diego2=${CAR_ART}/0147.png diego3=${CAR_ART}/0148.png
  DEPENDS ${CMAKE_SOURCE_DIR}/tools/embed.py ${CAR_ART}/0145.png ${CAR_ART}/0146.png
          ${CAR_ART}/0147.png ${CAR_ART}/0148.png
  VERBATIM)

add_executable(freefall ${GAME_SOURCES} ${PORT_SOURCES} ${GEN}/diegocar_art.c
               third_party/nuked-opl3/opl3.c
               ${GEN}/tn_image.S ${GEN}/tn_funcmap.c ${GEN}/tn_stubs.c ${GEN}/fonts.c ${GEN}/logo.c
               ${GEN}/previews.S ${GEN}/previews.c)
target_include_directories(freefall PRIVATE include port/include third_party ${GEN})
if(WIN32)
  enable_language(RC)
  # windres can split absolute -I paths at spaces when it invokes GCC.
  # tnfree.rc needs only the generated version and the adjacent manifest.
  if(MINGW AND CMAKE_RC_COMPILER MATCHES "windres" AND CMAKE_HOST_WIN32)
    file(RELATIVE_PATH rc_dir "${CMAKE_BINARY_DIR}" "${CMAKE_SOURCE_DIR}/port/res")
    if(NOT rc_dir MATCHES " " AND NOT IS_ABSOLUTE "${rc_dir}")
      string(REPLACE "<INCLUDES>" "-Igen -I${rc_dir}" CMAKE_RC_COMPILE_OBJECT "${CMAKE_RC_COMPILE_OBJECT}")
      # windres also passes the source through the system code page.
      string(REPLACE "<SOURCE>" "${rc_dir}/tnfree.rc" CMAKE_RC_COMPILE_OBJECT "${CMAKE_RC_COMPILE_OBJECT}")
    endif()
  endif()
  target_sources(freefall PRIVATE port/res/tnfree.rc)
  # windres may omit generated headers from its depfile. Keep Explorer's
  # version, commit and prerelease flag in sync with the game on rebuilds.
  set_source_files_properties(port/res/tnfree.rc PROPERTIES
    OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/port/res/tnfree.manifest;${GEN}/version.h")
endif()
# Replay state and the original input tape, losslessly compressed. Only
# the static codec is used. No programs, assembly or worker threads.
include(FetchContent)
FetchContent_Declare(zstd
  URL https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz
  URL_HASH SHA256=eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3)
FetchContent_GetProperties(zstd)
if(NOT zstd_POPULATED)
  if(POLICY CMP0169)
    cmake_policy(SET CMP0169 OLD)
  endif()
  FetchContent_Populate(zstd)
endif()
file(GLOB ZSTD_SOURCES ${zstd_SOURCE_DIR}/lib/common/*.c
     ${zstd_SOURCE_DIR}/lib/compress/*.c ${zstd_SOURCE_DIR}/lib/decompress/*.c)
add_library(replay_zstd STATIC ${ZSTD_SOURCES})
target_compile_definitions(replay_zstd PRIVATE ZSTD_LEGACY_SUPPORT=0 ZSTD_DISABLE_ASM)
target_include_directories(replay_zstd PUBLIC ${zstd_SOURCE_DIR}/lib)
target_link_libraries(freefall PRIVATE ${FREEFALL_SDL_TARGET} replay_zstd)
if(FREEFALL_FLUIDSYNTH)
  target_link_libraries(freefall PRIVATE libfluidsynth)
  target_compile_definitions(freefall PRIVATE FREEFALL_FLUIDSYNTH FLUIDSYNTH_NOT_A_DLL)
  set_property(TARGET freefall PROPERTY LINKER_LANGUAGE CXX)
endif()
if(NOT WIN32)
  # frame comparison runs poison the heap like the emulator does (port/test/lockstep.c)
  target_link_options(freefall PRIVATE -Wl,--wrap=malloc -Wl,--wrap=realloc -Wl,--wrap=free)
endif()
# the decompiled C's file and exit calls go to the port (port/include/port_libc.h)
set_source_files_properties(${GAME_SOURCES} PROPERTIES
  COMPILE_OPTIONS "-include;${CMAKE_SOURCE_DIR}/port/include/port_libc.h")
# TN_LINK_ORIGINAL_DATA: globals live at their original offsets (inside tn_image.S)
target_compile_definitions(freefall PRIVATE TN_LINK_ORIGINAL_DATA)
set_property(TARGET freefall PROPERTY OUTPUT_NAME tnfree)   # tnfree.exe
set_property(TARGET freefall PROPERTY C_STANDARD 11)
set_property(TARGET freefall PROPERTY C_EXTENSIONS ON)
# Watcom C semantics the decompiled code relies on: signed char, wrapping integer overflow,
# type-punned pointers.
target_compile_options(freefall PRIVATE
  $<$<COMPILE_LANGUAGE:C>:-fsigned-char -fwrapv -fno-strict-aliasing>)
if(FREEFALL_WARNINGS)
  target_compile_options(freefall PRIVATE $<$<COMPILE_LANGUAGE:C>:-Wall>)
else()
  target_compile_options(freefall PRIVATE $<$<COMPILE_LANGUAGE:C>:-w>)
endif()
if(WIN32)
  # one self-contained .exe (no MinGW runtime DLLs to ship); a window program, but the log
  # still goes to tnfree.log
  target_link_options(freefall PRIVATE -static -mwindows)
  # always loaded at 0x400000, above the original program's code (0x244000-0x354940): the
  # 3D library's register calls name routines by their original address (port/core/regcall.c),
  # and Windows' random placement put our routines there too (P40)
  target_link_options(freefall PRIVATE -Wl,--image-base=0x400000,--disable-dynamicbase,--disable-reloc-section)
  target_link_libraries(freefall PRIVATE winmm ws2_32)
endif()

# A separate Windows executable, never linked into the 32-bit game.
option(FREEFALL_BUNDLE_FFMPEG "Bundle the 64-bit Windows FFmpeg for MP4 clips" ${WIN32})
if(WIN32 AND FREEFALL_BUNDLE_FFMPEG)
  set(FFMPEG_FILES ${CMAKE_BINARY_DIR}/FFmpeg/ffmpeg.exe
                   ${CMAKE_BINARY_DIR}/FFmpeg/LICENSE ${CMAKE_BINARY_DIR}/FFmpeg/README.txt)
  add_custom_command(OUTPUT ${FFMPEG_FILES}
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/bundle_ffmpeg.py ${CMAKE_BINARY_DIR}
    DEPENDS ${CMAKE_SOURCE_DIR}/tools/bundle_ffmpeg.py
    VERBATIM COMMENT "Preparing the FFmpeg video encoder")
  add_custom_target(clip_encoder DEPENDS ${FFMPEG_FILES})
  add_dependencies(freefall clip_encoder)
endif()

if(FREEFALL_RIFE)
  add_subdirectory(rife)
endif()

# ---- smoke test: loads the original data from the player's game folder
enable_testing()
option(FREEFALL_REPLAY_TESTS "Build replay, key binding and encoder tests" OFF)
if(FREEFALL_REPLAY_TESTS)
  add_executable(pvp_test verify/pvp_test.c)
  target_include_directories(pvp_test PRIVATE port/include)
  set_property(TARGET pvp_test PROPERTY C_STANDARD 11)
  target_link_libraries(pvp_test PRIVATE ${FREEFALL_SDL_TARGET})
  if(WIN32)
    target_link_libraries(pvp_test PRIVATE ws2_32)
    target_link_options(pvp_test PRIVATE -static)
  endif()
  add_test(NAME pvp-network COMMAND pvp_test)
  add_executable(diegocar_test verify/diegocar_test.c port/mods/diegocar.c)
  target_include_directories(diegocar_test PRIVATE port/include)
  set_property(TARGET diegocar_test PROPERTY C_STANDARD 11)
  if(NOT WIN32)
    target_link_libraries(diegocar_test PRIVATE m)
  endif()
  add_test(NAME diegocar-physics COMMAND diegocar_test)
  add_executable(terrain_mesh_test verify/terrain_mesh_test.c)
  target_include_directories(terrain_mesh_test PRIVATE port/video)
  set_property(TARGET terrain_mesh_test PROPERTY C_STANDARD 11)
  add_test(NAME terrain-mesh COMMAND terrain_mesh_test)
  add_executable(render_capture_test verify/render_capture_test.c)
  target_include_directories(render_capture_test PRIVATE include port/include)
  target_link_libraries(render_capture_test PRIVATE ${FREEFALL_SDL_TARGET})
  set_property(TARGET render_capture_test PROPERTY C_STANDARD 11)
  if(WIN32)
    target_link_options(render_capture_test PRIVATE -static)
  elseif(UNIX)
    target_link_libraries(render_capture_test PRIVATE m)
  endif()
  add_test(NAME render-capture COMMAND render_capture_test)
  add_executable(replay_test verify/replay_test.c port/core/replays.c)
  target_include_directories(replay_test PRIVATE include port/include)
  target_link_libraries(replay_test PRIVATE ${FREEFALL_SDL_TARGET} replay_zstd)
  set_property(TARGET replay_test PROPERTY C_STANDARD 11)
  if(WIN32)
    target_link_options(replay_test PRIVATE -static)
  endif()
  add_test(NAME replay-roundtrip COMMAND replay_test)
  add_executable(pba_pose_test verify/pba_pose_test.c port/mods/pba_pose.c)
  target_include_directories(pba_pose_test PRIVATE include port/include)
  set_property(TARGET pba_pose_test PROPERTY C_STANDARD 11)
  if(WIN32)
    target_link_options(pba_pose_test PRIVATE -static)
  elseif(UNIX)
    target_link_libraries(pba_pose_test PRIVATE m)
  endif()
  add_test(NAME pba-pose COMMAND pba_pose_test)
  add_executable(mod_midi_test verify/mod_midi_test.c port/audio/mod_midi.c)
  target_include_directories(mod_midi_test PRIVATE port/include)
  set_property(TARGET mod_midi_test PROPERTY C_STANDARD 11)
  add_test(NAME mod-midi COMMAND mod_midi_test)
  add_executable(arsenal_test verify/arsenal_test.c port/mods/arsenal.c)
  target_include_directories(arsenal_test PRIVATE include port/include)
  set_property(TARGET arsenal_test PROPERTY C_STANDARD 11)
  if(WIN32)
    target_link_options(arsenal_test PRIVATE -static)
  elseif(UNIX)
    target_link_libraries(arsenal_test PRIVATE m)
  endif()
  add_test(NAME arsenal COMMAND arsenal_test)
  add_executable(replay_keys_test verify/replay_keys_test.c port/ui/keys.c)
  target_include_directories(replay_keys_test PRIVATE include port/include)
  target_link_libraries(replay_keys_test PRIVATE ${FREEFALL_SDL_TARGET})
  set_property(TARGET replay_keys_test PROPERTY C_STANDARD 11)
  if(WIN32)
    target_link_options(replay_keys_test PRIVATE -static)
  endif()
  add_test(NAME replay-keybindings COMMAND replay_keys_test)
  add_executable(replay_encoder_test verify/replay_encoder_test.c port/video/replay_encoder.c)
  target_include_directories(replay_encoder_test PRIVATE port/include)
  target_link_libraries(replay_encoder_test PRIVATE ${FREEFALL_SDL_TARGET})
  set_property(TARGET replay_encoder_test PROPERTY C_STANDARD 11)
  if(WIN32)
    target_link_options(replay_encoder_test PRIVATE -static)
  endif()
  add_test(NAME replay-encoders COMMAND replay_encoder_test)
  if(FREEFALL_GAME_DIR AND EXISTS "${FREEFALL_GAME_DIR}/SOUND/FF.OPL")
    add_executable(fm_test verify/fm_test.c port/audio/fmsynth.c third_party/nuked-opl3/opl3.c)
    target_include_directories(fm_test PRIVATE port/include)
    set_property(TARGET fm_test PROPERTY C_STANDARD 11)
    if(WIN32)
      target_link_options(fm_test PRIVATE -static)
    else()
      target_link_libraries(fm_test PRIVATE m)
    endif()
    add_test(NAME opl3-playback COMMAND fm_test "${FREEFALL_GAME_DIR}/SOUND/FF.OPL")
  endif()
endif()
if(FREEFALL_GAME_DIR)
  add_test(NAME load-original-data COMMAND freefall --check --game ${FREEFALL_GAME_DIR})
endif()
