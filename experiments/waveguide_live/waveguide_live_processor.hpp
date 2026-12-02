/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#if !defined(Q_EXPERIMENTS_WAVEGUIDE_LIVE_PROCESSOR_HPP)
#define Q_EXPERIMENTS_WAVEGUIDE_LIVE_PROCESSOR_HPP

#include <q_plug/processor.hpp>
#include <q/fft/convolver.hpp>
#include <q/fx/lowpass.hpp>
#include <q/support/decibel.hpp>
#include "waveguide_strings.hpp"
#include "waveguide_live_controller.hpp"

#include <memory>

///////////////////////////////////////////////////////////////////////////////
// Loops the clip through six waveguide strings, as the offline player plays
// it, with the knobs read every block: the pick's (pluck, pulse, ring) from
// the next trigger on, the loss and the body at once. The body is the IR
// itself, convolved with the strings' sum (q::convolver, no latency), its
// level kept to the dry sum's by slow RMS followers and blended in by the
// Body knob. With the Bridge knob over 0 the strings meet at a bridge (a
// junction whose last port is a load), so a string drives the others in
// sympathy, and a clip's sympathetic swell is left to it.
///////////////////////////////////////////////////////////////////////////////
class waveguide_live_processor : public q_plug::processor
{
public:
                        waveguide_live_processor(
                           waveguide_live_controller& ctl);

   channel_config       channels() const override { return {0, 2}; }

   void                 activate() override;
   void                 process(
                           in_channels const& in
                         , out_channels const& out) override;

private:

   void                 load_clip(float sps);
   void                 load_body(float sps);
   void                 apply_knobs();
   float                next();

   waveguide_live_controller&  _ctl;
   std::vector<event>          _events;
   std::size_t                 _k = 0;
   std::size_t                 _t = 0;
   std::size_t                 _length = 0;
   excitation                  _exc;
   q::white_noise_gen          _noise;
   std::vector<string_voice>   _voices;
   std::array<int, num_strings>    _pending{};
   std::array<float, num_strings> _pending_velocity{};
   std::unique_ptr<q::convolver>   _body;
   float                       _dry = 1e-6f;
   float                       _wet = 1e-6f;
   float                       _a_rms = 0.0f;
   float                       _pluck = -1.0f;
   float                       _loss = -2.0f;
   q::one_pole_lowpass         _volume{1.0f};
   q::waveguide_junction       _bridge{2 * num_strings + 1};
   std::vector<float>          _waves_in, _waves_out;
   float                       _load = -1.0f;
};

#endif
