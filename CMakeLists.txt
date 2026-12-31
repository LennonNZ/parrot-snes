# SNES: A plugin for the Parrot Cart, the ColecoVision SD cartridge.
#
#   cmake -B build -G Ninja -DPICO_SDK_PATH=$HOME/pico-sdk
#   ninja -C build                     -> build/SNES.CVP
#
# and copy the .CVP into the card's /PLUGINS folder (docs/getting-started.md).
# Made by tools/new-plugin.py.
cmake_minimum_required(VERSION 3.13)
include(cmake/parrotcart.cmake)
project(snes C CXX ASM)
parrotcart_init()

# The same source makes the same file, whenever and wherever it's built (your
# Mac today, GitHub's release build tomorrow): __DATE__ and __TIME__ come from
# SOURCE_DATE_EPOCH, fixed here (2026-12-31).
set(BUILD_EPOCH 1798675200)
set(CMAKE_C_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=${BUILD_EPOCH})
set(CMAKE_CXX_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=${BUILD_EPOCH})

# Custom kernel: gbkernel + SGM AY + sample stream + F18A/SGM probes
# (src/kernel.asm from parrot-youtube/YARG lineage, assembled to
# src/sneskernel.h; regenerate with sjasmplus + tools/bin2c.py).
# CLOCK 200 + XIP: a real SNES core will not fit SRAM beside the frame
# tables, so code runs from flash (cvxip_fast() first in main) and hot
# functions are pinned to .time_critical.* SRAM sections.
file(GLOB LAKESNES_SRC src/vendor/lakesnes/*.c)
# Hot core files run from SRAM (.time_critical via objcopy rename,
# parrot-youtube v0.5.0 trick); rest stays XIP. Heap structs
# (WRAM/VRAM/APU RAM ~256 KB) leave ~80 KB, so only these four.
set(LAKESNES_HOT src/vendor/lakesnes/cpu.c src/vendor/lakesnes/spc.c
                 src/vendor/lakesnes/ppu.c src/vendor/lakesnes/dsp.c
                 src/vendor/lakesnes/snes.c src/vendor/lakesnes/apu.c
                 src/vendor/lakesnes/dma.c src/vendor/lakesnes/cart.c
                 src/vendor/lakesnes/input.c)
foreach(f ${LAKESNES_HOT})
  list(REMOVE_ITEM LAKESNES_SRC ${CMAKE_CURRENT_SOURCE_DIR}/${f})
endforeach()
add_library(lakesnes_hot OBJECT ${LAKESNES_HOT})
target_include_directories(lakesnes_hot PRIVATE src/vendor/lakesnes)
add_custom_target(lakesnes_ram
  COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/lakesnes-to-ram.py
          ${CMAKE_OBJCOPY} $<TARGET_OBJECTS:lakesnes_hot>
  COMMENT "LakeSnes hot core into SRAM (.time_critical)"
  COMMAND_EXPAND_LISTS VERBATIM)
add_dependencies(lakesnes_ram lakesnes_hot)
add_executable(snes src/main.c src/snescore_lakesnes.c src/snespic.c src/snesaudio.c ${LAKESNES_SRC} $<TARGET_OBJECTS:lakesnes_hot>)
add_dependencies(snes lakesnes_ram)
target_include_directories(snes PRIVATE src/vendor/lakesnes)
set_source_files_properties(src/main.c src/snescore_lakesnes.c src/snespic.c src/snesaudio.c ${LAKESNES_SRC} ${LAKESNES_HOT}
                            PROPERTIES COMPILE_OPTIONS "-O3;-fno-math-errno")
target_sources(snes PRIVATE ${PARROTCART_SDK}/sdk/swzip.c)
parrotcart_frames(snes BACK_TO_BACK)  # sample lists back to back (PCM audio);
                                  # no CONTROLLER2 (179 T would shift the stream;
                                  # player 2 is a second USB pad)
cvfont_use(snes)                  # 6x8 menu/overlay font (frame.h)

# The features (docs/features.md). Each one links its code, sets up the
# USB port with only what it needs, and puts its flag in the .CVP's USES:
#   PADS KEYBOARD MOUSE MIDI_IN   the USB port as a host, through a powered hub
#   MIDI_OUT                      the USB port as a MIDI device, on a computer
#   MIDI_TIMED                    with MIDI_IN or MIDI_OUT: MIDI sent on time
#   PSRAM                         the 8 MB PSRAM
#   CARD                          the card: files and saves (a plugin with
#                                 OPENS needs it to read its file)
# To add one later, add its word here and its code to src/main.c.
cvcart_features(snes PADS KEYBOARD CARD PSRAM)

# The plugin (docs/plugin-rules.md): the ID is yours for good; the version
# is the release's tag without its v.
cvcart_plugin(snes ID craigwhitmore.snes NAME "SNES" VERSION 0.2.5 CLOCK 200 XIP
              BY "Muse for Craig" ICON src/icon.txt FILE_ICON src/file_icon.txt
              README README.md FILE SNES.CVP HOME /SNES
              OPENS .sfc .smc .zip USES standalone)
set_property(TARGET snes APPEND PROPERTY LINK_DEPENDS
             ${CMAKE_CURRENT_SOURCE_DIR}/src/icon.txt ${CMAKE_CURRENT_SOURCE_DIR}/src/file_icon.txt ${CMAKE_CURRENT_SOURCE_DIR}/README.md)
