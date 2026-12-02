/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#include "waveguide_live_processor.hpp"
#include <q_io/audio_file.hpp>
#include <q_io/midi_clip_file.hpp>

#include <cstdlib>
#include <string>

using ctl_t = waveguide_live_controller;

namespace
{
   constexpr float tail_s = 1.5f;      // after the clip's last event
   constexpr float rms_s = 2.0f;       // the body's level followers

   std::string setting(char const* env, char const* fallback)
   {
      auto const v = std::getenv(env);
      return v && *v? v : fallback;
   }
}

waveguide_live_processor::waveguide_live_processor(
   waveguide_live_controller& ctl)
 : _ctl(ctl)
{}

void waveguide_live_processor::activate()
{
   auto const sps = float(this->sps());
   _exc.kind = excitation::triangle;
   _exc.sps = sps;
   _exc.pluck = _ctl.value(ctl_t::pluck_id);
   _pluck = _exc.pluck;
   _loss = -2.0f;

   // Each channel's open string, channel 0 first.
   std::array<float, num_strings> open{ 40, 45, 50, 55, 59, 64 };
   auto const tuning = setting("WAVEGUIDE_LIVE_TUNING", WAVEGUIDE_LIVE_TUNING);
   std::size_t at = 0;
   for (auto& p : open)
   {
      auto const next = tuning.find(',', at);
      p = std::stof(tuning.substr(at, next - at));
      if (next == std::string::npos)
         break;
      at = next + 1;
   }
   _voices.clear();
   _voices.reserve(num_strings);
   // As take 63 plays them: a 2 ms attack hold, ring-out (a released or
   // unplayed string at its own level, damped by the resting hand over 2 s).
   for (int s = 0; s != num_strings; ++s)
   {
      _voices.emplace_back(sps, _noise, _exc, s, open[s]);
      auto& v = _voices.back();
      v.hold_s = 0.002f;
      v.mute_s = 2.0f;
      v.ring_out = true;
      v.gain = 1.0f;
      for (auto& w : v.strings)
         w.decay(q::duration{2.0});
   }
   _pending.fill(-1);
   _waves_in.assign(_bridge.size(), 0.0f);
   _waves_out.assign(_bridge.size(), 0.0f);
   _load = -1.0f;

   load_clip(sps);
   load_body(sps);
   _a_rms = 1.0f - std::exp(-1.0f / (rms_s * sps));
   _volume.cutoff(q::frequency{4.0}, sps);
   _k = _t = 0;
}

void waveguide_live_processor::load_clip(float sps)
{
   _events.clear();
   _length = 0;
   q::midi_clip_file clip{setting("WAVEGUIDE_LIVE_CLIP", WAVEGUIDE_LIVE_CLIP)};
   if (!clip)
      return;
   gather g;
   clip(sps, g);
   _events = std::move(g.events);
   if (!_events.empty())
      _length = _events.back().time + std::size_t(tail_s * sps);
}

// The body: its IR, mono, at the host's rate, convolved whole.
void waveguide_live_processor::load_body(float /*sps*/)
{
   _body.reset();
   q::wav_reader r{setting("WAVEGUIDE_LIVE_BODY", WAVEGUIDE_LIVE_BODY).c_str()};
   if (!r || r.num_channels() != 1)
      return;
   std::vector<float> ir(r.length());
   r.read(ir);
   _body = std::make_unique<q::convolver>(std::span<float const>{ir}, 64);
}

// The knobs, once a block. The pick's settings act from the next trigger;
// the pluck point moves on the strings, the loss is the strings' own
// filter, the body's amount its blend.
void waveguide_live_processor::apply_knobs()
{
   auto const width = std::max(0.02f, _ctl.value(ctl_t::width_id));
   auto const apex = _ctl.value(ctl_t::apex_id);
   auto const ring_hz = _ctl.value(ctl_t::ring_id);
   auto const ring_q = _ctl.value(ctl_t::ring_q_id);
   auto const pluck = _ctl.value(ctl_t::pluck_id);
   if (width != _exc.width || apex != _exc.apex || ring_hz != _exc.ring_hz
      || ring_q != _exc.ring_q || pluck != _pluck)
   {
      // The pick's burst is built afresh, and normalised, at the next pick.
      _exc.width = width;
      _exc.apex = apex;
      _exc.ring_hz = ring_hz;
      _exc.ring_q = ring_q;
      for (auto& v : _voices)
         v.unprime();
   }

   if (pluck != _pluck)
   {
      _pluck = _exc.pluck = pluck;
      auto const k = std::pow(2.0f, -string_voice::slack / 12);
      for (auto& v : _voices)
         for (auto& w : v.strings)
            w.pluck(pluck * k);
   }
   auto const load = _ctl.bridge_load();
   if (load != _load)
   {
      _load = load;
      if (load > 0.0f)
         _bridge.impedance(2 * num_strings, load);
   }
   auto const loss = _ctl.value(ctl_t::loss_id);
   if (loss != _loss)
   {
      _loss = loss;
      for (auto& v : _voices)
         v.set_loss(loss);
   }
}

