/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#if !defined(CYCFI_Q_EXCITER_HPP_NOVEMBER_28_2026)
#define CYCFI_Q_EXCITER_HPP_NOVEMBER_28_2026

#include <q/support/frequency.hpp>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

namespace cycfi::q
{
   ////////////////////////////////////////////////////////////////////////////
   // exciter: a burst that excites a resonator (a waveguide, a modal bank,
   // a body), played at a level linear in the pick: 0.5 gives half the
   // amplitude of 1. A velocity curve, if any, maps the velocity before it.
   //
   // normalize() sets what a pick of 1 means: the burst, fed to a cold copy
   // of the resonator tuned to f, gives a mean square of 1 over its first
   // two periods (after skip samples). Tuned to a fixed reference, the open
   // string say, the level is a constant of the resonator, the same at any
   // pitch; what a shorter or longer loop makes of it is its own. The
   // burst and its normalisation allocate and run the resonator: do both
   // when the settings change, not at a pick.
   //
   // The Resonator is copied; it needs reset(), frequency(q::frequency) and
   // float operator()(float). sps is the resonator's sample rate.
   ////////////////////////////////////////////////////////////////////////////
   class exciter
   {
   public:
      explicit       exciter(float sps);
                     exciter(std::vector<float> burst, float sps);

      void           shape(std::vector<float> burst);

                     template <typename Resonator>
      void           normalize(Resonator r, q::frequency f
                      , std::size_t skip = 0);

      void           pick(float level);
      void           stop();
      float          operator()();

      bool           playing() const;
      float          gain() const;
      std::vector<float> const& burst() const;

   private:

      std::vector<float> _burst;
      float          _sps;
      float          _ms = 1.0f;          // a unit burst's mean square
      float          _gain = 0.0f;        // the pick's, on the burst
      std::size_t    _pos = 0;
   };

   ////////////////////////////////////////////////////////////////////////////
   // Inlines
   ////////////////////////////////////////////////////////////////////////////
   inline exciter::exciter(float sps)
    : _sps{sps}
   {}

   inline exciter::exciter(std::vector<float> burst, float sps)
    : _sps{sps}
   {
      shape(std::move(burst));
   }

   // A new burst; it plays at its own scale until normalized.
   inline void exciter::shape(std::vector<float> burst)
   {
      _burst = std::move(burst);
      _ms = 1.0f;
      _pos = _burst.size();
   }

   template <typename Resonator>
   inline void exciter::normalize(
      Resonator r, q::frequency f, std::size_t skip)
   {
      r.reset();
      r.frequency(f);
      auto const n = 2 * std::size_t(_sps / as_float(f));
      double e = 0;
      for (std::size_t j = 0; j != skip + n; ++j)
      {
         auto const y = r(j < _burst.size()? _burst[j] : 0.0f);
         if (j >= skip)
            e += y * y;
      }
      _ms = float(e / n) + 1e-12f;
   }

   // The burst from its start, at level times the unit pick.
   inline void exciter::pick(float level)
   {
      _gain = level / std::sqrt(_ms);
      _pos = 0;
   }

   inline void exciter::stop()
   {
      _pos = _burst.size();
   }

   inline float exciter::operator()()
   {
      return _pos < _burst.size()? _burst[_pos++] * _gain : 0.0f;
   }

   inline bool exciter::playing() const
   {
      return _pos < _burst.size();
   }

   // The last pick's scale on the stored burst.
   inline float exciter::gain() const
   {
      return _gain;
   }

   inline std::vector<float> const& exciter::burst() const
   {
      return _burst;
   }
}

#endif
