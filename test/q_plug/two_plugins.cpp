/*=============================================================================
   Copyright (c) 2019-2026 Joel de Guzman

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
// Two different plugins in one host, as a DAW chains them: each built
// product loaded from its .clap, an instance of each made, and both editors
// open at once in windows of the host's. Each plugin carries its own copy of
// Elements and Artist, so anything one copy keeps for the whole process (a
// window class, a factory) can collide with the other's, or outlive its
// library. Then both are unloaded, and one is loaded again, as a host does
// when a project is closed and reopened. A failure here can be a hang (a
// message box) or a crash at unload, so ctest gives the test a timeout.
// Without a desktop, Q_PLUG_SKIP_GUI_TESTS makes ctest report it skipped.
#define CATCH_CONFIG_RUNNER
#include <infra/catch.hpp>
#include <clap/clap.h>
#include "clap_file.hpp"
#include "host_window.hpp"

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace q_plug_test;

namespace
{
   struct plugin
   {
      std::string                         path;
      clap_file                           file;
      clap_plugin_t const*                plug = nullptr;
      clap_plugin_gui_t const*            gui = nullptr;
      clap_plugin_timer_support_t const*  timer = nullptr;
      clap_host_t                         host{};
      clap_id                             timer_id = CLAP_INVALID_ID;
      clap_window_t                       window{};
   };

   // The host's timer, which a plugin's editor uses where the window
   // system has no thread of its own to deliver its events (X11).
   clap_host_timer_support_t const host_timer =
   {
      [](clap_host_t const* h, std::uint32_t, clap_id* id) -> bool
      {
         auto p = static_cast<plugin*>(h->host_data);
         p->timer_id = 1;
         *id = p->timer_id;
         return true;
      },
      [](clap_host_t const* h, clap_id) -> bool
      {
         static_cast<plugin*>(h->host_data)->timer_id = CLAP_INVALID_ID;
         return true;
      }
   };

   bool load(plugin& p)
   {
      if (!p.file.open(p.path))
         return false;
      auto factory = p.file.factory;
      auto desc = factory->get_plugin_descriptor(factory, 0);

      p.host.clap_version = CLAP_VERSION;
      p.host.host_data = &p;
      p.host.name = "q_plug two plugins test";
      p.host.vendor = "QPlug";
      p.host.url = "";
      p.host.version = "1.0";
      p.host.get_extension = [](clap_host_t const*, char const* id)
         -> void const*
      {
         if (!std::strcmp(id, CLAP_EXT_TIMER_SUPPORT))
            return &host_timer;
         return nullptr;
      };
      p.host.request_restart = [](clap_host_t const*) {};
      p.host.request_process = [](clap_host_t const*) {};
      p.host.request_callback = [](clap_host_t const*) {};

      p.plug = factory->create_plugin(factory, &p.host, desc->id);
      if (!p.plug || !p.plug->init(p.plug))
         return false;
      p.gui = static_cast<clap_plugin_gui_t const*>(
         p.plug->get_extension(p.plug, CLAP_EXT_GUI));
      p.timer = static_cast<clap_plugin_timer_support_t const*>(
         p.plug->get_extension(p.plug, CLAP_EXT_TIMER_SUPPORT));
      return p.gui != nullptr;
   }

   bool open_editor(plugin& p)
   {
      if (!p.gui->create(p.plug, window_api(), false))
         return false;
      std::uint32_t w = 0, h = 0;
      if (!p.gui->get_size(p.plug, &w, &h) || w == 0 || h == 0)
         return false;
      p.window = open_window(int(w), int(h));
      return p.gui->set_parent(p.plug, &p.window)
         && p.gui->show(p.plug);
   }

   void close_editor(plugin& p)
   {
      p.gui->hide(p.plug);
      p.gui->destroy(p.plug);
      close_window(p.window);
   }

   void unload(plugin& p)
   {
      if (p.plug)
         p.plug->destroy(p.plug);
      p.file.close();
      p = plugin{p.path};
   }

   // Events for the windows, and the timer ticks the editors asked for.
   void run(std::vector<plugin*> const& ps, int ms)
   {
      for (int t = 0; t < ms; t += 16)
      {
         run_events(16);
         for (auto p : ps)
            if (p->timer && p->timer_id != CLAP_INVALID_ID)
               p->timer->on_timer(p->plug, p->timer_id);
      }
   }
}

TEST_CASE("Two different plugins open their editors in one host")
{
   plugin gain{find_clap("QPlug Gain")};
   plugin dexter{find_clap("Dexter")};
   REQUIRE(!gain.path.empty());
   REQUIRE(!dexter.path.empty());

   REQUIRE(load(gain));
   REQUIRE(load(dexter));

   REQUIRE(open_editor(gain));
   REQUIRE(open_editor(dexter));
   run({&gain, &dexter}, 500);

   close_editor(dexter);
   close_editor(gain);
   run({&gain, &dexter}, 100);

   unload(dexter);
   unload(gain);

   // Loaded again after it was unloaded, as when a project is reopened:
   // whatever the first load left registered must not be in the way.
   REQUIRE(load(gain));
   REQUIRE(open_editor(gain));
   run({&gain}, 300);
   close_editor(gain);
   unload(gain);
}

int main(int argc, char* argv[])
{
   // ctest reports this exit code as skipped (SKIP_RETURN_CODE)
   if (auto skip = std::getenv("Q_PLUG_SKIP_GUI_TESTS"); skip && *skip)
      return 77;
   return Catch::Session().run(argc, argv);
}
