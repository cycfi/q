/*=============================================================================
   Copyright (c) 2019-2026 Joel de Guzman

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
// A processor's MIDI reaches the host: on the frame it was sent for, in
// order, and in MIDI the host takes. Seen through a plugin of the test's
// own, which sends what each case tells it to, driven by its CLAP entry.
#define CATCH_CONFIG_MAIN
#include "plugin_harness.hpp"
#include <q_plug/plugin.hpp>
#include <q_plug/midi_processor.hpp>

#include <atomic>
#include <cstdlib>
#include <functional>
#include <new>

namespace q_plug = cycfi::q_plug;
namespace q = cycfi::q;
namespace midi = q::midi_1_0;
namespace midi2 = q::midi_2_0;

// Counted, to see that sending makes none
static std::atomic<int> allocations = 0;

void* operator new(std::size_t size)
{
   ++allocations;
   if (auto p = std::malloc(size ? size : 1))
      return p;
   throw std::bad_alloc{};
}

void operator delete(void* p) noexcept               { std::free(p); }
void operator delete(void* p, std::size_t) noexcept  { std::free(p); }

namespace
{
   struct sender;

   // What the plugin made next is, and what it does
   bool has_output = true;
   std::uint32_t tail_given = q_plug::infinite_tail;
   std::function<void(sender&, std::uint32_t frames)> on_process;
   std::function<void(sender&)> on_reset;

   struct sender : q_plug::midi_processor<sender>
   {
      using midi_processor::operator();
      using q_plug::processor::send;

      bool           has_midi_output() const override { return has_output; }
      std::uint32_t  tail() const override { return tail_given; }

      // An octave above whatever is played
      void operator()(midi2::note_on msg, std::size_t time)
      {
         auto const key = std::uint8_t(msg.key() + 12);
         send(midi2::note_on{0, msg.channel(), key, msg.velocity()}, time);
      }

      void process(in_channels const&, out_channels const& out) override
      {
         for (std::size_t ch = 0; ch != out.size(); ++ch)
            std::fill(out[ch].begin(), out[ch].end(), 0.0f);
         if (on_process)
            on_process(*this, std::uint32_t(out.frames.size()));
         _frame += out.frames.size();
      }

      void reset() override
      {
         if (on_reset)
            on_reset(*this);
      }

      std::size_t _frame = 0;       // since it was made
   };

   struct no_controller : q_plug::controller
   {
      parameter_list parameters() const override { return {}; }
   };
}

namespace cycfi::q_plug
{
   controller_ptr make_controller()
   {
      return std::make_unique<no_controller>();
   }

   processor_ptr make_processor(controller&)
   {
      return std::make_unique<sender>();
   }

   presenter_ptr make_presenter(controller&)
   {
      return nullptr;
   }

   plugin_info const& info()
   {
      static char const* const features[] = {"note-effect", nullptr};
      static plugin_info const i =
      {
         "com.qplug.test.midi_output", "MIDI Output", "QPlug",
         "", "", "", "0.1.0", "", features, {100, 100}, 1
      };
      return i;
   }
}

namespace
{
   // An event as it reached the host. The words of a MIDI 2.0 one, or the
   // three bytes of a MIDI 1.0 one.
   struct received
   {
      std::uint32_t  time;
      std::uint16_t  type;
      std::uint32_t  data[4];

      bool is(std::uint8_t status, std::uint8_t d1, std::uint8_t d2) const
      {
         return type == CLAP_EVENT_MIDI
            && data[0] == status && data[1] == d1 && data[2] == d2;
      }
   };

   // Note ons to the plugin, one at each frame given.
   struct notes_in
   {
      explicit notes_in(std::vector<std::uint32_t> times)
      {
         for (auto t : times)
            _ev.push_back(note_events{60, t, true}._ev);
         _in.ctx = this;
         _in.size = [](clap_input_events_t const* l)
         {
            auto self = static_cast<notes_in const*>(l->ctx);
            return std::uint32_t(self->_ev.size());
         };
         _in.get = [](clap_input_events_t const* l, std::uint32_t i)
         {
            return &static_cast<notes_in const*>(l->ctx)->_ev[i].header;
         };
      }

      std::vector<clap_event_note_t>   _ev;
      clap_input_events_t              _in{};
   };

   // The plugin in a host that takes MIDI 2.0, takes MIDI 1.0 alone, or
   // does not say.
   enum host_kind { takes_midi2, takes_midi1, does_not_say };

   struct track
   {
      explicit track(host_kind kind = takes_midi2)
       : _kind{kind}
      {
         _got.reserve(10000);
         REQUIRE(q_plug_entry_init(""));
         auto factory = static_cast<clap_plugin_factory_t const*>(
            q_plug_entry_get_factory(CLAP_PLUGIN_FACTORY_ID));
         _host = make_host();
         _host.host_data = this;
         _host.get_extension = extension;
         auto const* desc = factory->get_plugin_descriptor(factory, 0);
         _plugin = factory->create_plugin(factory, &_host, desc->id);
         REQUIRE(_plugin != nullptr);
         REQUIRE(_plugin->init(_plugin));
         REQUIRE(_plugin->activate(_plugin, sps, 1, block));
         REQUIRE(_plugin->start_processing(_plugin));

         _buf.resize(block);
         _ch[0] = _ch[1] = _buf.data();
         _in.data32 = _out.data32 = _ch;
         _in.channel_count = _out.channel_count = 2;
      }

      ~track()
      {
         _plugin->stop_processing(_plugin);
         _plugin->deactivate(_plugin);
         _plugin->destroy(_plugin);
         q_plug_entry_deinit();
         has_output = true;
         tail_given = q_plug::infinite_tail;
         on_process = nullptr;
         on_reset = nullptr;
      }

      static void const* extension(clap_host_t const* h, char const* id)
      {
         static clap_host_note_ports_t const notes =
         {
            [](clap_host_t const* h) -> std::uint32_t
            {
               auto const self = static_cast<track*>(h->host_data);
               return self->_kind == takes_midi2
                  ? CLAP_NOTE_DIALECT_MIDI2 | CLAP_NOTE_DIALECT_MIDI
                  : CLAP_NOTE_DIALECT_MIDI;
            }
          , [](clap_host_t const*, std::uint32_t) {}
         };
         bool const says =
            static_cast<track*>(h->host_data)->_kind != does_not_say;
         return says && !std::strcmp(id, CLAP_EXT_NOTE_PORTS)
            ? &notes : nullptr;
      }

      static bool push(
         clap_output_events_t const* l, clap_event_header_t const* hdr)
      {
         received r{hdr->time, hdr->type, {}};
         if (hdr->type == CLAP_EVENT_MIDI)
         {
            auto ev = reinterpret_cast<clap_event_midi_t const*>(hdr);
            std::copy_n(ev->data, 3, r.data);
         }
         else if (hdr->type == CLAP_EVENT_MIDI2)
         {
            auto ev = reinterpret_cast<clap_event_midi2_t const*>(hdr);
            std::copy_n(ev->data, 4, r.data);
         }
         static_cast<track*>(l->ctx)->_got.push_back(r);
         return true;
      }

      // One block, and what the plugin sent in it.
      std::vector<received> const& run(
         clap_input_events_t const* in = nullptr
       , std::uint32_t frames = block)
      {
         _got.clear();
         clap_output_events_t const out{this, push};
         clap_process_t proc{};
         proc.steady_time = -1;
         proc.frames_count = frames;
         proc.audio_inputs = &_in;
         proc.audio_inputs_count = 1;
         proc.audio_outputs = &_out;
         proc.audio_outputs_count = 1;
         proc.in_events = in ? in : no_events();
         proc.out_events = &out;

         auto const before = allocations.load();
         _status = _plugin->process(_plugin, &proc);
         _allocated = allocations - before;
         return _got;
      }

      clap_plugin_note_ports_t const* ports() const
      {
         return static_cast<clap_plugin_note_ports_t const*>(
            _plugin->get_extension(_plugin, CLAP_EXT_NOTE_PORTS));
      }

      host_kind               _kind;
      clap_host_t             _host{};
      clap_plugin_t const*    _plugin = nullptr;
      std::vector<float>      _buf;
      float*                  _ch[2] = {};
      clap_audio_buffer_t     _in{}, _out{};
      std::vector<received>   _got;
      clap_process_status     _status = CLAP_PROCESS_ERROR;
      int                     _allocated = 0;
   };

   midi2::note_on note(std::uint8_t channel, std::uint8_t key)
   {
      return {0, channel, key, 0x8000};
   }
}

TEST_CASE("Only a processor that sends has an output port")
{
   {
      track t;
      clap_note_port_info_t info{};
      REQUIRE(t.ports() != nullptr);
      CHECK(t.ports()->count(t._plugin, false) == 1);
      CHECK(t.ports()->count(t._plugin, true) == 1);
      REQUIRE(t.ports()->get(t._plugin, 0, false, &info));
      CHECK(info.supported_dialects ==
         (CLAP_NOTE_DIALECT_MIDI | CLAP_NOTE_DIALECT_MIDI2));
      CHECK(info.preferred_dialect == CLAP_NOTE_DIALECT_MIDI2);
      CHECK(!t.ports()->get(t._plugin, 1, false, &info));
   }

   has_output = false;
   on_process = [](sender& s, std::uint32_t) { s.send(note(0, 60), 0); };
   track t;
   CHECK(t.ports()->count(t._plugin, false) == 0);
   CHECK(t.ports()->count(t._plugin, true) == 1);
   CHECK(t.run().empty());
}

TEST_CASE("A message arrives on its frame, however the block is cut")
{
   // One every 100 frames, from the first, whatever pieces it is handed
   on_process = [](sender& s, std::uint32_t frames)
   {
      for (std::uint32_t f = 0; f != frames; ++f)
      {
         if ((s._frame + f) % 100 == 0)
            s.send(note(1, 40), f);
      }
   };

   track t;
   notes_in const cuts{{0, 37, 250, 251, 500}};
   std::size_t start = 0;
   for (auto frames : {512u, 512u, 512u})
   {
      std::vector<std::uint32_t> at;
      for (auto const& r : t.run(&cuts._in, frames))
      {
         if (((r.data[0] >> 8) & 0x7F) == 40)
            at.push_back(r.time);
      }

      std::vector<std::uint32_t> expected;
      for (std::uint32_t f = 0; f != frames; ++f)
      {
         if ((start + f) % 100 == 0)
            expected.push_back(f);
      }
      CHECK(at == expected);
      start += frames;
   }
}

TEST_CASE("Sent on receiving a note, it carries that note's time")
{
   track t;
   notes_in const in{{0, 37, 500}};
   auto const& got = t.run(&in._in);
   REQUIRE(got.size() == 3);
   for (int i = 0; i != 3; ++i)
   {
      CHECK(got[i].time == in._ev[i].header.time);
      CHECK(got[i].data[0] == 0x40904800);
      CHECK(got[i].data[1] == 0xFFFF0000);
   }
}

TEST_CASE("Strings sent one after the other arrive in order")
{
   on_process = [](sender& s, std::uint32_t frames)
   {
      for (std::uint8_t string = 0; string != 6; ++string)
      {
         for (std::uint32_t f = 0; f < frames; f += 64)
            s.send(note(string, 60), f);
      }
   };

   track t;
   auto const& got = t.run();
   REQUIRE(got.size() == 48);
   for (std::uint32_t i = 0; i != 48; ++i)
   {
      // Those of one time as they were sent, the low string first
      CHECK(got[i].time == i / 6 * 64);
      CHECK(((got[i].data[0] >> 16) & 0xF) == i % 6);
   }
   CHECK(t._allocated == 0);
}

TEST_CASE("MIDI 2.0 reaches a host that takes it, word for word")
{
   on_process = [](sender& s, std::uint32_t)
   {
      s.send(midi2::note_on{0, 3, 60, 0x1234, 3, 0x5678}, 10);
      s.send(midi2::registered_per_note_controller{
         1, 3, 60, 3, 0x78ABCDEF}, 11);
      s.send(midi2::packet{0x50000001, 2, 3, 4}, 12);
      s.send(midi::note_on{2, 64, 100}, 13);
   };

   track t;
   auto const& got = t.run();
   REQUIRE(got.size() == 4);
   CHECK(got[0].type == CLAP_EVENT_MIDI2);
   CHECK(got[0].data[0] == 0x40933C03);
   CHECK(got[0].data[1] == 0x12345678);
   CHECK(got[1].data[0] == 0x41033C03);
   CHECK(got[1].data[1] == 0x78ABCDEF);
   CHECK(got[2].data[3] == 4);

   // MIDI 1.0 stays what it is
   CHECK(got[3].is(0x92, 64, 100));
}

TEST_CASE("A host without MIDI 2.0 is sent MIDI 1.0")
{
   for (auto kind : {takes_midi1, does_not_say})
   {
      on_process = [](sender& s, std::uint32_t)
      {
         s.send(midi2::note_on{0, 3, 60, 0xFFFF}, 10);
         s.send(midi2::pitch_bend{0, 3, 0x80000000}, 11);
         s.send(midi2::per_note_pitch_bend{0, 3, 60, 0x90000000}, 12);
         s.send(midi2::registered_controller{0, 3, 0, 0, 0}, 13);
         s.send(midi::program_change{2, 5}, 14);
         s.send(midi::start{}, 15);
      };

      // The per-note bend has no MIDI 1.0 form; the registered controller
      // takes four messages.
      track t{kind};
      auto const& got = t.run();
      REQUIRE(got.size() == 8);
      CHECK(got[0].is(0x93, 60, 127));
      CHECK(got[1].is(0xE3, 0x00, 0x40));
      CHECK(got[2].is(0xB3, 101, 0));
      CHECK(got[5].is(0xB3, 38, 0));
      CHECK(got[5].time == 13);
      CHECK(got[6].is(0xC2, 5, 0));
      CHECK(got[7].is(0xFA, 0, 0));
      CHECK(t._allocated == 0);
   }
}

TEST_CASE("More than there is room for is late, not lost")
{
   constexpr std::uint32_t strings = 10;
   on_process = [](sender& s, std::uint32_t frames)
   {
      for (std::uint8_t string = 0; string != strings; ++string)
      {
         for (std::uint32_t f = 0; f != frames; ++f)
            s.send(note(string, 60), f);
      }
   };

   track t;
   auto const& got = t.run();
   REQUIRE(got.size() == strings * block);
   for (std::size_t i = 1; i != got.size(); ++i)
      REQUIRE(got[i].time >= got[i-1].time);
   CHECK(got.back().time == block - 1);
   CHECK(t._allocated == 0);
}

TEST_CASE("A time past the block is its last frame")
{
   on_process = [](sender& s, std::uint32_t) { s.send(note(0, 60), 9999); };
   track t;
   auto const& got = t.run();
   REQUIRE(got.size() == 1);
   CHECK(got[0].time == block - 1);
}

TEST_CASE("Sent outside a block, it goes nowhere")
{
   on_reset = [](sender& s) { s.send(note(0, 60), 0); };
   track t;
   t._plugin->reset(t._plugin);
   CHECK(t.run().empty());
}

TEST_CASE("A processor that sends does not sleep until it stops")
{
   int left = 50;
   tail_given = 1000;
   on_process = [&](sender& s, std::uint32_t)
   {
      if (left && left--)
         s.send(note(0, 60), 0);
   };

   track t;
   for (int i = 0; i != 50; ++i)
   {
      REQUIRE(t.run().size() == 1);
      REQUIRE(t._status == CLAP_PROCESS_CONTINUE);
   }

   int blocks = 0;
   while (t._status == CLAP_PROCESS_CONTINUE && ++blocks != 100)
      t.run();
   CHECK(blocks == 2);
}
