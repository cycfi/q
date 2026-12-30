/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#define CATCH_CONFIG_MAIN
#include <infra/catch.hpp>
#include <q/support/literals.hpp>
#include <q/fx/biquad.hpp>
#include <q_io/audio_file.hpp>
#include <vector>
#include <string>
#include <type_traits>
#include "pitch.hpp"
#include "golden_csv.hpp"
#include <filesystem>

namespace q = cycfi::q;
using namespace q::literals;

void process(std::string name, q::frequency base_freq)
{
   ////////////////////////////////////////////////////////////////////////////
   // Read audio file

   q::wav_reader src{"audio_files/" + name + ".wav"};
   float const sps = src.sps();

   std::vector<float> in(src.length());
   src.read(in);

   constexpr auto n_channels = 4;
   std::vector<float> out(src.length() * n_channels);

   // biquad lowpass filters
   auto lp1 = q::lowpass{ base_freq * 2, sps, 0.51763809 };
   auto lp2 = q::lowpass{ base_freq * 2, sps, 0.70710678 };
   auto lp3 = q::lowpass{ base_freq * 2, sps, 1.9318517 };

   for (auto i = 0; i != in.size(); ++i)
   {
      auto pos = i * n_channels;
      auto ch1 = pos;
      auto ch2 = pos+1;
      auto ch3 = pos+2;
      auto ch4 = pos+3;

      auto s = in[i];

      // Original signal
      out[ch1] = s;

      // Low pass filter 1
      s = lp1(s);
      out[ch2] = s * 3;

      // Low pass filter 2
      s = lp2(s);
      out[ch3] = s * 3;

      // Low pass filter 3
      s = lp3(s);
      out[ch4] = s * 4;
   }

   ////////////////////////////////////////////////////////////////////////////
   // Write to a wav file

   if (!q_test::suppress_wav())
   {
      q::wav_writer wav(
         "results/biquad_lp_" + name + ".wav", n_channels, sps
      );
      wav.write(out);
   }

   std::filesystem::create_directories("results/golden");
   auto g_rows = q_test::windowed_level_csv(out, n_channels, sps);
   auto g_cols = q_test::level_columns(n_channels);
   q_test::write_golden_csv("results/golden/biquad_lp/" + name + ".csv", g_cols, g_rows);
   q_test::compare_golden_csv("biquad_lp/" + name, g_cols, g_rows);
}

TEST_CASE("biquad_lp: audio files")
{
   using namespace notes;

   process("-2a-F#", low_fs);
   process("-1a-Low-B", low_b);
   process("1a-Low-E", low_e);
   process("1b-Low-E-12th", low_e);
   process("2a-A", a);
   process("2b-A-12th", a);
   process("3a-D", d);
   process("3b-D-12th", d);
   process("4a-G", g);
   process("4b-G-12th", g);
   process("5a-B", b);
   process("5b-B-12th", b);
   process("6a-High-E", high_e);
   process("6b-High-E-12th", high_e);

   process("Tapping D", d);
   process("Hammer-Pull High E", high_e);
   process("Bend-Slide G", g);
   process("GLines1", g);
   process("GLines2", g);
   process("GLines3", g);
   process("GStaccato", g);
}

TEST_CASE("biquad: copy assignable")
{
   static_assert(std::is_copy_assignable_v<q::biquad>);
   static_assert(std::is_copy_assignable_v<q::lowpass>);

   auto a = q::lowpass{1_kHz, 48000};
   auto b = q::lowpass{5_kHz, 48000};
   auto ref = b;
   b(1.0f);
   ref(1.0f);
   a = b;                        // Copies coefficients and state
   for (int i = 0; i != 16; ++i)
      CHECK(a(0.5f) == ref(0.5f));
   CHECK(a() == ref());
}

TEST_CASE("biquad: a bandwidth works from 0 Hz to Nyquist")
{
   constexpr auto sps = 48000.0f;
   auto finite = [](q::biquad& bq)
   {
      bool ok = true;
      for (int i = 0; i != 1000; ++i)
         ok = ok && std::isfinite(bq(0.5f * std::sin(i * 0.05f)));
      return ok;
   };

   for (double width : {0.1, 1.0, 4.0, 10.0})
   {
      for (double f : {0.0, 1.0, 23976.0, 23990.0, 23999.9, 24000.0})
      {
         INFO("width = " << width << " f = " << f);
         auto const bw = q::bw{width};
         auto const fc = q::frequency(f);

         q::peaking peaking{6.0, fc, sps, bw};
         CHECK(finite(peaking));
         peaking.config(6.0, 1_kHz, sps, bw);
         CHECK(finite(peaking));

         q::bandpass_csg csg{fc, sps, bw};
         CHECK(finite(csg));
         q::bandpass_cpg cpg{fc, sps, bw};
         CHECK(finite(cpg));
         q::notch notch{fc, sps, bw};
         CHECK(finite(notch));
      }
   }
}
