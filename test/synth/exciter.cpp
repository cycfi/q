/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#define CATCH_CONFIG_MAIN
#include <infra/catch.hpp>

#include <q/support/literals.hpp>
#include <q/synth/exciter.hpp>
#include <q/synth/string_waveguide.hpp>

#include <cmath>
#include <vector>

namespace q = cycfi::q;
using namespace q::literals;

namespace
{
   constexpr float sps = 48000;

   // A positive pulse, n samples wide.
   std::vector<float> pulse(std::size_t n)
   {
      std::vector<float> b(n);
      for (std::size_t j = 0; j != n; ++j)
         b[j] = std::sin(float(q::pi) * (j + 0.5f) / n);
      return b;
   }

   // The mean square of the string over two periods at hz, picked at
   // level by e, after skip samples.
   float level(q::exciter& e, q::string_waveguide s, float hz, float pick
    , std::size_t skip = 0)
   {
      s.reset();
      s.frequency(q::frequency{double(hz)});
      e.pick(pick);
      auto const n = 2 * std::size_t(sps / hz);
      double sum = 0;
      for (std::size_t j = 0; j != skip + n; ++j)
      {
         auto const y = s(e());
         if (j >= skip)
            sum += y * y;
      }
      return float(sum / n);
   }
}

TEST_CASE("A unit pick gives a unit level on the reference")
{
   q::string_waveguide s{82_Hz, sps};
   s.pluck(0.12f);
   for (float f : {82.41f, 110.0f, 329.63f})
   {
      q::exciter e{pulse(40), sps};
      e.normalize(s, q::frequency{double(f)});
      CHECK(level(e, s, f, 1.0f) == Approx(1.0f).epsilon(1e-4));
   }
}

TEST_CASE("The level is linear in the pick")
{
   q::string_waveguide s{82_Hz, sps};
   q::exciter e{pulse(40), sps};
   e.normalize(s, 82.41_Hz);

   e.pick(1.0f);
   std::vector<float> full;
   while (e.playing())
      full.push_back(e());

   e.pick(0.5f);
   for (auto v : full)
      CHECK(e() == Approx(0.5f * v).margin(1e-7));
   CHECK(level(e, s, 82.41f, 0.5f) == Approx(0.25f).epsilon(1e-4));
   CHECK(level(e, s, 82.41f, 0.0f) == 0.0f);
}

TEST_CASE("The burst does not depend on the note it plays")
{
   // Normalised once on the open string, the burst is the same at every
   // pitch; what a shorter loop gives back is its own.
   q::string_waveguide s{82_Hz, sps};
   s.pluck(0.12f);
   q::exciter e{pulse(40), sps};
   e.normalize(s, 82.41_Hz);

   e.pick(1.0f);
   std::vector<float> open;
   while (e.playing())
      open.push_back(e());

   level(e, s, 164.81f, 1.0f);
   e.pick(1.0f);
   for (auto v : open)
      CHECK(e() == v);
}

TEST_CASE("The burst plays once, from its start at each pick")
{
   q::exciter e{pulse(8), sps};
   CHECK(!e.playing());
   CHECK(e() == 0.0f);

   e.pick(1.0f);
   CHECK(e.playing());
   for (int j = 0; j != 8; ++j)
      CHECK(e() == Approx(pulse(8)[j]));      // not normalized: its own
   CHECK(!e.playing());
   CHECK(e() == 0.0f);

   e.pick(1.0f);
   e();
   e.stop();
   CHECK(!e.playing());
   CHECK(e() == 0.0f);
}

TEST_CASE("It can be normalised after the burst, on what it settles to")
{
   q::string_waveguide s{82_Hz, sps};
   q::exciter e{pulse(600), sps};
   e.normalize(s, 110_Hz, 600);
   CHECK(level(e, s, 110.0f, 1.0f, 600) == Approx(1.0f).epsilon(1e-4));
}
