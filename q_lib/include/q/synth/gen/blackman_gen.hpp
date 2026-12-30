/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#if !defined(CYCFI_Q_BLACKMAN_GEN_HPP_APRIL_26_2023)
#define CYCFI_Q_BLACKMAN_GEN_HPP_APRIL_26_2023

#include <q/synth/gen/sin_cos_gen.hpp>

namespace cycfi::q
{
   ////////////////////////////////////////////////////////////////////////////
   // Blackman window taper generator.
   //
   // The Blackman window is a type of window function that gradually tapers
   // the amplitude of a signal towards the window's edges. It is often used
   // in digital signal processing to smooth a signal (smoothing
   // discontinuities at the edges of sampled signals) or to reduce spectral
   // leakage. The Blackman window has a wider main lobe and lower level side
   // lobes than other windows. It is named after Robert Blackman, who first
   // described it in 1958.
   //
   // The formula for the Blackman window is:
   //    w(n) = 0.42 - 0.5 * cos(2pi*n/(N-1)) + 0.08 * cos(4pi*n/(N-1))
   //
   // T is the type of the basic_sin_cos_gens that make the cosines.
   ////////////////////////////////////////////////////////////////////////////
   template <typename T>
   struct basic_blackman_gen
   {
      basic_blackman_gen(duration width, float sps)
       : cos1{detail::window_frequency(width, sps), sps}
       , cos2{detail::window_frequency(width/2, sps), sps}
      {
      }

      float operator()()
      {
         return 0.42f - 0.5f * cos1().second + 0.08f * cos2().second;
      }

      void config(duration width, float sps, bool reset_ = false)
      {
         cos1.config(detail::window_frequency(width, sps), sps);
         cos2.config(detail::window_frequency(width/2, sps), sps);
         if (reset_)
            reset();
      }

      void reset()
      {
         cos1.reset();
         cos2.reset();
      }

      // cos2 runs at twice the rate: mid-window it is a full cycle in,
      // back at its start.
      void midpoint()
      {
         cos1.midpoint();
         cos2.reset();
      }

   private:

      basic_sin_cos_gen<T> cos1, cos2;
   };

   using blackman_gen = basic_blackman_gen<double>;

   ////////////////////////////////////////////////////////////////////////////
   // The Blackman upward ramp generator generates a rising curve with the
   // shape of the first half of a Blackman window taper.
   ////////////////////////////////////////////////////////////////////////////
   template <typename T>
   struct basic_blackman_upward_ramp_gen : basic_blackman_gen<T>
   {
      using base_type = basic_blackman_gen<T>;

      basic_blackman_upward_ramp_gen(duration width, float sps)
       : base_type{width*2, sps}
      {
      }

      void config(duration width, float sps, bool reset_ = false)
      {
         base_type::config(width*2, sps);
         if (reset_)
            base_type::reset();
      }
   };

   using blackman_upward_ramp_gen = basic_blackman_upward_ramp_gen<double>;

   ////////////////////////////////////////////////////////////////////////////
   // The Blackman downward ramp generator generates a falling curve with the
   // shape of the second half of a Blackman window taper.
   ////////////////////////////////////////////////////////////////////////////
   template <typename T>
   struct basic_blackman_downward_ramp_gen : basic_blackman_gen<T>
   {
      using base_type = basic_blackman_gen<T>;

      basic_blackman_downward_ramp_gen(duration width, float sps)
       : base_type{width*2, sps}
      {
         base_type::midpoint();
      }

      void reset()
      {
         base_type::midpoint();
      }

      void config(duration width, float sps, bool reset_ = false)
      {
         base_type::config(width*2, sps);
         if (reset_)
            reset();    // this reset: the window midpoint
      }
   };

   using blackman_downward_ramp_gen = basic_blackman_downward_ramp_gen<double>;
}

#endif
