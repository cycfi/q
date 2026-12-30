/*=============================================================================
   Copyright (c) 2019-2026 Joel de Guzman

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
// A plugin that gives its tail sleeps through silence, and wakes for sound,
// MIDI and a parameter change. Seen through a plugin of the test's own, an
// echo that counts the frames it is handed, driven by its CLAP entry.
#define CATCH_CONFIG_MAIN
#include "plugin_harness.hpp"
#include <q_plug/plugin.hpp>
#include <q/support/literals.hpp>

namespace q_plug = cycfi::q_plug;
namespace q = cycfi::q;
using namespace q::literals;

namespace
{
   constexpr std::uint32_t echo_at = 1500;   // frames, in the third block

   // What the plugin made next gives as its tail, and what the last one
   // was handed.
   std::uint32_t tail_given = echo_at;
   std::uint64_t handed = 0;
   bool post_a_task = false;

   struct sleep_controller : q_plug::controller
   {
      enum { gain_id, wheel_id };

      parameter_list parameters() const override
      {
         static q_plug::parameter params[] =
         {
            q_plug::parameter{1, "Gain", 1.0}.range(0.0, 1.0),
            q_plug::parameter{2, "Wheel", 0.0}.range(-1.0, 1.0).live()
         };
         return {params};
      }
   };

   // The input, and an echo of it at half the level.
   struct echo : q_plug::processor
   {
      echo(sleep_controller& ctl)
       : _ctl{ctl}
       , _line(echo_at)
      {}

      bool           has_midi_input() const override { return true; }
      std::uint32_t  tail() const override { return tail_given; }

      void process(in_channels const& in, out_channels const& out) override
      {
         for (auto f : out.frames)
         {
            auto const s = in[0][f];
            auto const y = s + 0.5f * _line[_pos];
            _line[_pos] = s;
            _pos = (_pos + 1) % _line.size();
            out[0][f] = out[1][f] = y;
         }
         handed += out.frames.size();

         if (post_a_task)
         {
            auto c = &_ctl;
            _ctl.post(1_s,
               [c] { c->edit_parameter(sleep_controller::gain_id, 0.5); });
            post_a_task = false;
         }
      }

      sleep_controller&    _ctl;
      std::vector<float>   _line;
      std::size_t          _pos = 0;
   };
}

namespace cycfi::q_plug
{
   controller_ptr make_controller()
   {
      return std::make_unique<sleep_controller>();
   }

   processor_ptr make_processor(controller& ctl)
   {
      return std::make_unique<echo>(static_cast<sleep_controller&>(ctl));
   }

   presenter_ptr make_presenter(controller&)
   {
      return nullptr;
   }

   plugin_info const& info()
   {
      static char const* const features[] = {"audio-effect", nullptr};
      static plugin_info const i =
      {
         "com.qplug.test.sleep", "Sleep", "QPlug",
         "", "", "", "0.1.0", "", features, {100, 100}, 1
      };
      return i;
   }
}

namespace
{
   // The plugin on a stereo track, in a host that counts the times it is
   // asked to start calling process again.
   struct track
   {
      explicit track(std::uint32_t tail = echo_at)
      {
         tail_given = tail;
         post_a_task = false;
         REQUIRE(q_plug_entry_init(""));
         auto factory = static_cast<clap_plugin_factory_t const*>(
            q_plug_entry_get_factory(CLAP_PLUGIN_FACTORY_ID));
         _host = make_host();
         _host.host_data = this;
         _host.request_process = [](clap_host_t const* h)
         {
            ++static_cast<track*>(h->host_data)->woken;
         };
         auto const* desc = factory->get_plugin_descriptor(factory, 0);
         _plugin = factory->create_plugin(factory, &_host, desc->id);
         REQUIRE(_plugin != nullptr);
         REQUIRE(_plugin->init(_plugin));
         REQUIRE(_plugin->activate(_plugin, sps, 1, block));
         REQUIRE(_plugin->start_processing(_plugin));
         handed = 0;

         for (int ch = 0; ch != 2; ++ch)
         {
            _in_buf[ch].resize(block);
            _out_buf[ch].resize(block);
            _in_ch[ch] = _in_buf[ch].data();
            _out_ch[ch] = _out_buf[ch].data();
         }
         _in.data32 = _in_ch;
         _out.data32 = _out_ch;
         _in.channel_count = _out.channel_count = 2;
      }

      ~track()
      {
         _plugin->stop_processing(_plugin);
         _plugin->deactivate(_plugin);
         _plugin->destroy(_plugin);
         q_plug_entry_deinit();
      }

      // One block of silence at the level given, but for one sample. The
      // output holds a stale value beforehand, as a host's buffer may.
      clap_process_status run(float level = 0.0f, float click = 0.0f
       , std::uint32_t at = 0, clap_input_events_t const* ev = nullptr
       , int channel = 0)
      {
         for (int ch = 0; ch != 2; ++ch)
         {
            std::fill(_in_buf[ch].begin(), _in_buf[ch].end(), level);
            std::fill(_out_buf[ch].begin(), _out_buf[ch].end(), 9.0f);
         }
         if (click != 0.0f)
            _in_buf[channel][at] = click;

         clap_process_t proc{};
         proc.steady_time = -1;
         proc.frames_count = block;
         proc.audio_inputs = &_in;
         proc.audio_inputs_count = 1;
         proc.audio_outputs = &_out;
         proc.audio_outputs_count = 1;
         proc.in_events = ev ? ev : no_events();
         proc.out_events = no_output_events();
         return _plugin->process(_plugin, &proc);
      }

      // Silence until it sleeps: the blocks that took, 0 if it never did.
      int to_sleep(float level = 0.0f)
      {
         for (int i = 1; i != 100; ++i)
         {
            if (run(level) == CLAP_PROCESS_SLEEP)
               return i;
         }
         return 0;
      }

      // Whether the next silent block reaches the processor.
      bool awake(clap_input_events_t const* ev = nullptr)
      {
         auto const before = handed;
         run(0.0f, 0.0f, 0, ev);
         return handed != before;
      }

      template <typename T>
      T const* extension(char const* id) const
      {
         return static_cast<T const*>(_plugin->get_extension(_plugin, id));
      }

      clap_host_t             _host{};
      clap_plugin_t const*    _plugin = nullptr;
      std::vector<float>      _in_buf[2], _out_buf[2];
      float*                  _in_ch[2] = {};
      float*                  _out_ch[2] = {};
      clap_audio_buffer_t     _in{}, _out{};
      int                     woken = 0;
   };
}

TEST_CASE("A plugin sleeps once a tail of silence has passed")
{
   track t;
   CHECK(t.run(0.0f, 1.0f, 100) == CLAP_PROCESS_CONTINUE);

   // The echo comes 1500 frames after the click, three blocks
   // on. It is heard, and the count of silence starts again after it.
   CHECK(t.run() == CLAP_PROCESS_CONTINUE);
   CHECK(t.run() == CLAP_PROCESS_CONTINUE);
   CHECK(t.run() == CLAP_PROCESS_CONTINUE);
   CHECK(t._out_buf[0][100 + echo_at - 3 * block] == 0.5f);
   CHECK(t.to_sleep() == 3);

   // Asleep: silence out, and nothing reaches the processor.
   CHECK(!t.awake());
   for (auto s : t._out_buf[1])
      REQUIRE(s == 0.0f);
   CHECK(t.run() == CLAP_PROCESS_SLEEP);
}

TEST_CASE("A host's silence need not be zero")
{
   track t;
   CHECK(t.to_sleep(1e-10f) > 0);

   // Anything played is far above it, and hiss at -100 dB is not silence
   track u;
   CHECK(u.to_sleep(1e-5f) == 0);
}

TEST_CASE("Sound wakes a sleeping plugin, from its first sample")
{
   track t;
   REQUIRE(t.to_sleep() > 0);

   // In the middle of a block, and on either channel
   CHECK(t.run(0.0f, 0.25f, 300) == CLAP_PROCESS_CONTINUE);
   CHECK(t._out_buf[0][299] == 0.0f);
   CHECK(t._out_buf[0][300] == 0.25f);

   REQUIRE(t.to_sleep() > 0);
   auto const before = handed;
   t.run(0.0f, 0.25f, 300, nullptr, 1);
   CHECK(handed == before + block);
}

TEST_CASE("MIDI and the host's parameter changes wake it")
{
   track t;
   REQUIRE(t.to_sleep() > 0);
   midi_events const bend{0xE0, 0x00, 0x60};
   CHECK(t.awake(&bend._in));

   // One marked live too, which parameters_changed is not called for
   for (clap_id id : {1, 2})
   {
      REQUIRE(t.to_sleep() > 0);
      param_events const change{id, 0.25};
      CHECK(t.awake(&change._in));
   }

   // It then runs for a whole tail before it sleeps again
   CHECK(t.awake());
   CHECK(t.to_sleep() > 0);
}

TEST_CASE("A host that stopped calling is asked to start again")
{
   track t;
   auto const* params = t.extension<clap_plugin_params_t>(CLAP_EXT_PARAMS);
   param_events const change{2, 0.5};

   // Awake, there is nothing to ask for
   t.run(0.0f, 1.0f);
   params->flush(t._plugin, &change._in, no_output_events());
   CHECK(t.woken == 0);

   REQUIRE(t.to_sleep() > 0);
   params->flush(t._plugin, no_events(), no_output_events());
   CHECK(t.woken == 0);
   params->flush(t._plugin, &change._in, no_output_events());
   CHECK(t.woken == 1);
   CHECK(t.awake());
}

TEST_CASE("The host is not told to sleep while a posted task waits")
{
   track t;
   post_a_task = true;
   t.run();
   t._plugin->on_main_thread(t._plugin);

   // A second of audio time: the processor sleeps, the host goes on
   auto const blocks = int(sps / block);
   for (int i = 0; i != blocks - 1; ++i)
      REQUIRE(t.run() == CLAP_PROCESS_CONTINUE);
   CHECK(!t.awake());

   // Then the task runs, and its edit wakes the processor
   t.run();
   t.run();
   t._plugin->on_main_thread(t._plugin);
   CHECK(t.awake());
   CHECK(t.to_sleep() > 0);
}

TEST_CASE("A plugin that gives no tail never sleeps")
{
   track t{q_plug::infinite_tail};
   CHECK(t.to_sleep() == 0);
   CHECK(handed == 99 * block);
   CHECK(t.extension<clap_plugin_tail_t>(CLAP_EXT_TAIL) == nullptr);
}

TEST_CASE("The host is given the tail")
{
   track t;
   auto const* tail = t.extension<clap_plugin_tail_t>(CLAP_EXT_TAIL);
   REQUIRE(tail != nullptr);
   CHECK(tail->get(t._plugin) == echo_at);
}

TEST_CASE("Reset and a new sample rate start it awake")
{
   track t;
   REQUIRE(t.to_sleep() > 0);
   t._plugin->reset(t._plugin);
   CHECK(t.awake());

   REQUIRE(t.to_sleep() > 0);
   t._plugin->stop_processing(t._plugin);
   t._plugin->deactivate(t._plugin);
   REQUIRE(t._plugin->activate(t._plugin, 96000, 1, block));
   REQUIRE(t._plugin->start_processing(t._plugin));
   CHECK(t.awake());
}
