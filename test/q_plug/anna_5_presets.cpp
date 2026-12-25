/*=============================================================================
   Copyright (c) 2019-2026 Joel de Guzman

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
// Stage 5 of the synth. What it adds is presets: named states, the
// factory ones shipped beside the plugin as JSON. The file is a resource
// and nothing in the build reads it, so a typo in a name or a value out
// of a parameter's range would only show as a preset that quietly does
// nothing. These check it against the parameters the plugin advertises.
#define CATCH_CONFIG_MAIN
#include "plugin_harness.hpp"
#include "anna_controller.hpp"
#include <nlohmann/json.hpp>
#include <artist/resources.hpp>
#include <q_plug/presenter.hpp>
#include <elements.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace
{
   using json = nlohmann::json;

   json read_factory_presets()
   {
      std::ifstream in(Q_PLUG_ANNA_5_PRESETS);
      REQUIRE(in.good());
      auto j = json::parse(in, nullptr, false);
      REQUIRE(!j.is_discarded());
      return j;
   }

   // What the plugin says its parameters are, by id, straight from the
   // params extension the host reads.
   struct param_info
   {
      std::string name;
      double      min;
      double      max;
   };

   std::map<clap_id, param_info> advertised(instance& synth)
   {
      auto const* ext = static_cast<clap_plugin_params_t const*>(
         synth._plugin->get_extension(synth._plugin, CLAP_EXT_PARAMS));
      REQUIRE(ext != nullptr);

      std::map<clap_id, param_info> params;
      auto const count = ext->count(synth._plugin);
      for (std::uint32_t i = 0; i != count; ++i)
      {
         clap_param_info_t info{};
         REQUIRE(ext->get_info(synth._plugin, i, &info));
         params[info.id] = {info.name, info.min_value, info.max_value};
      }
      return params;
   }
}

TEST_CASE("The factory presets file is a JSON object of named states")
{
   auto const j = read_factory_presets();
   CHECK(j.is_object());
   CHECK(j.size() >= 2);
   for (auto const& [name, state] : j.items())
   {
      CHECK_FALSE(name.empty());
      CHECK(state.is_object());
   }
}

TEST_CASE("Every factory preset is this plugin's own state")
{
   instance synth;
   auto const* desc = synth._plugin->desc;
   REQUIRE(desc != nullptr);

   auto const j = read_factory_presets();
   for (auto const& [name, state] : j.items())
   {
      INFO("preset " << name);
      CHECK(state.value("plugin", "") == std::string(desc->id));
      CHECK(state.value("version", std::uint32_t(0)) > 0);
      CHECK(state.contains("params"));
      CHECK(state["params"].is_array());
   }
}

TEST_CASE("Every factory preset names only real parameters, in range")
{
   instance synth;
   auto const params = advertised(synth);
   REQUIRE(!params.empty());

   auto const j = read_factory_presets();
   for (auto const& [name, state] : j.items())
   {
      for (auto const& e : state["params"])
      {
         auto const id = e["id"].get<clap_id>();
         INFO("preset " << name << ", parameter " << id);

         auto const i = params.find(id);
         REQUIRE(i != params.end());
         CHECK(e["name"].get<std::string>() == i->second.name);

         auto const value = e["value"].get<double>();
         CHECK(value >= i->second.min);
         CHECK(value <= i->second.max);
      }
   }
}

TEST_CASE("Every factory preset carries every parameter")
{
   // A state the plugin loads takes its default for anything the state
   // does not carry, so a factory preset that leaves one out is a preset
   // whose sound depends on what was loaded before it.
   instance synth;
   auto const params = advertised(synth);

   auto const j = read_factory_presets();
   for (auto const& [name, state] : j.items())
   {
      INFO("preset " << name);
      std::map<clap_id, bool> seen;
      for (auto const& e : state["params"])
         seen[e["id"].get<clap_id>()] = true;
      CHECK(seen.size() == params.size());
      for (auto const& [id, info] : params)
      {
         INFO("parameter " << info.name);
         CHECK(seen.count(id) == 1);
      }
   }
}

TEST_CASE("Every factory preset is a sound")
{
   // Sent in as the host would send them, every preset's values make a
   // note that can be heard: no preset is silent by accident.
   auto const j = read_factory_presets();
   for (auto const& [name, state] : j.items())
   {
      INFO("preset " << name);
      instance synth;
      for (auto const& e : state["params"])
      {
         param_events set{
            e["id"].get<clap_id>(), e["value"].get<double>()};
         synth.run(&set._in);
      }

      note_events on{69, 0, true};
      synth.run(&on._in);

      float peak = 0.0f;
      for (int i = 0; i != 20; ++i)
         peak = std::max(peak, synth.run(nullptr));
      CHECK(peak > 0.01f);
   }
}

///////////////////////////////////////////////////////////////////////////////
// The preset the panel shows is part of the state, so a session comes back
// showing the preset it was saved with, edited or not. A controller with
// parameters to move needs standing up the way a plugin does it.
///////////////////////////////////////////////////////////////////////////////
namespace
{
   struct no_sink : cycfi::q_plug::edit_sink
   {
      void begin_edit(int) override {}
      void edit_parameter(int, double) override {}
      void end_edit(int) override {}
   };

   struct live_controller : anna_controller
   {
      live_controller() { init(_sink); }
      no_sink _sink;
   };
}

TEST_CASE("A fresh controller shows no preset")
{
   anna_controller ctl;
   CHECK(ctl.preset_name().empty());
   CHECK(!ctl.preset_edited());
}

TEST_CASE("The preset name and its edited flag ride in the state")
{
   anna_controller a;
   a.preset_name("Strings");
   a.preset_edited(true);

   anna_controller b;
   REQUIRE(b.state(a.state()));
   CHECK(b.preset_name() == "Strings");
   CHECK(b.preset_edited());
}

TEST_CASE("A state saved before presets loads with none")
{
   anna_controller a;
   auto j = a.state();
   j.erase("preset");

   anna_controller b;
   b.preset_name("Lead");
   b.preset_edited(true);
   REQUIRE(b.state(j));
   CHECK(b.preset_name().empty());
   CHECK(!b.preset_edited());
}

TEST_CASE("Any parameter moving marks the preset edited")
{
   live_controller ctl;
   ctl.preset_name("Brass");
   CHECK(!ctl.preset_edited());
   ctl.set_parameter(0, 0.5);
   CHECK(ctl.preset_edited());
}

TEST_CASE("Loading a preset names it, unedited")
{
   live_controller a;
   a.set_parameter(0, 0.5);
   REQUIRE(a.save_preset("q_plug test name"));

   live_controller b;
   b.preset_name("Something else");
   b.set_parameter(0, 0.7);
   REQUIRE(b.load_preset("q_plug test name"));
   CHECK(b.preset_name() == "q_plug test name");
   CHECK(!b.preset_edited());

   REQUIRE(b.delete_preset("q_plug test name"));
}

TEST_CASE("A factory name is refused, and the factory preset stands")
{
   // A controller finds the factory presets among the plugin's resources,
   // which a test binary has none of, so the file is put on the search
   // path where it lies in the source tree.
   cycfi::artist::add_search_path(
      cycfi::fs::path{Q_PLUG_ANNA_5_PRESETS}.parent_path());

   // Saved over, the user's preset would be the one that loaded while
   // the list still called the name factory, and the editor would not
   // delete it. The name stays the plugin's.
   live_controller ctl;
   auto const names = ctl.preset_names();
   REQUIRE(!names.empty());
   auto const& factory = names.front();
   REQUIRE(ctl.is_factory_preset(factory));

   REQUIRE(ctl.load_preset(factory));
   auto const original = ctl.get_parameter(0);

   ctl.set_parameter(0, original + 0.1);
   CHECK(!ctl.save_preset(factory));

   // Nothing was written, so the name still loads what the plugin ships.
   live_controller other;
   REQUIRE(other.load_preset(factory));
   CHECK(other.get_parameter(0) == original);

   // The list did not grow a second entry for it either.
   CHECK(other.preset_names() == names);
}

namespace
{
   void set_env(char const* name, std::optional<std::string> const& value)
   {
#if defined(_WIN32)
      _putenv_s(name, value? value->c_str() : "");
#else
      if (value)
         setenv(name, value->c_str(), 1);
      else
         unsetenv(name);
#endif
   }

   // The user's presets go under dir while this lives, wherever the
   // platform looks for them, and back where they were after.
   struct user_dir_override
   {
      explicit user_dir_override(std::filesystem::path const& dir)
      {
         for (auto name : names)
         {
            std::optional<std::string> was;
            if (auto const v = std::getenv(name))
               was = v;
            _saved.push_back(was);
            set_env(name, dir.string());
         }
      }

      ~user_dir_override()
      {
         for (std::size_t i = 0; i != std::size(names); ++i)
            set_env(names[i], _saved[i]);
      }

      static constexpr char const* names[] =
         {"HOME", "XDG_CONFIG_HOME", "APPDATA"};
      std::vector<std::optional<std::string>> _saved;
   };
}

TEST_CASE("A failed write leaves the presets as they were")
{
   namespace fs = std::filesystem;
   auto const dir = fs::temp_directory_path() / "q_plug_failed_write";
   fs::remove_all(dir);
   fs::create_directories(dir);
   user_dir_override override_{dir};

   live_controller ctl;
   REQUIRE(ctl.save_preset("q_plug test kept"));

   // A directory where the file was: the next write cannot open it.
   fs::path file;
   for (auto const& e : fs::recursive_directory_iterator(dir))
   {
      if (e.path().filename() == "presets.json")
         file = e.path();
   }
   REQUIRE(!file.empty());
   fs::remove(file);
   fs::create_directory(file);

   auto const names = ctl.preset_names();

   CHECK(!ctl.save_preset("q_plug test lost"));
   CHECK(!ctl.has_preset("q_plug test lost"));

   CHECK(!ctl.add_presets({{"q_plug test added", ctl.state()}}));
   CHECK(!ctl.has_preset("q_plug test added"));

   CHECK(!ctl.delete_preset("q_plug test kept"));
   CHECK(ctl.has_preset("q_plug test kept"));

   CHECK(ctl.preset_names() == names);

   // The temporary file that could not take the file's place is gone.
   auto tmp = file;
   tmp += ".tmp";
   CHECK(!fs::exists(tmp));

   fs::remove_all(dir);
}

namespace
{
   std::string read_file(std::filesystem::path const& file)
   {
      std::ifstream in(file, std::ios::binary);
      return {std::istreambuf_iterator<char>(in), {}};
   }
}

TEST_CASE("A preset write replaces the user's file whole, or not at all")
{
   namespace fs = std::filesystem;
   auto const dir = fs::temp_directory_path() / "q_plug_whole_write";
   fs::remove_all(dir);
   fs::create_directories(dir);
   user_dir_override override_{dir};

   live_controller ctl;
   REQUIRE(ctl.save_preset("q_plug test first"));

   fs::path file;
   for (auto const& e : fs::recursive_directory_iterator(dir))
   {
      if (e.path().filename() == "presets.json")
         file = e.path();
   }
   REQUIRE(!file.empty());
   auto tmp = file;
   tmp += ".tmp";

   SECTION("A write that succeeds leaves the new file and nothing else")
   {
      REQUIRE(ctl.save_preset("q_plug test second"));
      CHECK(!fs::exists(tmp));

      auto const j = nlohmann::json::parse(read_file(file), nullptr, false);
      REQUIRE(j.is_object());
      CHECK(j.contains("q_plug test first"));
      CHECK(j.contains("q_plug test second"));
   }

   SECTION("A write that fails leaves the old file and the presets")
   {
      // A directory, not empty, where the temporary file goes: the write
      // cannot open it.
      fs::create_directories(tmp / "blocked");
      auto const before = read_file(file);
      auto const names = ctl.preset_names();

      CHECK(!ctl.save_preset("q_plug test second"));
      CHECK(!ctl.has_preset("q_plug test second"));
      CHECK(ctl.preset_names() == names);
      CHECK(read_file(file) == before);
   }

   fs::remove_all(dir);
}

///////////////////////////////////////////////////////////////////////////////
// The preset section of the main menu. The items are built without a
// view, so a presenter stands up on a controller alone and the list can
// be read back.
///////////////////////////////////////////////////////////////////////////////
namespace
{
   struct test_presenter : cycfi::q_plug::presenter
   {
      using presenter::presenter;
      using presenter::menu;
      using presenter::preset_menu_items;
   };

   // The items in order, as what carries their enabled state and click.
   std::vector<cycfi::elements::basic_menu_item_element*>
   preset_items(test_presenter& p, test_presenter::menu& items)
   {
      p.preset_menu_items(items);
      std::vector<cycfi::elements::basic_menu_item_element*> out;
      for (auto& e : items)
         out.push_back(
            dynamic_cast<cycfi::elements::basic_menu_item_element*>(e.get()));
      return out;
   }
}

// Zoom steps to the next 10% each way, and stops at 75% and 150%: from
// 75%, Zoom In is 80%, not the 90% a float step took it to.
TEST_CASE("Zoom steps by 10% to each end and back")
{
   live_controller ctl;
   test_presenter p{ctl};
   p.actual_size();
   CHECK(ctl.view_scale() == 1.0f);

   std::vector<float> got;
   for (int i = 0; i != 4; ++i)
   {
      p.zoom_out();
      got.push_back(ctl.view_scale());
   }
   CHECK(got == std::vector<float>{0.9f, 0.8f, 0.75f, 0.75f});

   got.clear();
   for (int i = 0; i != 9; ++i)
   {
      p.zoom_in();
      got.push_back(ctl.view_scale());
   }
   CHECK(got == std::vector<float>{
      0.8f, 0.9f, 1.0f, 1.1f, 1.2f, 1.3f, 1.4f, 1.5f, 1.5f});
}

TEST_CASE("A scale between stops lands on the nearest one")
{
   live_controller ctl;
   test_presenter p{ctl};
   p.zoom(0.87f);
   CHECK(ctl.view_scale() == 0.9f);
   p.zoom(0.3f);
   CHECK(ctl.view_scale() == 0.75f);
   p.zoom(9.0f);
   CHECK(ctl.view_scale() == 1.5f);
}

TEST_CASE("The preset section is Save, Save As and Delete")
{
   live_controller ctl;
   test_presenter p{ctl};
   test_presenter::menu items;

   auto const got = preset_items(p, items);
   REQUIRE(got.size() == 3);
   for (auto* item : got)
      REQUIRE(item != nullptr);
}

TEST_CASE("Save Preset is off with no preset, a factory one, or nothing moved")
{
   cycfi::artist::add_search_path(
      cycfi::fs::path{Q_PLUG_ANNA_5_PRESETS}.parent_path());

   live_controller ctl;
   test_presenter p{ctl};
   test_presenter::menu items;
   auto const got = preset_items(p, items);
   auto* save = got[0];

   // Nothing named: nothing to write to.
   CHECK(ctl.preset_name().empty());
   CHECK(!save->is_enabled());

   // A factory preset is not the user's to write over, moved or not.
   auto const factory = ctl.preset_names().front();
   REQUIRE(ctl.is_factory_preset(factory));
   ctl.preset_name(factory);
   ctl.set_parameter(0, 0.3);
   REQUIRE(ctl.preset_edited());
   CHECK(!save->is_enabled());

   // The user's own, but naming it leaves it unedited: nothing to write.
   ctl.preset_name("q_plug test save");
   REQUIRE(!ctl.preset_edited());
   CHECK(!save->is_enabled());

   // Moved since, and it is on.
   ctl.set_parameter(0, 0.31);
   CHECK(save->is_enabled());
}

TEST_CASE("Save Preset writes the preset shown and clears the edited mark")
{
   live_controller ctl;
   test_presenter p{ctl};
   test_presenter::menu items;
   auto const got = preset_items(p, items);
   auto* save = got[0];

   ctl.preset_name("q_plug test save");
   ctl.set_parameter(0, 0.42);
   REQUIRE(ctl.preset_edited());
   REQUIRE(save->is_enabled());

   save->on_click();

   CHECK(ctl.preset_name() == "q_plug test save");
   CHECK(!ctl.preset_edited());

   // It is on disk, and it is what was showing when Save was clicked.
   live_controller other;
   REQUIRE(other.load_preset("q_plug test save"));
   CHECK(other.get_parameter(0) == 0.42);

   REQUIRE(other.delete_preset("q_plug test save"));
}

TEST_CASE("Naming a preset does not mark it edited, and clearing forgets it")
{
   anna_controller ctl;
   ctl.preset_edited(true);
   ctl.preset_name("Organ");
   CHECK(!ctl.preset_edited());

   ctl.preset_edited(true);
   ctl.preset_name("");
   CHECK(ctl.preset_name().empty());
   CHECK(!ctl.preset_edited());
}

///////////////////////////////////////////////////////////////////////////////
// The editor's zoom is the plugin's, not the preset's: it rides in the
// state a session keeps and stays out of the state a preset holds.
///////////////////////////////////////////////////////////////////////////////
TEST_CASE("The view scale rides in the state")
{
   anna_controller a;
   a.view_scale(1.3f);

   anna_controller b;
   REQUIRE(b.state(a.state()));
   CHECK(b.view_scale() == 1.3f);
}

TEST_CASE("A state without a view scale leaves the zoom alone")
{
   anna_controller a;
   auto j = a.state();
   j.erase("view");

   anna_controller b;
   b.view_scale(1.5f);
   REQUIRE(b.state(j));
   CHECK(b.view_scale() == 1.5f);
}

TEST_CASE("A preset carries no view scale, so loading one does not zoom")
{
   // Saved through the user preset file, which lands in the user's own
   // directory; the name is one no one would keep.
   anna_controller a;
   a.view_scale(1.7f);
   REQUIRE(a.save_preset("q_plug test zoom"));

   anna_controller b;
   b.view_scale(0.8f);
   REQUIRE(b.load_preset("q_plug test zoom"));
   CHECK(b.view_scale() == 0.8f);

   REQUIRE(b.delete_preset("q_plug test zoom"));
}
