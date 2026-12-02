/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#include "waveguide_live_controller.hpp"
#include <cmath>

using parameter_list = waveguide_live_controller::parameter_list;
using namespace cycfi::q::literals;

// Each range puts round values at its five slider labels (0, a quarter, a
// half, three quarters, all the way); the ring's two run on a log taper.
parameter_list waveguide_live_controller::parameters() const
{
   static parameter params[] =
   {
      parameter{1, "Pluck", 0.39}.range(0.1, 0.5)
    , parameter{2, "Width", 0.26}.range(0.0, 1.0)
    , parameter{3, "Apex", 0.83}.range(0.0, 1.0)
    , parameter{4, "Ring", 3200.0}.range(500.0, 8000.0).log().unit("Hz")
    , parameter{5, "Ring Q", 0.7}.range(0.5, 8.0).log()
    , parameter{6, "Loss", 0.24}.range(0.0, 0.4)
    , parameter{7, "Body", 74.0}.range(0.0, 100.0).unit("%")
    , parameter{9, "Bridge", 20.0}.range(0.0, 100.0).unit("%")
    , parameter{8, "Volume", 2_dB}.range(-30.0, 10.0)
   };

   return { params };
}

// The Bridge knob as the junction's load: the strongest coupling, 100%, a
// load of 125 (the offline player's lowest tried); 20% a load of 4000 (take
// 63's); log between, 0% no bridge.
float waveguide_live_controller::bridge_load() const
{
   auto const p = value(bridge_id) / 100.0f;
   if (p <= 0.0f)
      return 0.0f;
   auto const r = std::pow(32.0f, 1.25f);        // 4000 / 125 at 20%
   return 125.0f * std::pow(r, 1.0f - p);
}
