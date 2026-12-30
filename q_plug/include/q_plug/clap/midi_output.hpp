/*=============================================================================
   Copyright (c) 2019-2026 Joel de Guzman

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#if !defined(Q_PLUG_CLAP_MIDI_OUTPUT_HPP_DECEMBER_30_2026)
#define Q_PLUG_CLAP_MIDI_OUTPUT_HPP_DECEMBER_30_2026

#include <q_plug/clap/midi_events.hpp>
#include <clap/clap.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace cycfi::q_plug
{
   ////////////////////////////////////////////////////////////////////////////
   // midi_output: what a processor sends in a block, on its way to the host.
   //
   //    output.open(out_events, frames, takes_midi2);
   //    output.origin(start);         // times count from here
   //    output.send(packet, time);    // any number, in any order
   //    output.close();
   //
   // The host wants its events in the order of their times. A processor may
   // work through its voices or strings one after the other, so what it
   // sends is held for the block and sorted; messages of one time keep the
   // order they were sent in.
   //
   // Room is made by reserve, and nothing allocates after it. If a block
   // sends more than there is room for, what is held goes out early, and
   // whatever comes later with an earlier time is moved up to follow it.
   // Nothing is dropped.
   ////////////////////////////////////////////////////////////////////////////
   class midi_output
   {
   public:

      void                    reserve(std::uint32_t max_frames);
      void                    open(clap_output_events_t const* out
                               , std::uint32_t frames, bool takes_midi2);
      void                    origin(std::uint32_t start) { _origin = start; }
      void                    send(q::midi_2_0::packet const& p
                               , std::size_t time);
      void                    close();

   private:

      struct event
      {
         std::uint32_t        time;
         std::uint32_t        order;
         q::midi_2_0::packet  packet;
      };

      void                    flush();

      std::vector<event>      _events;
      clap_output_events_t const* _out = nullptr;
      std::uint32_t           _frames = 0;
      std::uint32_t           _origin = 0;
      std::uint32_t           _sent = 0;        // the last time sent out
      bool                    _takes_midi2 = false;
   };

   ////////////////////////////////////////////////////////////////////////////
   // Inline implementation
   ////////////////////////////////////////////////////////////////////////////

   // A message a frame, and no fewer than a thousand for small blocks.
   inline void midi_output::reserve(std::uint32_t max_frames)
   {
      _events.reserve(std::max<std::uint32_t>(max_frames, 1024));
   }

   inline void midi_output::open(clap_output_events_t const* out
    , std::uint32_t frames, bool takes_midi2)
   {
      _out = out;
      _frames = frames;
      _origin = 0;
      _sent = 0;
      _takes_midi2 = takes_midi2;
   }

   // Between blocks there is no host list to write to, so a message sent
   // then is ignored.
   inline void midi_output::send(
      q::midi_2_0::packet const& p, std::size_t time)
   {
      if (!_out)
         return;
      if (_events.size() == _events.capacity())
         flush();

      auto const last = std::size_t(_frames ? _frames - 1 : 0);
      auto const at = std::uint32_t(std::min(_origin + time, last));
      auto const order = std::uint32_t(_events.size());
      _events.push_back({std::max(at, _sent), order, p});
   }

   inline void midi_output::close()
   {
      if (_out)
         flush();
      _out = nullptr;
   }

   // std::stable_sort may allocate, so the order sent is part of the key.
   inline void midi_output::flush()
   {
      if (_events.empty())
         return;

      std::sort(_events.begin(), _events.end()
       , [](event const& a, event const& b)
         {
            return a.time != b.time ? a.time < b.time : a.order < b.order;
         });

      for (auto const& e : _events)
         push_events(_out, e.packet, e.time, _takes_midi2);
      _sent = _events.back().time;
      _events.clear();
   }
}

#endif
