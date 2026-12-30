/*=============================================================================
   Copyright (c) 2019-2026 Joel de Guzman

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
// A built plugin, opened from its .clap file the way a host opens it.
// Q_PLUG_PRODUCTS is the folder the build puts the plugins in.
#if !defined(Q_PLUG_TEST_CLAP_FILE_HPP_DECEMBER_30_2026)
#define Q_PLUG_TEST_CLAP_FILE_HPP_DECEMBER_30_2026

#include <clap/clap.h>
#include <filesystem>
#include <string>

#if defined(_WIN32)
# if !defined(NOMINMAX)
#  define NOMINMAX
# endif
# include <windows.h>
#else
# include <dlfcn.h>
#endif

namespace q_plug_test
{
   // A built product, where QPlug puts it: in products, or products/CLAP
   // on Windows. The lookup validate.sh makes.
   inline std::string find_clap(char const* name)
   {
      std::string const dir = Q_PLUG_PRODUCTS;
      for (auto sub : {"/", "/CLAP/"})
      {
         auto path = dir + sub + name + ".clap";
         if (std::filesystem::exists(path))
            return path;
      }
      return {};
   }

   // The library inside a .clap: the file itself on Windows and Linux, the
   // binary inside the bundle on macOS.
   inline std::string binary(std::string const& clap)
   {
#if defined(__APPLE__)
      auto slash = clap.find_last_of('/');
      auto stem = clap.substr(slash + 1, clap.size() - slash - 1 - 5);
      return clap + "/Contents/MacOS/" + stem;
#else
      return clap;
#endif
   }

   inline void* load_library(std::string const& path)
   {
#if defined(_WIN32)
      return LoadLibraryA(path.c_str());
#else
      return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
   }

   inline void* symbol(void* lib, char const* name)
   {
#if defined(_WIN32)
      return reinterpret_cast<void*>(
         GetProcAddress(static_cast<HMODULE>(lib), name));
#else
      return dlsym(lib, name);
#endif
   }

   inline void unload_library(void* lib)
   {
#if defined(_WIN32)
      FreeLibrary(static_cast<HMODULE>(lib));
#else
      dlclose(lib);
#endif
   }

   ////////////////////////////////////////////////////////////////////////////
   // The library and its entry. `factory` is null if either is not there.
   ////////////////////////////////////////////////////////////////////////////
   struct clap_file
   {
      using factory_type = clap_plugin_factory_t;

      bool                          open(std::string const& path);
      void                          close();

      void*                         lib = nullptr;
      clap_plugin_entry_t const*    entry = nullptr;
      factory_type const*           factory = nullptr;
   };

   inline bool clap_file::open(std::string const& path)
   {
      lib = load_library(binary(path));
      if (!lib)
         return false;
      auto const* e = static_cast<clap_plugin_entry_t const*>(
         symbol(lib, "clap_entry"));
      if (!e || !e->init(path.c_str()))
         return false;

      entry = e;
      factory = static_cast<factory_type const*>(
         entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
      return factory && factory->get_plugin_count(factory) != 0;
   }

   inline void clap_file::close()
   {
      if (entry)
         entry->deinit();
      if (lib)
         unload_library(lib);
      *this = clap_file{};
   }
}

#endif
