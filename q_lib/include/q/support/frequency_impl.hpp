/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#if !defined(CYCFI_Q_FREQUENCY_IMPL_HPP_FEBRUARY_21_2018)
#define CYCFI_Q_FREQUENCY_IMPL_HPP_FEBRUARY_21_2018

#include <q/support/frequency.hpp>
#include <q/support/period.hpp>
#include <algorithm>

namespace cycfi::q
{
   ////////////////////////////////////////////////////////////////////////////
   constexpr q::period frequency::period() const
   {
      return q::period{1.0 / rep};
   }

   constexpr double as_double(frequency f)
   {
      return f.rep;
   }

   constexpr float as_float(frequency f)
   {
      return f.rep;
   }

   namespace detail
   {
      // f as a fraction of sps, held from 0 to just under Nyquist, where
      // tan(pi * f / sps), a filter's gain at its cutoff, has no limit.
      constexpr double below_nyquist(frequency f, float sps)
      {
         return std::clamp(as_double(f) / sps, 0.0, 0.49999);
      }
   }
}

#endif
