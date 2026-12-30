/*=============================================================================
   Copyright (c) 2019-2026 Joel de Guzman

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
// A host for tests: it opens a built .clap, puts the plugin on a track, and
// plays audio through it. It keeps to CLAP's rules, but takes the liberties
// DAWs take: blocks of any size, one buffer for input and output, buffers
// full of old sound, state read a few bytes at a time, and no calls at all
// for a while.
#if !defined(Q_PLUG_TEST_AWKWARD_HOST_HPP_DECEMBER_30_2026)
#define Q_PLUG_TEST_AWKWARD_HOST_HPP_DECEMBER_30_2026

#include <infra/catch.hpp>
#include "clap_file.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace q_plug_test
{
   using samples = std::vector<float>;
   using audio = std::vector<samples>;       // one per channel

   // A parameter's value, from a frame of the audio it is played with.
   struct change
   {
      std::size_t             frame;
      clap_id                 id;
      double                  value;
   };

   using changes = std::vector<change>;

   struct track_setup
   {
      double                     sps = 48000;
      std::uint32_t              channels = 1;
      std::vector<std::uint32_t> blocks = {512};   // taken in turn
      bool                       in_place = false;
      std::string                state;            // loaded before it plays
      changes                    settings;         // set before it plays
   };

   ////////////////////////////////////////////////////////////////////////////
   // A plugin on a track
   ////////////////////////////////////////////////////////////////////////////
   class track
   {
   public:

                              track(char const* name, track_setup setup = {});
                              track(track const&) = delete;
                              ~track();

      track&                  operator=(track const&) = delete;

      audio                   play(audio const& in, changes const& ch = {});
      void                    pass(double seconds);   // without a call
      void                    set(changes const& ch); // while stopped
      void                    reset();
      void                    restart(double sps);

      std::string             save();
      double                  value(clap_id id);
      bool                    asleep() const;

   private:

      void                    start();
      void                    stop();
      bool                    layout(std::uint32_t channels);
      void                    load(std::string const& state);
      void                    process(std::uint32_t frames
                               , clap_input_events_t const& events);

                              template <typename T>
      T const*                extension(char const* id);

      // Past the end of each buffer, to catch a plugin that writes there
      static constexpr float  fence = 1234.5f;
      static constexpr std::size_t fence_size = 16;

      track_setup             _setup;
      clap_file               _file;
      clap_host_t             _host{};
      clap_plugin_t const*    _plugin = nullptr;
      audio                   _in, _out;
      std::int64_t            _now = 0;
      std::size_t             _turn = 0;        // in _setup.blocks
      clap_process_status     _status = CLAP_PROCESS_CONTINUE;
      bool                    _callback = false;
   };

   ////////////////////////////////////////////////////////////////////////////
   // The changes that fall within one block, as CLAP events
   ////////////////////////////////////////////////////////////////////////////
   struct event_list
   {
                              event_list(changes const& ch
                               , std::size_t start, std::size_t frames);

      std::vector<clap_event_param_value_t> events;
      clap_input_events_t     list{};
   };

   inline event_list::event_list(
      changes const& ch, std::size_t start, std::size_t frames)
   {
      for (auto const& c : ch)
      {
         if (c.frame < start || c.frame >= start + frames)
            continue;
         clap_event_param_value_t ev{};
         ev.header.size = sizeof(ev);
         ev.header.time = std::uint32_t(c.frame - start);
         ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
         ev.header.type = CLAP_EVENT_PARAM_VALUE;
         ev.param_id = c.id;
         ev.value = c.value;
         ev.note_id = ev.port_index = ev.channel = ev.key = -1;
         events.push_back(ev);
      }

      list.ctx = &events;
      list.size = [](clap_input_events_t const* l)
      {
         return std::uint32_t(
            static_cast<decltype(events) const*>(l->ctx)->size());
      };
      list.get = [](clap_input_events_t const* l, std::uint32_t i)
      {
         return &(*static_cast<decltype(events) const*>(l->ctx))[i].header;
      };
   }

   inline clap_output_events_t const* discard()
   {
      static clap_output_events_t const out =
      {
         nullptr
       , [](clap_output_events_t const*, clap_event_header_t const*)
         {
            return true;
         }
      };
      return &out;
   }

   ////////////////////////////////////////////////////////////////////////////
   // Inline implementation
   ////////////////////////////////////////////////////////////////////////////
   inline track::track(char const* name, track_setup setup)
    : _setup(std::move(setup))
   {
      auto const path = find_clap(name);
      INFO(name);
      REQUIRE(!path.empty());
      REQUIRE(_file.open(path));

      _host.clap_version = CLAP_VERSION;
      _host.host_data = this;
      _host.name = "q_plug awkward host";
      _host.vendor = "QPlug";
      _host.url = "";
      _host.version = "1.0";
      _host.get_extension = [](clap_host_t const*, char const*)
         -> void const* { return nullptr; };
      _host.request_restart = [](clap_host_t const*) {};
      _host.request_process = [](clap_host_t const*) {};
      _host.request_callback = [](clap_host_t const* h)
      {
         static_cast<track*>(h->host_data)->_callback = true;
      };

      auto const* f = _file.factory;
      auto const* desc = f->get_plugin_descriptor(f, 0);
      _plugin = f->create_plugin(f, &_host, desc->id);
      REQUIRE(_plugin != nullptr);
      REQUIRE(_plugin->init(_plugin));
      REQUIRE(layout(_setup.channels));

      if (!_setup.state.empty())
         load(_setup.state);
      set(_setup.settings);
      start();
   }

   inline track::~track()
   {
      if (_plugin)
      {
         stop();
         _plugin->destroy(_plugin);
      }
      _file.close();
   }

   template <typename T>
   inline T const* track::extension(char const* id)
   {
      return static_cast<T const*>(_plugin->get_extension(_plugin, id));
   }

   // The plugin as it comes, or in the layout asked of it. A host with a
   // stereo track that cannot have stereo plays one channel only.
   inline bool track::layout(std::uint32_t channels)
   {
      auto const* ports =
         extension<clap_plugin_audio_ports_t>(CLAP_EXT_AUDIO_PORTS);
      auto const* config = extension<clap_plugin_configurable_audio_ports_t>(
         CLAP_EXT_CONFIGURABLE_AUDIO_PORTS);
      REQUIRE(ports != nullptr);

      auto const count = [&](bool is_input)
      {
         clap_audio_port_info_t info{};
         REQUIRE(ports->get(_plugin, 0, is_input, &info));
         return info.channel_count;
      };

      if (config && count(true) != channels)
      {
         clap_audio_port_configuration_request_t const ask[] =
         {
            {true, 0, channels, nullptr, nullptr}
          , {false, 0, channels, nullptr, nullptr}
         };
         config->apply_configuration(_plugin, ask, 2);
      }
      return count(true) == channels && count(false) == channels;
   }

   inline void track::start()
   {
      auto const& b = _setup.blocks;
      auto const most = *std::max_element(b.begin(), b.end());
      REQUIRE(_plugin->activate(_plugin, _setup.sps, 1, most));
      REQUIRE(_plugin->start_processing(_plugin));

      _in.assign(_setup.channels, samples(most + fence_size));
      _out = _in;
      _status = CLAP_PROCESS_CONTINUE;
   }

   inline void track::stop()
   {
      _plugin->stop_processing(_plugin);
      _plugin->deactivate(_plugin);
   }

   inline void track::restart(double sps)
   {
      stop();
      _setup.sps = sps;
      start();
   }

   inline void track::reset()
   {
      _plugin->reset(_plugin);
   }

   inline void track::pass(double seconds)
   {
      _now += std::int64_t(seconds * _setup.sps);
   }

   inline bool track::asleep() const
   {
      return _status == CLAP_PROCESS_SLEEP;
   }

   inline void track::set(changes const& ch)
   {
      auto const* params =
         extension<clap_plugin_params_t>(CLAP_EXT_PARAMS);
      REQUIRE(params != nullptr);
      event_list const events{ch, 0, 1};
      params->flush(_plugin, &events.list, discard());
   }

   inline double track::value(clap_id id)
   {
      auto const* params =
         extension<clap_plugin_params_t>(CLAP_EXT_PARAMS);
      double v = 0;
      REQUIRE(params != nullptr);
      REQUIRE(params->get_value(_plugin, id, &v));
      return v;
   }

   // A stream may take or give fewer bytes than it is asked for: here,
   // seven at most.
   inline std::string track::save()
   {
      auto const* state = extension<clap_plugin_state_t>(CLAP_EXT_STATE);
      REQUIRE(state != nullptr);

      std::string to;
      clap_ostream_t out{};
      out.ctx = &to;
      out.write = [](clap_ostream_t const* s, void const* from
       , std::uint64_t size) -> std::int64_t
      {
         auto const n = std::min<std::uint64_t>(size, 7);
         static_cast<std::string*>(s->ctx)->append(
            static_cast<char const*>(from), std::size_t(n));
         return std::int64_t(n);
      };
      REQUIRE(state->save(_plugin, &out));
      return to;
   }

   inline void track::load(std::string const& from)
   {
      auto const* state = extension<clap_plugin_state_t>(CLAP_EXT_STATE);
      REQUIRE(state != nullptr);

      auto rest = from;
      clap_istream_t in{};
      in.ctx = &rest;
      in.read = [](clap_istream_t const* s, void* to
       , std::uint64_t size) -> std::int64_t
      {
         auto& left = *static_cast<std::string*>(s->ctx);
         auto const n = std::min<std::uint64_t>({size, 7, left.size()});
         std::memcpy(to, left.data(), std::size_t(n));
         left.erase(0, std::size_t(n));
         return std::int64_t(n);
      };
      REQUIRE(state->load(_plugin, &in));
   }

   // One call, on what is in _in. The output starts out full of the fence's
   // value, so a sample the plugin leaves alone shows.
   inline void track::process(
      std::uint32_t frames, clap_input_events_t const& events)
   {
      std::vector<float*> in, out;
      for (std::size_t c = 0; c != _in.size(); ++c)
      {
         std::fill(_out[c].begin(), _out[c].end(), fence);
         in.push_back(_in[c].data());
         out.push_back(_setup.in_place ? in[c] : _out[c].data());
      }

      auto const count = std::uint32_t(in.size());
      clap_audio_buffer_t const from{in.data(), nullptr, count, 0, 0};
      clap_audio_buffer_t to{out.data(), nullptr, count, 0, 0};

      clap_process_t proc{};
      proc.steady_time = _now;
      proc.frames_count = frames;
      proc.audio_inputs = &from;
      proc.audio_inputs_count = 1;
      proc.audio_outputs = &to;
      proc.audio_outputs_count = 1;
      proc.in_events = &events;
      proc.out_events = discard();
      _status = _plugin->process(_plugin, &proc);
      REQUIRE(_status != CLAP_PROCESS_ERROR);

      _now += frames;
      if (_callback)
      {
         _callback = false;
         _plugin->on_main_thread(_plugin);
      }
   }

   // Audio through the plugin, block by block. Whatever else a test looks
   // for, what comes out is finite, and nothing is written out of bounds.
   inline audio track::play(audio const& in, changes const& ch)
   {
      REQUIRE(in.size() == _in.size());
      auto const length = in[0].size();
      audio result(in.size());
      bool finite = true, within = true, kept = true;

      for (std::size_t start = 0; start < length;)
      {
         auto const size = _setup.blocks[_turn++ % _setup.blocks.size()];
         auto const n = std::min<std::size_t>(size, length - start);
         for (std::size_t c = 0; c != in.size(); ++c)
         {
            std::fill(_in[c].begin(), _in[c].end(), fence);
            std::copy_n(in[c].begin() + start, n, _in[c].begin());
         }

         event_list const events{ch, start, n};
         process(std::uint32_t(n), events.list);

         for (std::size_t c = 0; c != in.size(); ++c)
         {
            auto const& out = _setup.in_place ? _in[c] : _out[c];
            auto const end = out.begin() + n;
            finite = finite && std::all_of(out.begin(), end
             , [](float s) { return std::isfinite(s); });
            within = within && std::all_of(end, out.end()
             , [](float s) { return s == fence; });
            kept = kept && (_setup.in_place
             || std::equal(_in[c].begin(), _in[c].begin() + n
                , in[c].begin() + start));
            result[c].insert(result[c].end(), out.begin(), end);
         }
         start += n;
      }

      CHECK(finite);
      CHECK(within);
      CHECK(kept);
      return result;
   }
}

#endif
