/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#include <q_plug/plugin.hpp>
#include "waveguide_live_processor.hpp"
#include "waveguide_live_controller.hpp"
#include "waveguide_live_presenter.hpp"

namespace cycfi::q_plug
{
   controller_ptr make_controller()
   {
      return std::make_unique<waveguide_live_controller>();
   }

   processor_ptr make_processor(controller& ctl)
   {
      return std::make_unique<waveguide_live_processor>(
         static_cast<waveguide_live_controller&>(ctl));
   }

   presenter_ptr make_presenter(controller& ctl)
   {
      return std::make_unique<waveguide_live_presenter>(
         static_cast<waveguide_live_controller&>(ctl));
   }

   plugin_info const& info()
   {
      static char const* const features[] =
      {
         "instrument",
         "synthesizer",
         "stereo",
         nullptr
      };

      static plugin_info const i =
      {
         "com.qplug.waveguide_live",    // id
         "Waveguide Live",              // name
         "QPlug",                       // vendor
         "",                            // url
         "",                            // manual_url
         "",                            // support_url
         "0.1.0",                       // version
         "Waveguide strings looping an Ascend clip, their knobs live",
         features,
         {760, 346},                    // view size
         1                              // state version
      };
      return i;
   }
}
