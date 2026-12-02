###############################################################################
#  Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.
#
#  Distributed under the MIT License (https://opensource.org/licenses/MIT)
###############################################################################

# The waveguide strings as a QPlug instrument: it loops an Ascend-format
# clip and plays it, with the strings' knobs live. The clip, the tuning and
# the body IR are set here, or by the environment when it starts
# (WAVEGUIDE_LIVE_CLIP, WAVEGUIDE_LIVE_TUNING, WAVEGUIDE_LIVE_BODY).
set(WAVEGUIDE_LIVE_CLIP "" CACHE FILEPATH "the clip waveguide_live loops")
set(WAVEGUIDE_LIVE_TUNING "67,64,57,50,43,36" CACHE STRING
   "each channel's open string, MIDI notes, channel 0 first")
set(WAVEGUIDE_LIVE_BODY "" CACHE FILEPATH "a mono body IR, at the host's rate")

q_plug_settings()

add_library(waveguide_live STATIC
   waveguide_live.cpp
   waveguide_live_controller.cpp
   waveguide_live_controller.hpp
   waveguide_live_processor.cpp
   waveguide_live_processor.hpp
   waveguide_live_presenter.cpp
   waveguide_live_presenter.hpp
)
target_include_directories(waveguide_live PRIVATE
   ${CMAKE_CURRENT_SOURCE_DIR}/../waveguide_midi_2)
target_compile_definitions(waveguide_live PRIVATE
   WAVEGUIDE_LIVE_CLIP="${WAVEGUIDE_LIVE_CLIP}"
   WAVEGUIDE_LIVE_TUNING="${WAVEGUIDE_LIVE_TUNING}"
   WAVEGUIDE_LIVE_BODY="${WAVEGUIDE_LIVE_BODY}")
# As in Q's QPlug examples: q_plug PRIVATE, clap PUBLIC. libqio reads the
# body IR.
target_link_libraries(waveguide_live PRIVATE q_plug libqio PUBLIC clap)
q_plug_add_host(waveguide_live QPlugWaveguideLive)

make_clapfirst_plugins(
   TARGET_NAME experiment-waveguide-live
   IMPL_TARGET waveguide_live

   OUTPUT_NAME "Waveguide Live"

   ENTRY_SOURCE "${Q_PLUG_ROOT}/src/clap/q_plug_entry.cpp"

   BUNDLE_IDENTIFIER "com.qplug.waveguide_live"
   BUNDLE_VERSION   "${q_plug_VERSION}"

   COPY_AFTER_BUILD FALSE
   WINDOWS_FOLDER_VST3 TRUE

   PLUGIN_FORMATS ${Q_PLUG_PLUGIN_FORMATS}

   STANDALONE_CONFIGURATIONS
      standalone "Waveguide Live" "com.qplug.waveguide_live"

   ASSET_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/products"

   AUV2_MANUFACTURER_NAME "QPlug"
   AUV2_MANUFACTURER_CODE "QPlg"
   AUV2_SUBTYPE_CODE      "QWgL"
   AUV2_INSTRUMENT_TYPE   "aumu"
)

q_plug_separate_import_libs(experiment-waveguide-live)
q_plug_fix_auv2_plist(experiment-waveguide-live)
q_plug_add_resources(experiment-waveguide-live)
