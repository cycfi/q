###############################################################################
#  Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.
#
#  Distributed under the MIT License (https://opensource.org/licenses/MIT)
###############################################################################

# Waveguide strings played from an Ascend-format MIDI 2.0 clip, written as
# a stereo A/B against the take's recording.
add_executable(experiment_waveguide_midi_2 waveguide_midi_2.cpp)
target_link_libraries(experiment_waveguide_midi_2 libq libqio cycfi::infra)
