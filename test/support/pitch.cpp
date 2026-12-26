/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#define CATCH_CONFIG_MAIN
#include <infra/catch.hpp>
#include <q/support/pitch.hpp>
#include <q/support/pitch_names.hpp>

#include <cmath>

namespace q = cycfi::q;

TEST_CASE("Test_pitch_to_frequency_conversion")
{
   for (auto i = 0; i != 127; ++i)
   {
      auto n = q::pitch{i};
      auto expected = 440.0 * std::pow(2, (i-69)/12.0);
      auto result = as_double(as_frequency(n));
      INFO(
         "value: " << n.rep <<
         ", result:" << result <<
         ", expected:" << expected
      );
      CHECK(result == Approx(expected).epsilon(0.0001));
   }
}

TEST_CASE("Test_frequency_to_pitch_conversion")
{
   for (auto oct = 0; oct != 7; ++oct)
   {
      for (auto semi = 0; semi != 12; ++semi)
      {
         auto freq = q::pitch_frequencies[oct][semi];
         auto n = q::pitch{freq};
         auto result = as_double(as_frequency(n));
         CHECK(result == Approx(as_double(freq)).epsilon(0.0002));
      }
   }
}

TEST_CASE("Test_pitch_names_enharmonic_aliases")
{
   for (auto oct = 0; oct != 8; ++oct)
   {
      CHECK(as_double(q::pitch_names::Ab[oct]) == as_double(q::pitch_names::Gs[oct]));
      CHECK(as_double(q::pitch_names::Bb[oct]) == as_double(q::pitch_names::As[oct]));
      CHECK(as_double(q::pitch_names::Db[oct]) == as_double(q::pitch_names::Cs[oct]));
      CHECK(as_double(q::pitch_names::Eb[oct]) == as_double(q::pitch_names::Ds[oct]));
      CHECK(as_double(q::pitch_names::Gb[oct]) == as_double(q::pitch_names::Fs[oct]));
   }
}
