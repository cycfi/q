/*=============================================================================
   Copyright (c) 2019-2026 Joel de Guzman

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#include "bender_processor.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

using namespace cycfi::q::literals;

namespace
{
   // A bend jumps from one message to the next; this turns the steps into
   // a glide.
   constexpr auto smoothing = 100_Hz;
}

bender_processor::bender_processor(bender_controller& ctl)
 : _ctl(ctl)
{}

// Mono on a mono track, stereo on a stereo one.
bool bender_processor::accepts(channel_config config) const
{
   return config == channel_config{1, 1} || config == channel_config{2, 2};
}

void bender_processor::activate()
{
   auto const sps = float(this->sps());
   for (auto& ch : _channels)
      ch.shift.emplace(sps);
   _smooth.cutoff(smoothing, sps);
   _scope_period = std::size_t(bender_controller::scope_period * sps);
   _ctl.worker.start(sps);
}

void bender_processor::deactivate()
{
   _ctl.worker.stop();
}

void bender_processor::reset()
{
   for (auto& ch : _channels)
   {
      if (ch.shift)
         ch.shift->reset();
      ch.correct.reset();
   }
   _smooth = 0.0f;
   _scope_count = 0;
}

// Until the scope's trace is flat, so a sleep never leaves a bend drawn
// halfway. The shifter's buffer, and all it follows, are done well before.
std::uint32_t bender_processor::tail() const
{
   return std::uint32_t(bender_controller::scope_time * sps());
}

void bender_processor::operator()(midi::pitch_bend msg, std::size_t)
{
   _bend = msg.value();
}

// The wheel, while it is off center; at rest, the host's pitch bend.
std::uint32_t bender_processor::bend() const
{
   auto const travel = double(_ctl.wheel());
   if (travel == 0)
      return _bend;
   constexpr double center = midi::pitch_bend::center;
   auto const span = travel < 0 ? center : center - 1;
   return std::uint32_t(center + travel * span);
}

// The latest table, once a block, and the amount, given to the corrector
// only when they change: each sets it up afresh.
void bender_processor::formants()
{
   auto const* latest = _ctl.worker.table();
   auto const* table = _ctl.formants() ? latest : nullptr;
   if (table != _table)
   {
      _table = table;
      for (auto& ch : _channels)
         ch.correct.table(table);
   }

   auto const amount = _ctl.amount();
   if (amount != _amount)
   {
      _amount = amount;
      for (auto& ch : _channels)
         ch.correct.amount(amount);
   }

   _ctl.worker.freeze(_ctl.frozen());
}

// The worker learns from one channel: of a stereo input, the average.
void bender_processor::learn(in_channels const& in)
{
   auto const frames = in.frames.size();
   if (frames == 0)
      return;

   auto const left = in[0].begin();
   if (in.size() == 1)
   {
      _ctl.worker.feed({&left[0], frames});
      return;
   }

   auto const right = in[1].begin();
   std::array<float, 64> mix;
   for (std::size_t f = 0; f < frames; f += mix.size())
   {
      auto const n = std::min(frames - f, mix.size());
      for (std::size_t i = 0; i != n; ++i)
         mix[i] = 0.5f * (left[f + i] + right[f + i]);
      _ctl.worker.feed({mix.data(), n});
   }
}

// One value per scope period. With the ring full, the editor is away or
// behind, and the value is dropped.
void bender_processor::to_scope(float semitones)
{
   if (++_scope_count < _scope_period)
      return;
   _scope_count = 0;
   if (auto p = _ctl.scope.allocate(sizeof(float)))
   {
      std::memcpy(p, &semitones, sizeof(float));
      _ctl.scope.publish();
   }
}

void bender_processor::process(
   in_channels const& in, out_channels const& out)
{
   formants();

   auto const range = _ctl.range();
   auto const target = range.semitones(midi::pitch_bend{0, 0, bend()});
   auto const count = std::min({in.size(), out.size(), _channels.size()});
   if (count == 0)
      return;

   learn(in);
   for (std::size_t f = 0; f != in.frames.size(); ++f)
   {
      auto const semitones = _smooth(target);
      auto const ratio = std::exp2(semitones / 12.0f);
      for (std::size_t c = 0; c != count; ++c)
      {
         auto& ch = _channels[c];
         out[c].begin()[f] =
            ch.correct((*ch.shift)(in[c].begin()[f], ratio), ratio);
      }
      to_scope(semitones);
   }
}
