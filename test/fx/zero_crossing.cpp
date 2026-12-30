/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#define CATCH_CONFIG_MAIN
#include <infra/catch.hpp>
#include <q/support/literals.hpp>
#include <q_io/audio_file.hpp>
#include <q/fx/signal_conditioner.hpp>
#include <q/fx/zero_crossing.hpp>
#include <vector>
#include <cmath>
#include <string>
#include <fstream>
#include "pitch.hpp"
#include "golden_csv.hpp"
#include <filesystem>

namespace q = cycfi::q;
using namespace q::literals;
using namespace notes;

void process(
   std::string name, std::vector<float> const& in
 , float sps, q::frequency f)
{
   // Prepare output file
   std::ofstream csv("results/pulses_" + name + ".csv");

   constexpr auto n_channels = 3;
   std::vector<float> out(in.size() * n_channels);

   auto sc_conf = q::signal_conditioner::config{};
   auto sig_cond = q::signal_conditioner{sc_conf, f, f*4, sps};
   auto zc = q::zero_crossing{-45_dB};
   auto zcx = q::zero_crossing_ex{-45_dB};

   float* edge_pos = 0;
   for (auto i = 0; i != in.size(); ++i)
   {
      auto pos = i * n_channels;
      auto ch1 = pos;
      auto ch2 = pos+1;
      auto ch3 = pos+2;

      auto s = in[i];

      // Signal conditioner
      s = sig_cond(s);

      // Original signal
      out[ch1] = s;

      // Zero Crossing
      out[ch2] = zc(s) * 0.8;

      // Extended Zero Crossing
      auto r = zcx(s);
      if (r == 1)
      {
         edge_pos = &out[ch3];
      }
      else if (r == -1)
      {
         auto info = zcx.get_info();
         auto w = info.width();
         auto h = info.height();

         for (auto i = 0; i != w; ++i)
         {
            *edge_pos = h;
            edge_pos += n_channels;
         }

         csv << w << ", " << h << std::endl;
      }
   }

   ////////////////////////////////////////////////////////////////////////////
   // Write to a wav file

   if (!q_test::suppress_wav())
   {
      q::wav_writer wav(
         "results/zero_crossing_" + name + ".wav", n_channels, sps
      );
      wav.write(out);
   }
   csv.close();

   std::filesystem::create_directories("results/golden");
   auto g_rows = q_test::windowed_level_csv(out, n_channels, sps);
   auto g_cols = q_test::level_columns(n_channels);
   q_test::write_golden_csv("results/golden/zero_crossing/" + name + ".csv", g_cols, g_rows);
   q_test::compare_golden_csv("zero_crossing/" + name, g_cols, g_rows);
}

void process(std::string name, q::frequency f)
{
   ////////////////////////////////////////////////////////////////////////////
   // Read audio file

   q::wav_reader src{"audio_files/" + name + ".wav"};
   float const sps = src.sps();

   std::vector<float> in(src.length());
   src.read(in);

   ////////////////////////////////////////////////////////////////////////////
   process(name, in, sps, f);
}

TEST_CASE("zero_crossing: audio files")
{
   process("1a-Low-E", low_e);
   process("1b-Low-E-12th", low_e);
   process("Tapping D", d);
   process("Hammer-Pull High E", high_e);
   process("Bend-Slide G", g);
   process("GStaccato", g);
}

TEST_CASE("zero_crossing_ex: height from zero, crossing from the edge")
{
   // A 0.5 sine with a whole number of samples per period, so the crest
   // falls on a sample. The hysteresis band is [-h/2, +h/2].
   constexpr float h = 0.2f;
   constexpr int period = 480;
   constexpr double pi = 3.14159265358979323846;
   auto sine = [](int i)
   {
      return 0.5f * float(std::sin(2.0 * pi * i / period));
   };

   auto zcx = q::zero_crossing_ex{h};
   int pulses = 0;
   q::zero_crossing_ex::info prev;
   for (int i = 0; i != period * 3; ++i)
   {
      auto r = zcx(sine(i));
      auto const& info = zcx.get_info();
      if (r == 1)
      {
         // The two samples straddling +h/2, measured from that edge.
         auto [before, after] = info.crossing();
         CHECK(before == Approx(sine(i-1) - h/2));
         CHECK(after == Approx(sine(i) - h/2));
         CHECK(before <= 0.0f);
         CHECK(after > 0.0f);
         if (pulses > 0)
            CHECK(prev.fractional_period(info) == Approx(period));
         prev = info;
      }
      else if (r == -1)
      {
         CHECK(info.height() == Approx(0.5f));    // the true crest
         ++pulses;
      }
   }
   CHECK(pulses == 3);
}

TEST_CASE("zero_crossing_ex: a period before the first edge is finite")
{
   q::zero_crossing_ex::info none;
   CHECK(none.fractional_period(none) == 0.0f);

   // From nothing to a real edge: the samples between them, still finite
   auto zcx = q::zero_crossing_ex{0.2f};
   for (int i = 0; i != 100; ++i)
      zcx(0.5f * float(std::sin(i * 0.1)));
   CHECK(std::isfinite(none.fractional_period(zcx.get_info())));
}