// One sample of the strings' sum: this sample's events, then the triggers
// they raised, as experiment_waveguide_midi_2 plays them.
float waveguide_live_processor::next()
{
   if (_t >= _length)
   {
      for (auto& v : _voices)
         v.gate(false);
      _t = _k = 0;
   }
   for (; _k < _events.size() && _events[_k].time <= _t; ++_k)
   {
      auto const& e = _events[_k];
      auto& v = _voices[e.channel];
      if (e.group == 0)
      {
         if (e.kind == event::on)
         {
            v.gate(true);
            v.midi_pitch = v.smoothed = float(e.key);
            if (v.empty() && _pending[e.channel] < 0)
            {
               _pending[e.channel] = 0;
               _pending_velocity[e.channel] = -1.0f;   // unknown
            }
         }
         else if (e.kind == event::off)
            v.gate(false);
         else if (e.kind == event::pitch)
            v.midi_pitch = float(e.value);
         else if (e.kind == event::amplitude)
            v.target = float(std::pow(10, e.value / 20));
      }
      else if (e.kind == event::on)
      {
         _pending[e.channel] = 0;
         _pending_velocity[e.channel] = e.value <= 0? -1.0f
            : float(e.value / 65535.0);
      }
      else if (e.kind == event::articulation && _pending[e.channel] >= 0)
      {
         _pending[e.channel] = int(e.value);
      }
   }
   float y = 0.0f;
   auto const bridged = _load > 0.0f;
   for (int s = 0; s != num_strings; ++s)
   {
      if (_pending[s] == art::sympathetic)
      {
         if (bridged)                            // the bridge makes the swell
            _voices[s].driven = true;
         else                                    // no bridge: a soft swell
            _voices[s].trigger(art::soft, _pending_velocity[s]);
      }
      else if (_pending[s] >= 0 && _pending[s] != art::damp)
         _voices[s].trigger(_pending[s], _pending_velocity[s]);
      _pending[s] = -1;
   }
   if (bridged)
   {
      for (int s = 0; s != num_strings; ++s)
         for (int k = 0; k != 2; ++k)
            _waves_in[2 * s + k] = _voices[s].to_bridge(k);
      _waves_in.back() = 0.0f;                   // a load: sends nothing back
      _bridge(_waves_in, _waves_out);
      for (int s = 0; s != num_strings; ++s)
         y += _voices[s](&_waves_out[2 * s]);
   }
   else
   {
      for (int s = 0; s != num_strings; ++s)
         y += _voices[s]();
   }
   ++_t;
   return y;
}

void waveguide_live_processor::process(
   in_channels const& /*in*/, out_channels const& out)
{
   auto left = out[0];
   auto right = out[1];
   if (_events.empty())
   {
      for (auto frame : out.frames)
         left[frame] = right[frame] = 0.0f;
      return;
   }
   apply_knobs();
   auto const volume = q::lin_float(_ctl.volume());
   auto const body = _ctl.value(ctl_t::body_id) / 100.0f;
   for (auto frame : out.frames)
   {
      auto y = next();
      if (_body)
      {
         // The body changes the tone, not the level: its output is kept
         // at the dry sum's RMS, then blended with the dry by the knob.
         auto const dry = y;
         auto wet = (*_body)(y);
         _dry += _a_rms * (dry * dry - _dry);
         _wet += _a_rms * (wet * wet - _wet);
         wet *= std::min(16.0f, std::sqrt(_dry / std::max(_wet, 1e-12f)));
         y = dry + body * (wet - dry);
      }
      left[frame] = right[frame] = y * _volume(volume);
   }
}
