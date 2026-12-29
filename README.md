# ![Q-Logo](docs/modules/ROOT/images/q-logo-small.png) Audio DSP Library

[![Build](https://cycfi.github.io/q/status/build_badge.svg)](https://github.com/cycfi/q/actions/workflows/build.yml)

**Q is a C++20 library for audio DSP: pitch detection, pitch shifting, synthesis, filters, dynamics and MIDI 2.0.** Write your DSP once and run it on a desktop or on a microcontroller. Add QPlug, and it becomes a CLAP, VST3 and AudioUnit plugin with a GUI.

**[Documentation](https://cycfi.github.io/q/q/v1.7-dev/index.html)** · **[Tutorials](https://cycfi.github.io/q/q/v1.7-dev/tutorials.html)** · **[Release Notes](NEWS.md)** · **[Discord](https://discord.gg/4MymV4EaY5)**

[![Q Bender, a pitch bend plugin built with Q](docs/modules/ROOT/images/q-bender.jpg)](https://media.cycfi.com/q/bacf-pitch-shifter/q_bender_e_chord.mp4)

***Q Bender**, new in v1.6. Dive an octave on a full E chord, spring back, pull up an octave: [watch and listen](https://media.cycfi.com/q/bacf-pitch-shifter/q_bender_e_chord.mp4). Get the beta for [macOS](https://media.cycfi.com/q/q-bender/Q-Bender-1.0.0-beta-macOS.zip) or [Windows](https://media.cycfi.com/q/q-bender/Q-Bender-1.0.0-beta-Windows.zip), or read [the source](example/q_plug/bender).*

## New in v1.6

* **[Pitch shifting](https://cycfi.github.io/q/q/v1.7-dev/reference/pitch_shifting/bacf_pitch_shifter.html) for single notes and chords.** The BACF Pitch Shifter bends by a ratio that may change every sample. At rest, it adds no latency.
* **[Formant preservation](https://cycfi.github.io/q/q/v1.7-dev/reference/pitch_shifting/formant_preservation.html).** It learns your instrument's formants as you play, and keeps them in place as the pitch moves.
* **[Spectral tools](https://cycfi.github.io/q/q/v1.7-dev/reference/spectral.html).** Learn a sound's spectrum, give one sound the spectral envelope of another, and convolve with no latency.
* **[Faster FFTs](https://cycfi.github.io/q/q/v1.7-dev/reference/spectral/fft.html).** Float transforms run on PFFFT, about 4x faster than Q's own.
* **Two new plugin tutorials:** the [Sampler](https://cycfi.github.io/q/q/v1.7-dev/q_plug/tutorials/sampler.html) and the [Looper](https://cycfi.github.io/q/q/v1.7-dev/q_plug/tutorials/looper.html).

The [release notes](NEWS.md) have the rest, including what to change in code written for v1.5.

## A Taste of Q

An octaver. It plays the input together with the same sound an octave down, on chords too:

```c++
#include <q/support/literals.hpp>
#include <q/fx/bacf_pitch_shifter.hpp>
#include <q/fx/biquad.hpp>

namespace q = cycfi::q;
using namespace q::literals;

class octaver
{
public:

   octaver(float sps)
    : _shift{sps}
    , _lp{800_Hz, sps}
   {}

   float operator()(float s)
   {
      return 0.5f * (s + _lp(_shift(s, 0.5f)));
   }

private:

   q::bacf_pitch_shifter   _shift;
   q::lowpass              _lp;
};
```

This is how Q works: the building blocks are function objects, most of them taking a sample and returning one, and you compose them into bigger ones. Units are types, so `800_Hz` cannot be mistaken for `800_ms`.

## Built with Q

[![Dexter, an FM synthesizer built with QPlug](docs/modules/q_plug/images/q_plug/dexter-standalone.png)](https://cycfi.github.io/q/q/v1.7-dev/q_plug/tutorials/dexter.html)

*[Dexter](https://cycfi.github.io/q/q/v1.7-dev/q_plug/tutorials/dexter.html), a high-fidelity DX7 emulation that loads the original patches. Like Q Bender, it comes with Q, with full source code, and is built with [QPlug](https://cycfi.github.io/q/q/v1.7-dev/q_plug/index.html) and the Cycfi [Elements](https://github.com/cycfi/elements) GUI library.*

## Highlights

**Modern C++**

* [Type-Safe Units: 440_Hz, 10_ms, -6_dB](https://cycfi.github.io/q/q/v1.7-dev/reference/units.html#_overview)
* [C++20 Concepts and Composable Function Objects](https://cycfi.github.io/q/q/v1.7-dev/fundamentals.html#_function_objects)
* [Highly Reusable, Modular Building Blocks](https://cycfi.github.io/q/q/v1.7-dev/reference/q_lib.html#_contents)
* [Header-Only DSP Core, Third-Party Code Optional](https://cycfi.github.io/q/q/v1.7-dev/index.html#_dependencies)
* [MIT License](LICENSE)

**Desktop to Microcontroller**

* [macOS, Windows and Linux](https://cycfi.github.io/q/q/v1.7-dev/setup.html#_supported_platforms_and_compilers)
* [Microcontrollers with an FPU and a C++20 Compiler: Tested on STM32 with Arm GCC 12](https://cycfi.github.io/q/q/v1.7-dev/microcontrollers.html)

**MIDI 2.0**

* [Full MIDI 2.0: UMP, Per-Note Expression, MPE, MIDI-CI](https://cycfi.github.io/q/q/v1.7-dev/reference/midi.html#_overview)
* [MIDI 1.0 and 2.0 Translation, Both Ways](https://cycfi.github.io/q/q/v1.7-dev/reference/midi/translation.html#_overview)
* [Conformance Tests, Clause by Clause: UMP, MIDI-CI, MPE](https://cycfi.github.io/q/q/v1.7-dev/reference/midi/conformance.html#_against_the_specification_text)
* [Verified with the MIDI Association Workbench, Including Over USB on a Device Running Q Firmware](https://cycfi.github.io/q/q/v1.7-dev/reference/midi/conformance.html#_over_usb)

**Signal Processing**

* [BACF Pitch Detection: Sub-Cent Accuracy](https://cycfi.github.io/q/q/v1.7-dev/reference/pitch.html#_overview)
* [BACF Pitch Shifting with Formant Preservation](https://cycfi.github.io/q/q/v1.7-dev/reference/pitch_shifting.html#_overview)
* [Signal Conditioning for Real Instruments](https://cycfi.github.io/q/q/v1.7-dev/reference/misc/signal_conditioner.html#_overview)
* [Biquad Filters](https://cycfi.github.io/q/q/v1.7-dev/reference/biquad.html#_overview)
* [Resonant Filters: State Variable, Moog and OTA Ladders](https://cycfi.github.io/q/q/v1.7-dev/reference/resonant.html#_overview)
* [Virtual Analog Synthesis](https://cycfi.github.io/q/q/v1.7-dev/reference/synth/va.html#_overview)
* [FM Synthesis: High-Fidelity DX7 Emulation](https://cycfi.github.io/q/q/v1.7-dev/reference/synth/fm.html#_a_clean_room_dx7)
* [Granular Synthesis](https://cycfi.github.io/q/q/v1.7-dev/reference/synth/grain.html#_overview)
* [Spectral Tools: FFT, Spectral Learner, LPC, EQ Matching, Convolution](https://cycfi.github.io/q/q/v1.7-dev/reference/spectral.html#_overview)
* [Delay Lines and Fractional Ring Buffers with Interpolation](https://cycfi.github.io/q/q/v1.7-dev/reference/misc/delay.html#_overview)
* [Envelope Followers: Peak, RMS, True RMS](https://cycfi.github.io/q/q/v1.7-dev/reference/envelope.html)
* [Dynamics: Compressor, Expander, AGC](https://cycfi.github.io/q/q/v1.7-dev/reference/dynamic.html#_overview)
* [Generators: Envelopes, LFOs, Windows, Noise](https://cycfi.github.io/q/q/v1.7-dev/reference/synth.html#_generator)
* [Fast Math: Exp, Log, Pow and Decibel Approximations](https://cycfi.github.io/q/q/v1.7-dev/reference/support/fast_math.html#_overview)

**Plugins and I/O**

* [CLAP-First Plugins, Wrapped by clap-wrapper for VST3, AudioUnit and Standalone](https://cycfi.github.io/q/q/v1.7-dev/q_plug/architecture.html#_one_implementation_three_formats)
* [GUI with the Modern Elements C++ GUI Library](https://cycfi.github.io/q/q/v1.7-dev/q_plug/reference/presenter.html#_overview)
* [Parameters, Presets, Saved State and HiDPI Zoom, Built In](https://cycfi.github.io/q/q/v1.7-dev/q_plug/reference/controller.html#_overview)
* [Cross-Platform Audio and MIDI I/O, With Audio and MIDI Files](https://cycfi.github.io/q/q/v1.7-dev/reference/q_io.html#_overview)

**Learning**

* [21 Step-by-Step Tutorials: From a Sine Wave to a DX7 Synth](https://cycfi.github.io/q/q/v1.7-dev/tutorials.html#_overview)

## Getting Started

You need a C++20 compiler and CMake. Clone Q, build an example, and hear a sine wave:

```
git clone --recurse-submodules https://github.com/cycfi/q.git
cd q
cmake -B build
cmake --build build --target example_sin_osc
./build/example/sin_osc/example_sin_osc
```

[Setup and Installation](https://cycfi.github.io/q/q/v1.7-dev/installation.html) covers each platform and [QPlug](https://cycfi.github.io/q/q/v1.7-dev/q_plug/setup.html). The [tutorials](https://cycfi.github.io/q/q/v1.7-dev/tutorials.html) take it from there.

## Layers

Q comes in three layers. The core stands on its own; the other two are optional and each builds on it.

<p align="center">
<img src="docs/modules/ROOT/images/q-layers.svg" width="680">
</p>

**Q, the core (`q_lib`):** The DSP library proper: filters, envelopes and dynamics, oscillators and synthesis, pitch detection, MIDI 1.0 and 2.0, and the support facilities they share. It is header-only and needs only the C++ standard library and the header-only Cycfi infra, so it runs on small microcontrollers as readily as on a desktop. Its float FFTs run on [PFFFT](https://github.com/marton78/pffft), also header-only as Q uses it, unless `Q_USE_PFFFT` is off. See the [Q Reference](https://cycfi.github.io/q/q/v1.7-dev/reference/q_lib.html).

**QIO (`q_io`):** Audio and MIDI input and output for a desktop application: devices, streams and audio files, built on RtAudio and libremidi. The tests and examples use it; an application with its own I/O, a plugin for one, does without it. See the [QIO Reference](https://cycfi.github.io/q/q/v1.7-dev/reference/q_io.html).

**QPlug (`q_plug`):** A framework for building audio plugins: write the DSP, the parameters and an Elements GUI as three plain classes, and get CLAP, VST3 and AudioUnit plugins and a standalone app. It is off by default. See the [QPlug Reference](https://cycfi.github.io/q/q/v1.7-dev/q_plug/index.html).

## Status

`master` is always the latest stable release, currently v1.6. The next one, v1.7, is developed on `develop`. Q is tested on every platform and drawing backend:

[![Build, by platform and backend](https://cycfi.github.io/q/status/build.svg)](https://github.com/cycfi/q/actions)

## <a name="jdeguzman"></a>The Author

<img align="right" src="https://github.com/cycfi/elements/blob/assets/images/joel.jpg?raw=true" width="200">

Joel got into electronics and programming in the 80s because almost
everything in music, his first love, is becoming electronic and digital.
Since then, he builds his own guitars, effect boxes and synths. He enjoys
playing distortion-laden rock guitar, composes and produces his own music in
his home studio.

Joel de Guzman is the principal architect and engineer at [Cycfi
Research][1]. He is a software engineer specializing in advanced C++ and an
advocate of Open Source. He has authored a number of highly successful Open
Source projects such as [Boost.Spirit][3], [Boost.Phoenix][4] and
[Boost.Fusion][5]. These libraries are all part of the [Boost Libraries][6],
a well respected, peer-reviewed, Open Source, collaborative development
effort.

[1]: https://www.cycfi.com/
[2]: https://ciere.com/
[3]: http://tinyurl.com/ydhotlaf
[4]: http://tinyurl.com/y6vkeo5t
[5]: http://tinyurl.com/ybn5oq9v
[6]: http://tinyurl.com/jubgged

## Discord

Join the [Discord channel](https://discord.gg/4MymV4EaY5) to discuss Q and chat with the developer.

*Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.*
*Distributed under the [MIT License](https://opensource.org/licenses/MIT)*
