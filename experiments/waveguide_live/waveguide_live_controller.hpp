/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#if !defined(Q_EXPERIMENTS_WAVEGUIDE_LIVE_CONTROLLER_HPP)
#define Q_EXPERIMENTS_WAVEGUIDE_LIVE_CONTROLLER_HPP

#include <q_plug/controller.hpp>

namespace q_plug = cycfi::q_plug;
namespace q = cycfi::q;

///////////////////////////////////////////////////////////////////////////////
// The knobs, in the offline player's terms (experiment_waveguide_midi_2):
// the pick's pluck point, its pulse (a triangle, width in open periods,
// apex the fraction of the way it peaks), its ring (a resonant lowpass),
// the strings' loss (a one-pole pole; 0 loses nothing), the body's amount,
// the bridge's coupling (0 off, the strings apart; 100% the strongest; on a
// log of the bridge's load, 20% the offline --bridge 4000 of take 63) and
// the volume. Defaults: take 63 (Joel's patch 2, the bridge at 4000).
///////////////////////////////////////////////////////////////////////////////
class waveguide_live_controller : public q_plug::controller
{
public:

   enum
   {
      pluck_id, width_id, apex_id, ring_id, ring_q_id, loss_id, body_id
    , bridge_id, volume_id
   };

   parameter_list       parameters() const override;

   float                value(int id) const
                        { return float(get_parameter<double>(id)); }
   float                bridge_load() const;    // 0: no bridge
   q::decibel           volume() const
                        { return get_parameter<q::decibel>(volume_id); }
};

#endif
