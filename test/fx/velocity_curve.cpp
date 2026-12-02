/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#define CATCH_CONFIG_MAIN
#include <infra/catch.hpp>

#include <q/fx/map.hpp>

#include <cmath>

namespace q = cycfi::q;

TEST_CASE("At k = 0 the velocity curve is linear")
{
   q::velocity_curve c;
   for (float v : {0.0f, 0.25f, 0.5f, 1.0f})
      CHECK(c(v) == v);
}

TEST_CASE("It maps 0 to 1 onto 0 to 1, rising")
{
   for (float k : {-6.0f, -1.0f, 1.0f, 6.0f, 11.05f})
   {
      q::velocity_curve c{k};
      CHECK(c(0.0f) == Approx(0.0f).margin(1e-7));
      CHECK(c(1.0f) == Approx(1.0f));
      float prev = c(0.0f);
      for (int i = 1; i <= 100; ++i)
      {
         auto const y = c(i / 100.0f);
         CHECK(y > prev);
         prev = y;
      }
   }
}

TEST_CASE("Above 0 it bends down, below 0 up")
{
   CHECK(q::velocity_curve{4.0f}(0.5f) < 0.5f);
   CHECK(q::velocity_curve{-4.0f}(0.5f) > 0.5f);
}

TEST_CASE("At about 11.05 it is a level in dB over 96 dB")
{
   // (exp(k v) - 1) / (exp(k) - 1) is near exp(k (v - 1)): 96 (v - 1) dB.
   q::velocity_curve c{96 * std::log(10.0f) / 20};
   for (float v : {0.5f, 0.75f, 0.9f})
   {
      auto const db = 20 * std::log10(c(v));
      CHECK(db == Approx(96 * (v - 1)).margin(0.05));
   }
}
