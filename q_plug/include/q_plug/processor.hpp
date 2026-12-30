/*=============================================================================
   Copyright (c) 2019-2026 Joel de Guzman

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#if !defined(Q_PLUG_PROCESSOR_HPP_SEPTEMBER_6_2026)
#define Q_PLUG_PROCESSOR_HPP_SEPTEMBER_6_2026

#include <q_plug/base_plugin.hpp>
#include <q/support/audio_stream.hpp>
#include <q/midi/messages.hpp>
#include <q/midi/ump.hpp>
#include <cstdint>
#include <memory>

namespace cycfi::q_plug
{
   ////////////////////////////////////////////////////////////////////////////
   // The processor
   ////////////////////////////////////////////////////////////////////////////
   class processor : public q::audio_stream_base
   {
   public:

      using channel_config = cycfi::q_plug::channel_config;

      // The channel layout to start in: stereo in, stereo out unless
      // overridden.
      virtual channel_config  channels() const { return {2, 2}; }

      // Whether the processor can run in a layout the host asks for. Only
      // the one above, unless overridden; an override accepts that one too.
      // process is handed the channels of the layout in use.
      virtual bool            accepts(channel_config config) const;

      // The stream the host gave us, both set before activate is called:
      // the sample rate, and the largest block process will be handed, for
      // a processor that has to size something up front.
      std::uint32_t           sps() const { return _sps; }
      std::uint32_t           max_frames() const { return _max_frames; }

      // Called on the main thread, before and after the audio thread runs.
      // activate is the place to size anything up from max_frames; reset
      // follows it, so whatever depends only on the stream goes there.
      virtual void            activate() {}
      virtual void            deactivate() {}

      // Take up the current stream and clear any state carried over.
      // Called after activate, so a rate change always reaches it, and by
      // the host on the audio thread.
      virtual void            reset() {}

      // Called on the audio thread before a block, once, when any
      // parameter not marked live has changed value since the last one:
      // by the host, the editor, a preset or a restored state. The place
      // to rebuild whatever is compiled from parameters. Not called for
      // the values a processor starts with: activate builds from those.
      virtual void            parameters_changed() {}

      // How long, in frames, the processor goes on once its input is
      // silent: the longest it can still sound, settle or show something.
      // Once the input and the output have both been silent that long, the
      // plugin sleeps: process is not called, and the output is silence,
      // until there is input, MIDI or a parameter change. The state is
      // kept, not reset. A processor that sounds on its own, or runs on
      // time, keeps the default and never sleeps.
      virtual std::uint32_t   tail() const { return infinite_tail; }

      // What the host sent, at its sample offset into the block, on the
      // audio thread and before process is called. A processor that
      // handles notes derives from midi_processor rather than overriding
      // these, and writes Q overloads instead; the host offers a note
      // port only to a processor whose has_midi_input returns true.
      virtual bool            has_midi_input() const { return false; }
      virtual void            midi(q::midi_1_0::raw_message, std::size_t) {}
      virtual void            midi(q::midi_2_0::packet const&, std::size_t) {}

   private:

      friend class plugin;

      std::uint32_t           _sps = 0;
      std::uint32_t           _max_frames = 0;
   };

   using processor_ptr = std::unique_ptr<processor>;

   ////////////////////////////////////////////////////////////////////////////
   // Inline implementation
   ////////////////////////////////////////////////////////////////////////////
   inline bool processor::accepts(channel_config config) const
   {
      return config == channels();
   }
}

#endif
