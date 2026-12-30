/*=============================================================================
   Copyright (c) 2019-2026 Joel de Guzman

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
// Q Bender driven through its own CLAP entry, as a host drives it: a sine
// in, the host's pitch bend, samples out.
#define CATCH_CONFIG_MAIN
#include "plugin_harness.hpp"
#include <numbers>

namespace
{
   using port_request = clap_audio_port_configuration_request_t;

   // The plugin as an effect, on a mono track or a stereo one. The left
   // channel plays a sine at the frequency given, the right at `_interval`
   // times it.
   struct effect
   {
      effect(std::uint32_t channels = 1)
      {
         REQUIRE(q_plug_entry_init(""));
         auto factory = static_cast<clap_plugin_factory_t const*>(
            q_plug_entry_get_factory(CLAP_PLUGIN_FACTORY_ID));
         REQUIRE(factory != nullptr);
         auto const* desc = factory->get_plugin_descriptor(factory, 0);
         REQUIRE(desc != nullptr);
         _host = make_host();
         _plugin = factory->create_plugin(factory, &_host, desc->id);
         REQUIRE(_plugin != nullptr);
         REQUIRE(_plugin->init(_plugin));
         REQUIRE(ask(channels, channels));
         REQUIRE(_plugin->activate(_plugin, sps, 1, block));
         REQUIRE(_plugin->start_processing(_plugin));

         for (int ch = 0; ch != 2; ++ch)
         {
            _in_buf[ch].resize(block);
            _out_buf[ch].resize(block);
            _in_ch[ch] = _in_buf[ch].data();
            _out_ch[ch] = _out_buf[ch].data();
         }
         _in.data32 = _in_ch;
         _in.channel_count = channels;
         _out.data32 = _out_ch;
         _out.channel_count = channels;
      }

      ~effect()
      {
         _plugin->stop_processing(_plugin);
         _plugin->deactivate(_plugin);
         _plugin->destroy(_plugin);
         q_plug_entry_deinit();
      }

      // Ask for a layout, as a host does for the track it is on.
      bool ask(std::uint32_t inputs, std::uint32_t outputs)
      {
         auto const* ports =
            static_cast<clap_plugin_configurable_audio_ports_t const*>(
               _plugin->get_extension(
                  _plugin, CLAP_EXT_CONFIGURABLE_AUDIO_PORTS));
         REQUIRE(ports != nullptr);
         port_request const requests[] =
         {
            {true, 0, inputs, nullptr, nullptr},
            {false, 0, outputs, nullptr, nullptr}
         };
         auto const can =
            ports->can_apply_configuration(_plugin, requests, 2);
         auto const did = ports->apply_configuration(_plugin, requests, 2);
         CHECK(can == did);
         return did;
      }

      // One block, through the plugin. Appends the left input and output to
      // x and y, and the right ones to _right_x and _right_y.
      void run(float f, clap_input_events_t const* ev
       , std::vector<float>& x, std::vector<float>& y)
      {
         constexpr auto turn = 2 * std::numbers::pi_v<float>;
         for (int ch = 0; ch != 2; ++ch)
         {
            auto& phase = _phase[ch];
            for (auto& s : _in_buf[ch])
            {
               s = _level * std::sin(phase);
               phase += turn * (ch == 0 ? f : f * _interval) / sps;
               if (phase > turn)
                  phase -= turn;
            }
         }

         clap_process_t proc{};
         proc.steady_time = _steady;
         proc.frames_count = block;
         proc.audio_inputs = &_in;
         proc.audio_inputs_count = 1;
         proc.audio_outputs = &_out;
         proc.audio_outputs_count = 1;
         proc.in_events = ev ? ev : no_events();
         proc.out_events = no_output_events();
         _status = _plugin->process(_plugin, &proc);
         REQUIRE(_status != CLAP_PROCESS_ERROR);
         _steady += block;

         auto append = [](auto& to, auto const& from)
         {
            to.insert(to.end(), from.begin(), from.end());
         };
         append(x, _in_buf[0]);
         append(y, _out_buf[0]);
         append(_right_x, _in_buf[1]);
         append(_right_y, _out_buf[1]);
      }

      clap_host_t             _host{};
      clap_plugin_t const*    _plugin = nullptr;
      std::vector<float>      _in_buf[2], _out_buf[2];
      std::vector<float>      _right_x, _right_y;
      float*                  _in_ch[2] = {};
      float*                  _out_ch[2] = {};
      clap_audio_buffer_t     _in{}, _out{};
      std::int64_t            _steady = 0;
      float                   _phase[2] = {};
      float                   _interval = 1.5f;
      float                   _level = 0.5f;
      clap_process_status     _status = CLAP_PROCESS_CONTINUE;
   };

   // The frequency of the last `n` samples of y, from its upward zero
   // crossings.
   float frequency(std::vector<float> const& y, std::size_t n)
   {
      std::size_t first = 0, last = 0, count = 0;
      for (std::size_t i = y.size() - n + 1; i != y.size(); ++i)
      {
         if (y[i - 1] < 0 && y[i] >= 0)
         {
            if (count++ == 0)
               first = i;
            last = i;
         }
      }
      REQUIRE(count > 2);
      return float(count - 1) * sps / float(last - first);
   }

   // A MIDI 1.0 pitch bend, 14 bits, channel 0.
   midi_events bend(std::uint16_t v)
   {
      return midi_events{0xE0, std::uint8_t(v & 0x7F), std::uint8_t(v >> 7)};
   }
}

TEST_CASE("At rest, the input passes through bit for bit")
{
   effect fx;
   std::vector<float> x, y;
   for (int i = 0; i != 40; ++i)
      fx.run(220.0f, nullptr, x, y);
   CHECK(x == y);
}

TEST_CASE("The bar at the top plays an octave up")
{
   effect fx;
   std::vector<float> x, y;
   auto top = bend(16383);
   fx.run(220.0f, &top._in, x, y);
   for (int i = 0; i != 80; ++i)
      fx.run(220.0f, nullptr, x, y);
   CHECK(frequency(y, sps / 2) == Approx(440.0f).epsilon(0.01));
}

TEST_CASE("The bar at the bottom plays an octave down")
{
   effect fx;
   std::vector<float> x, y;
   auto bottom = bend(0);
   fx.run(220.0f, &bottom._in, x, y);
   for (int i = 0; i != 80; ++i)
      fx.run(220.0f, nullptr, x, y);
   CHECK(frequency(y, sps / 2) == Approx(110.0f).epsilon(0.01));
}

TEST_CASE("Back at the center, the pitch returns")
{
   effect fx;
   std::vector<float> x, y;
   auto top = bend(16383);
   fx.run(220.0f, &top._in, x, y);
   for (int i = 0; i != 40; ++i)
      fx.run(220.0f, nullptr, x, y);
   auto center = bend(8192);
   fx.run(220.0f, &center._in, x, y);
   for (int i = 0; i != 80; ++i)
      fx.run(220.0f, nullptr, x, y);
   CHECK(frequency(y, sps / 2) == Approx(220.0f).epsilon(0.01));
}

TEST_CASE("The wheel at the top plays an octave up")
{
   effect fx;
   std::vector<float> x, y;
   param_events wheel{7, 1.0};               // Bend, its top
   fx.run(220.0f, &wheel._in, x, y);
   for (int i = 0; i != 80; ++i)
      fx.run(220.0f, nullptr, x, y);
   CHECK(frequency(y, sps / 2) == Approx(440.0f).epsilon(0.01));
}

TEST_CASE("It sleeps through a long silence, and keeps the bend")
{
   effect fx{2};
   std::vector<float> x, y;
   param_events wheel{7, 1.0};
   fx.run(220.0f, &wheel._in, x, y);
   for (int i = 0; i != 80; ++i)
      fx.run(220.0f, nullptr, x, y);

   // Awake for the four seconds the scope shows, and no longer than that
   // and the end of the note
   fx._level = 0.0f;
   int blocks = 0;
   while (fx._status != CLAP_PROCESS_SLEEP && blocks != 1000)
   {
      fx.run(220.0f, nullptr, x, y);
      ++blocks;
   }
   CHECK(blocks > int(4 * sps / block));
   CHECK(blocks < int(5 * sps / block));

   y.clear();
   for (int i = 0; i != 100; ++i)
      fx.run(220.0f, nullptr, x, y);
   CHECK(y == std::vector<float>(y.size(), 0.0f));

   // The next note plays the octave up at once
   fx._level = 0.5f;
   y.clear();
   for (int i = 0; i != 80; ++i)
      fx.run(220.0f, nullptr, x, y);
   CHECK(frequency(y, y.size() - sps / 10) == Approx(440.0f).epsilon(0.01));
}

TEST_CASE("With the wheel at rest, the host's bend plays")
{
   effect fx;
   std::vector<float> x, y;
   param_events wheel{7, 0.0};
   fx.run(220.0f, &wheel._in, x, y);
   auto bottom = bend(0);
   fx.run(220.0f, &bottom._in, x, y);
   for (int i = 0; i != 80; ++i)
      fx.run(220.0f, nullptr, x, y);
   CHECK(frequency(y, sps / 2) == Approx(110.0f).epsilon(0.01));
}

TEST_CASE("It runs in mono or in stereo, and in no other layout")
{
   effect fx{2};
   auto const* ports = static_cast<clap_plugin_audio_ports_t const*>(
      fx._plugin->get_extension(fx._plugin, CLAP_EXT_AUDIO_PORTS));
   auto channels = [&](bool is_input)
   {
      clap_audio_port_info_t info{};
      REQUIRE(ports->get(fx._plugin, 0, is_input, &info));
      return info.channel_count;
   };

   fx._plugin->stop_processing(fx._plugin);
   fx._plugin->deactivate(fx._plugin);
   CHECK(channels(true) == 2);
   CHECK(channels(false) == 2);

   CHECK(fx.ask(1, 1));
   CHECK(channels(true) == 1);
   CHECK(channels(false) == 1);

   // Refused, and the layout stays
   CHECK(!fx.ask(1, 2));
   CHECK(!fx.ask(2, 1));
   CHECK(!fx.ask(6, 6));
   CHECK(channels(true) == 1);
   CHECK(channels(false) == 1);

   CHECK(fx.ask(2, 2));
   REQUIRE(fx._plugin->activate(fx._plugin, sps, 1, block));
   REQUIRE(fx._plugin->start_processing(fx._plugin));
}

TEST_CASE("In stereo at rest, each channel passes through bit for bit")
{
   effect fx{2};
   std::vector<float> x, y;
   for (int i = 0; i != 40; ++i)
      fx.run(220.0f, nullptr, x, y);
   CHECK(x == y);
   CHECK(fx._right_x == fx._right_y);
}

TEST_CASE("In stereo, both channels bend")
{
   effect fx{2};
   std::vector<float> x, y;
   auto top = bend(16383);
   fx.run(220.0f, &top._in, x, y);
   for (int i = 0; i != 80; ++i)
      fx.run(220.0f, nullptr, x, y);
   CHECK(frequency(y, sps / 2) == Approx(440.0f).epsilon(0.01));
   CHECK(frequency(fx._right_y, sps / 2) == Approx(660.0f).epsilon(0.01));
}

TEST_CASE("The same sound on both channels stays the same on both")
{
   effect fx{2};
   fx._interval = 1.0f;
   std::vector<float> x, y;
   auto bottom = bend(0);
   fx.run(220.0f, &bottom._in, x, y);
   for (int i = 0; i != 80; ++i)
      fx.run(220.0f, nullptr, x, y);
   CHECK(frequency(y, sps / 2) == Approx(110.0f).epsilon(0.01));
   CHECK(y == fx._right_y);
}
