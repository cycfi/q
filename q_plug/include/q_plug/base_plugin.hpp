/*=============================================================================
   Copyright (c) 2019-2026 Joel de Guzman

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#if !defined(Q_PLUG_BASE_PLUGIN_HPP_SEPTEMBER_6_2026)
#define Q_PLUG_BASE_PLUGIN_HPP_SEPTEMBER_6_2026

#include <q_plug/parameter.hpp>
#include <q_plug/data_stream.hpp>
#include <q/support/audio_stream.hpp>
#include <q/midi/messages.hpp>
#include <q/midi/ump.hpp>
#include <elements/base_view.hpp>
#include <infra/iterator_range.hpp>
#include <infra/support.hpp>
#include <cstdint>

namespace cycfi::q_plug
{
   ////////////////////////////////////////////////////////////////////////////
   // Plugin identity, as the host sees it
   ////////////////////////////////////////////////////////////////////////////
   struct plugin_info
   {
      char const*             id;
      char const*             name;
      char const*             vendor;
      char const*             url;
      char const*             manual_url;
      char const*             support_url;
      char const*             version;
      char const*             description;
      char const* const*      features;      // null terminated
      elements::extent        view_size;     // the size the GUI opens with

      // Bumped when what a saved parameter value means changes, not on
      // every release. Written into every state; see controller.
      std::uint32_t           state_version;
   };

   // Client supplied
   plugin_info const& info();

   ////////////////////////////////////////////////////////////////////////////
   // The channel layout a plugin runs in: N inputs to M outputs on its one
   // main port each way. A plugin starts in one, and may accept others the
   // host asks for, such as mono for a mono track.
   ////////////////////////////////////////////////////////////////////////////
   struct channel_config
   {
      std::uint32_t           inputs;
      std::uint32_t           outputs;

      bool                    operator==(channel_config const&) const = default;
   };

   // The tail of a processor that never sleeps; see processor::tail.
   constexpr std::uint32_t infinite_tail = 0x7fffffff;

   ////////////////////////////////////////////////////////////////////////////
   // The base plugin
   //
   // The host adapter. This header knows nothing about any plugin format.
   // Each format supplies one translation unit that implements the members
   // below and calls back into the virtuals (see src/clap/base_plugin.cpp).
   ////////////////////////////////////////////////////////////////////////////
   struct base_plugin_impl;

   class base_plugin : non_copyable
   {
   public:

      using in_channels = q::audio_stream_base::in_channels;
      using out_channels = q::audio_stream_base::out_channels;
      using parameter_list = iterator_range<parameter const*>;

                              base_plugin();
      virtual                 ~base_plugin();

   protected:

      virtual bool            init() { return true; }
      virtual bool            activate(std::uint32_t sps
                               , std::uint32_t min_frames
                               , std::uint32_t max_frames) = 0;
      virtual void            deactivate() = 0;
      virtual void            on_main_thread() {}

      // Called on the audio thread. Must not block nor allocate.
      virtual bool            start_processing() { return true; }
      virtual void            stop_processing() {}
      virtual void            reset() = 0;
      virtual void            process(in_channels const& in
                               , out_channels const& out) = 0;

      // The processor's tail, in frames, and whether the host may stop
      // calling process until there is sound, an event, or a request from
      // us. Any thread.
      virtual std::uint32_t   tail() const = 0;
      virtual bool            can_sleep() const = 0;

      // The host's MIDI, at its sample offset into the block, on the audio
      // thread and before process. A plugin that handles none of it
      // returns false from has_midi_input, and the host offers it no note
      // port.
      virtual bool            has_midi_input() const = 0;
      virtual void            midi(q::midi_1_0::raw_message msg
                               , std::size_t time) = 0;
      virtual void            midi(q::midi_2_0::packet const& p
                               , std::size_t time) = 0;

      // Whether the plugin sends MIDI, and the way out for it, on the audio
      // thread within process. The time counts as that of the call it is
      // sent from.
      virtual bool            has_midi_output() const = 0;
      void                    send_midi(q::midi_2_0::packet const& p
                               , std::size_t time);

      // The layout in use, whether the plugin can run in another, and the
      // change to it, made only to one it accepts, while it is deactivated.
      virtual channel_config  channels() const = 0;
      virtual bool            accepts(channel_config config) const = 0;
      virtual void            channels(channel_config config) = 0;

      // Parameters. The plugin side addresses them by index in this list;
      // the host sees parameter ids, translated by the adapter.
      virtual parameter_list  parameters() const = 0;
      virtual double          get_parameter(int index) const = 0;
      virtual void            set_parameter(int index, double value) = 0;

      virtual bool            save_state(byte_ostream& out) const = 0;
      virtual bool            load_state(byte_istream& in) = 0;

      // The GUI, all main thread. `parent` is the host's native view, an
      // NSView* on macOS, passed untyped so this header stays free of
      // platform types.
      virtual bool            has_view() const = 0;
      virtual bool            create_view() = 0;
      virtual elements::extent
                              view_size() const = 0;
      virtual elements::view_limits
                              view_limits() const = 0;
      virtual bool            resize_view(elements::extent size) = 0;

      // The proportion, width to height, the view asks the host to keep
      // while it is resized, its content fitting it; 0 for none.
      virtual float           view_aspect_ratio() const = 0;
      virtual bool            attach_view(void* parent) = 0;
      virtual void            detach_view() = 0;
      virtual void            show_view(bool show) = 0;
      virtual bool            scale_view(double scale) = 0;

      // Physical pixels per logical unit in the window API. The sizes above
      // are logical; what the host is told, and tells, is converted by it.
      virtual float           view_pixel_scale() const = 0;

      // Parameter edits made in the GUI, forwarded to the host. Main thread.
      void                    begin_edit(int index);
      void                    edit_parameter(int index, double value);
      void                    end_edit(int index);

      // The GUI asks the host for a new size. Main thread.
      bool                    request_view_resize(elements::extent size);

      // Ask the host to call on_main_thread soon. Any thread.
      void                    request_callback();

   private:

      friend struct base_plugin_impl;
      base_plugin_impl*       _impl;
   };
}

#endif
