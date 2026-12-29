/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#define CATCH_CONFIG_MAIN
#include <infra/catch.hpp>

#include <q/fx/bacf_pitch_shifter.hpp>
#include <q/fx/transient_detector.hpp>
#include <q/utility/best_lag.hpp>
#include <q_io/audio_file.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

namespace q = cycfi::q;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace
{
   std::vector<float> load(std::string const& name, float& sps)
   {
      q::wav_reader src{"audio_files/" + name + ".wav"};
      REQUIRE(src);
      sps = src.sps();
      std::vector<float> x(src.length());
      src.read(x);
      return x;
   }

   std::vector<float> shift(
      std::vector<float> const& x, float ratio, float sps)
   {
      q::bacf_pitch_shifter shifter{sps};
      std::vector<float> y(x.size());
      for (std::size_t t = 0; t != x.size(); ++t)
         y[t] = shifter(x[t], ratio);
      return y;
   }

   // The frequency of y over [from, to), from its rising zero crossings.
   double frequency(
      std::vector<float> const& y, std::size_t from, std::size_t to
    , double sps)
   {
      double first = -1, last = -1;
      int crossings = 0;
      for (auto t = from + 1; t != to; ++t)
      {
         if (y[t-1] < 0 && y[t] >= 0)
         {
            double at = t - 1 + y[t-1] / (y[t-1] - y[t]);
            if (first < 0)
               first = at;
            last = at;
            ++crossings;
         }
      }
      return (crossings - 1) * sps / (last - first);
   }

   // y before `end`, newest first, as best_lag reads it.
   struct before
   {
      std::vector<float> const& y;
      std::size_t end;
      float operator[](std::size_t i) const { return y[end - 1 - i]; }
   };

   // The period of y just before `end`, searched within a third of
   // `expected`.
   q::lag_result period(
      std::vector<float> const& y, std::size_t end, double expected)
   {
      auto const lo = std::size_t(expected * 2 / 3);
      auto const hi = std::size_t(expected * 4 / 3);
      return q::best_lag(before{y, end}, std::size_t(expected), lo, hi);
   }

   // The strongest partial within `cents` of f, over a quarter second
   // (Hann) from `from`.
   double partial(
      std::vector<float> const& y, std::size_t from, double f, double cents
    , double sps)
   {
      auto const n = std::size_t(0.25 * sps);
      double best = 0, at = f;
      for (auto c = -cents; c <= cents; c += 4)
      {
         auto const w = 2 * std::numbers::pi * f * std::exp2(c / 1200) / sps;
         double re = 0, im = 0;
         for (std::size_t i = 0; i < n; i += 8)
         {
            auto const s = y[from + i]
               * (1 - std::cos(2 * std::numbers::pi * i / n));
            re += s * std::cos(w * i);
            im += s * std::sin(w * i);
         }
         if (re * re + im * im > best)
         {
            best = re * re + im * im;
            at = f * std::exp2(c / 1200);
         }
      }
      return at;
   }

   double rms(std::vector<float> const& y, std::size_t from, std::size_t to)
   {
      double sum = 0;
      for (auto t = from; t != to; ++t)
         sum += double(y[t]) * y[t];
      return std::sqrt(sum / (to - from));
   }

   // How well 16 ms of y from t repeats a period earlier: the normalized
   // correlation, the best of the periods within 1% of `period`, read
   // every 4th sample.
   double repeats(
      std::vector<float> const& y, std::size_t t, double period, double sps)
   {
      auto const n = std::size_t(0.016 * sps);
      double best = -1;
      for (int k = -5; k <= 5; ++k)
      {
         auto const lag = period * (1 + 0.002 * k);
         auto const whole = std::size_t(lag);
         auto const frac = lag - whole;
         double ab = 0, aa = 0, bb = 0;
         for (std::size_t i = 0; i < n; i += 4)
         {
            auto const p = t + i - whole;
            double const a = y[t + i];
            double const b = y[p] + frac * (y[p - 1] - y[p]);
            ab += a * b;
            aa += a * a;
            bb += b * b;
         }
         best = std::max(best, ab / (std::sqrt(aa * bb) + 1e-12));
      }
      return best;
   }

   // A tone with no attack: six harmonics of `period` samples, faded in
   // over 100 ms.
   std::vector<float> held_tone(
      std::size_t period, std::size_t length, float sps)
   {
      std::vector<float> x(length);
      for (std::size_t t = 0; t != length; ++t)
      {
         double s = 0;
         for (int h = 1; h <= 6; ++h)
            s += std::sin(2 * std::numbers::pi * h * t / period + h * h) / h;
         x[t] = float(0.2 * std::min(1.0, 10.0 * t / sps) * s);
      }
      return x;
   }
}

TEST_CASE("bacf_pitch_shifter: a sine an octave up and down",
   "[bacf_pitch_shifter]")
{
   float const sps = 44100;
   std::vector<float> x(sps * 2);
   for (std::size_t t = 0; t != x.size(); ++t)
      x[t] = 0.5f * float(std::sin(2 * std::numbers::pi * 220 * t / sps));

   auto up = shift(x, 2.0f, sps);
   REQUIRE_THAT(
      frequency(up, sps / 2, x.size(), sps), WithinRel(440, 2e-3));
   REQUIRE_THAT(
      rms(up, sps / 2, x.size()), WithinRel(0.5 / std::sqrt(2), 0.02));

   auto down = shift(x, 0.5f, sps);
   REQUIRE_THAT(
      frequency(down, sps / 2, x.size(), sps), WithinRel(110, 2e-3));
   REQUIRE_THAT(
      rms(down, sps / 2, x.size()), WithinRel(0.5 / std::sqrt(2), 0.02));
}

TEST_CASE("bacf_pitch_shifter: engaged, a change comes out within 10 ms",
   "[bacf_pitch_shifter]")
{
   // A 220 Hz sine steps from 0.25 to 0.5 at 1 s. The step comes out when
   // the output's level, in 1 ms windows, first passes halfway: a shift
   // leaves a sine's level alone.
   float const sps = 44100;
   std::vector<float> x(sps * 2);
   for (std::size_t t = 0; t != x.size(); ++t)
   {
      auto const a = t < sps ? 0.25f : 0.5f;
      x[t] = a * float(std::sin(2 * std::numbers::pi * 220 * t / sps));
   }
   auto const half = 0.375 / std::sqrt(2);
   auto const w = std::size_t(sps / 1000);
   for (float ratio : {0.5f, 0.75f, 1.5f, 2.0f})
   {
      INFO("ratio " << ratio);
      auto y = shift(x, ratio, sps);
      auto t = std::size_t(sps);
      while (t + w < y.size() && rms(y, t, t + w) < half)
         t += w;
      REQUIRE((t - sps) / sps < 0.010);
   }
}

TEST_CASE("bacf_pitch_shifter: a plucked string an octave up and down",
   "[bacf_pitch_shifter]")
{
   // The low E's period, after the pick, against the shifted output's,
   // at four points through the note; the level holds within 1.5 dB.
   float sps;
   auto x = load("1a-Low-E", sps);
   double const in_period = sps / 82.41;
   for (float ratio : {2.0f, 0.5f})
   {
      INFO("ratio " << ratio);
      auto y = shift(x, ratio, sps);
      for (double at : {1.5, 2.0, 3.0, 4.0})
      {
         INFO("at " << at << " s");
         auto const end = std::size_t(at * sps);
         auto in = period(x, end, in_period);
         auto out = period(y, end, in.lag / ratio);
         REQUIRE(out.similarity > 0.9f);
         REQUIRE_THAT(out.lag, WithinRel(in.lag / ratio, 0.01f));
      }
      auto const from = std::size_t(1.2 * sps), to = std::size_t(4.0 * sps);
      auto const gain = 20 * std::log10(rms(y, from, to) / rms(x, from, to));
      REQUIRE_THAT(gain, WithinAbs(0.0, 1.5));
   }
}

TEST_CASE("bacf_pitch_shifter: a pick restarts the read",
   "[bacf_pitch_shifter]")
{
   // From the transient on, the read starts again at the pick's own
   // start, a millisecond before the detection, and moves at the ratio:
   // going down at once, going up on the pick's first estimate of its
   // period, or within latency(). The restart is found where 1 ms of the
   // output follows the pick at the ratio, once the restart's crossfade
   // (at most 8 ms) is over and before the next splice. The low-pass
   // chain's inverse is exact only in the limit, so the match is within
   // 2% going down and 5% going up (1.0% and 3.6% measured).
   float sps;
   auto x = load("1a-Low-E", sps);
   q::transient_detector detector{sps};
   std::size_t detected = 0;
   for (std::size_t t = 0; t != x.size() && !detected; ++t)
   {
      if (detector(x[t]))
         detected = t;
   }
   REQUIRE_THAT(detected / double(sps), WithinAbs(1.0021, 0.001));

   auto const preroll = std::size_t(0.001 * sps);
   auto read = [&](double at)
   {
      auto const i = std::size_t(at);
      auto const f = float(at - i);
      return x[i] + f * (x[i + 1] - x[i]);
   };
   auto error_from = [&](std::vector<float> const& y, std::size_t start
    , std::size_t first, float ratio)
   {
      double error = 0, energy = 0;
      auto const last = first + std::size_t(0.001 * sps);
      for (auto k = first; k != last; ++k)
      {
         auto const expected = read(detected - preroll + k * ratio);
         auto const e = y[start + k] - expected;
         error += e * e;
         energy += expected * expected;
      }
      return std::sqrt(error / energy);
   };

   q::bacf_pitch_shifter shifter{sps};
   auto const latency = shifter.latency() - preroll;
   REQUIRE_THAT(latency / double(sps), WithinAbs(0.010, 1e-4));

   // The restart (after `d`) and its clean millisecond (after `first`).
   struct found { double error = 1.0; std::size_t d = 0, first = 0; };
   auto restart = [&](std::vector<float> const& y, float ratio)
   {
      found best;
      auto const fade_max = std::size_t(0.008 * sps);
      for (std::size_t d = 0; d <= latency; ++d)
      {
         for (std::size_t first = 0; first <= fade_max; first += 2)
         {
            auto const e = error_from(y, detected + d, first, ratio);
            if (e < best.error)
               best = {e, d, first};
         }
      }
      return best;
   };

   // Going down: at once.
   auto down = restart(shift(x, 0.5f, sps), 0.5f);
   CHECK(down.error < 0.02);
   CHECK(down.d == 0);

   // Going up: within the latency.
   auto up = restart(shift(x, 2.0f, sps), 2.0f);
   INFO("restart after " << up.d / double(sps) * 1000 << " ms");
   CHECK(up.error < 0.05);
   CHECK(up.d <= latency);
}

TEST_CASE("bacf_pitch_shifter: a pick plays once, near unity",
   "[bacf_pitch_shifter]")
{
   // Going up a little (a vibrato near unity), the read sits about a
   // millisecond behind the input, so it plays a pick's onset before the
   // pick is detected; the shifter must not jump back and play it again.
   // Where the read is, at each 0.5 ms after a pick, is the delay that
   // best matches 1.5 ms of the output to the input. A pick played twice
   // is one the read passes, then falls back behind, then passes again.
   float sps;
   auto x = load("GStaccato", sps);
   auto const ratio = std::exp2(0.3f / 12.0f);
   auto y = shift(x, ratio, sps);

   q::transient_detector detector{sps};
   std::vector<std::size_t> picks;
   for (std::size_t t = 0; t != x.size(); ++t)
   {
      if (detector(x[t]))
         picks.push_back(t);
   }
   REQUIRE(picks.size() > 30);

   auto const w = std::size_t(0.0015 * sps);
   auto const max_lag = std::size_t(0.050 * sps);
   auto read_at = [&](std::size_t i) -> long
   {
      double ss = 0;
      for (std::size_t j = 0; j != w; ++j)
         ss += double(y[i + j]) * y[i + j];
      if (ss < 1e-10)
         return -1;
      double best = -2;
      std::size_t lag_at = 0;
      for (std::size_t lag = 0; lag != max_lag; ++lag)
      {
         double xy = 0, xx = 0;
         for (std::size_t j = 0; j != w; ++j)
         {
            auto const r = double(x[i - lag + j]);
            xy += y[i + j] * r;
            xx += r * r;
         }
         auto const c = xy / (std::sqrt(ss * xx) + 1e-12);
         if (c > best)
         {
            best = c;
            lag_at = lag;
         }
      }
      return best > 0.9 ? long(i - lag_at) : -1;
   };

   auto const ms = [&](double v) { return long(v * 0.001 * sps); };
   int twice = 0;
   for (auto p : picks)
   {
      if (p < max_lag || p + std::size_t(ms(45)) >= y.size())
         continue;
      auto const onset = long(p) - ms(1);
      int state = 0;    // before it, past it, back behind it
      for (auto i = long(p) - ms(2); i < long(p) + ms(45); i += ms(0.5))
      {
         auto const r = read_at(std::size_t(i));
         if (r < 0)
            continue;
         if (state == 0 && r >= onset + ms(0.5))
            state = 1;
         else if (state == 1 && r < onset - ms(1))
            state = 2;
         else if (state == 2 && r >= onset + ms(0.5))
         {
            INFO("played twice: the pick at " << p / double(sps) << " s");
            CHECK(false);
            ++twice;
            break;
         }
      }
   }
   CHECK(twice == 0);
}

TEST_CASE("bacf_pitch_shifter: a pick plays once, whatever the bend",
   "[bacf_pitch_shifter]")
{
   // A quiet held note, then a loud pick. Once the shifted pick is heard,
   // the output stays loud: a drop back to the quiet note means the read
   // jumped behind the pick and is about to play it again. The pick lands
   // at 64 points of the splice cycle.
   float const sps = 44100;
   auto const semitones = GENERATE(0.5f, 2.0f, 5.0f, 7.0f, 12.0f);
   auto const ratio = std::exp2(semitones / 12);
   auto const held = 0.1, loud = 0.8;
   auto const period = sps / 55;                // the held note's

   int twice = 0;
   for (int i = 0; i != 64; ++i)
   {
      auto const pick = std::size_t(
         0.5 * sps + i * period / (ratio - 1) / 64);
      auto const w = std::size_t(0.002 * sps);
      q::bacf_pitch_shifter shifter{sps};
      bool heard = false, dropped = false;
      float peak = 0;
      for (std::size_t t = 0; t != pick + std::size_t(0.040 * sps); ++t)
      {
         auto const s = t < pick
            ? held * std::sin(2 * std::numbers::pi * t / period)
            : loud * std::sin(2 * std::numbers::pi * 330 * (t - pick) / sps);
         peak = std::max(peak, std::abs(shifter(float(s), ratio)));
         if (t >= pick && (t - pick) % w == w - 1)
         {
            dropped |= heard && peak < 0.5 * loud;
            heard |= peak > 0.5 * loud;
         }
         if (t < pick || (t - pick) % w == w - 1)
            peak = 0;
      }
      REQUIRE(heard);
      twice += dropped;
   }
   INFO(semitones << " semitones up: " << twice << " of 64 played twice");
   CHECK(twice == 0);
}

TEST_CASE("bacf_pitch_shifter: a click on a held tone is no pick",
   "[bacf_pitch_shifter]")
{
   // A tone with no attack, a period of 600 samples, and a click on it
   // that the transient detector fires on. The tone still repeats, so
   // nothing restarts: bent up to a period of a whole number of samples,
   // the output goes on repeating at it. Only the click's 8 samples are
   // off, counted where they play and a period later. A restart, or a jump
   // by any lag but the tone's, joins the tone out of phase for a period
   // or more.
   float const sps = 44100;
   std::size_t const period = 600;
   std::size_t const up = GENERATE(500, 400, 300);    // the output's period
   auto const second = std::size_t(sps);
   auto const tone = held_tone(period, 3 * second + second / 2, sps);
   auto const peak = *std::max_element(tone.begin(), tone.end());

   for (int i = 0; i != 8; ++i)
   {
      auto x = tone;
      auto const click = 2 * second + i * 97;
      for (int k = 0; k != 8; ++k)
         x[click + k] += k % 2 ? -0.1f : 0.1f;

      q::transient_detector detector{sps};
      int fires = 0;
      for (auto s : x)
      {
         if (detector(s))
            ++fires;
      }
      REQUIRE(fires == 1);

      auto const y = shift(x, float(period) / up, sps);
      int off = 0;
      for (auto t = click; t != click + second; ++t)
      {
         if (std::abs(y[t] - y[t - up]) > 0.05f * peak)
            ++off;
      }
      INFO("a period of " << up << ", click " << i << ": " << off
         << " samples off");
      CHECK(off <= 32);
   }
}

TEST_CASE("bacf_pitch_shifter: a chord bends up in tune",
   "[bacf_pitch_shifter]")
{
   // A chord has no one period: spliced by a lag that suits only some of
   // its strings, the others drop back toward their own pitch. Its three
   // partials that last are held against the bend.
   float sps;
   auto const x = load("E9-Chord", sps);
   auto const semitones = GENERATE(5.0f, 8.0f, 11.5f);
   auto const ratio = std::exp2(semitones / 12);
   auto const y = shift(x, ratio, sps);

   for (auto f : {82.3, 165.7, 297.2})
   {
      double sum = 0;
      int n = 0;
      for (auto t = 1.0; t < 6.0; t += 0.25, ++n)
      {
         auto const from = std::size_t(t * sps);
         auto const to = partial(x, from, f, 40, sps) * ratio;
         auto const off = 1200 * std::log2(
            partial(y, from, to, 200, sps) / to);
         sum += off * off;
      }
      auto const cents = std::sqrt(sum / n);
      INFO(semitones << " semitones up, " << f << " Hz: " << cents
         << " cents off");
      CHECK(cents < 20);
   }
}

TEST_CASE("bacf_pitch_shifter: a pad's sustain keeps its period",
   "[bacf_pitch_shifter]")
{
   // A synth pad, a chord held with no attack at all: its lock steps
   // between the chord's period (1200 samples) and its strings' own, and
   // its pulses set off the transient detector. Neither is a reason to
   // splice out of phase: every 4 ms, the output repeats at the bent
   // period as well as the input does at its own, within 0.2 of
   // correlation (a splice out of phase costs most of 1).
   float sps;
   auto const x = load("D-Strings", sps);
   auto const semitones = GENERATE(5.0f, 11.5f);
   auto const ratio = std::exp2(semitones / 12);
   auto const y = shift(x, ratio, sps);

   double const period = 1200;
   auto const hop = std::size_t(0.004 * sps);
   auto const last = x.size() - std::size_t(0.016 * sps);
   int breaks = 0;
   for (auto t = std::size_t(sps); t < last; t += hop)
   {
      auto const in = repeats(x, t, period, sps);
      if (repeats(y, t, period / ratio, sps) < in - 0.2)
         ++breaks;
   }
   INFO(semitones << " semitones up: " << breaks << " breaks");
   CHECK(breaks == 0);
}

TEST_CASE("bacf_pitch_shifter: a hammer-on plays once",
   "[bacf_pitch_shifter]")
{
   // A note that changes with no pick, at 16 points of the splice cycle.
   // Once the new note is the louder of the two in the output, the old one
   // must not come back: a long jump would play the change again.
   float const sps = 44100;
   auto const semitones = GENERATE(5.0f, 11.5f);
   auto const ratio = std::exp2(semitones / 12);
   auto const low = 220.0, high = 293.7;

   int twice = 0;
   for (int k = 0; k != 16; ++k)
   {
      auto const change = std::size_t((0.5 + k * 0.0011) * sps);
      auto const end = change + std::size_t(0.15 * sps);
      q::bacf_pitch_shifter shifter{sps};
      std::vector<float> y(end);
      double phase = 0;
      for (std::size_t t = 0; t != end; ++t)
      {
         phase += 2 * std::numbers::pi * (t < change ? low : high) / sps;
         y[t] = shifter(
            float(0.4 * std::sin(phase) + 0.2 * std::sin(2 * phase)), ratio);
      }

      // The level of f over 16 ms (Hann)
      auto const n = std::size_t(0.016 * sps);
      auto const level = [&](std::size_t from, double f)
      {
         double re = 0, im = 0;
         for (std::size_t i = 0; i != n; ++i)
         {
            auto const u = 2 * std::numbers::pi * i;
            auto const s = y[from + i] * (1 - std::cos(u / n));
            re += s * std::cos(u * f / sps);
            im += s * std::sin(u * f / sps);
         }
         return std::hypot(re, im);
      };
      bool changed = false, back = false;
      for (auto t = change; t + n < end; t += std::size_t(0.002 * sps))
      {
         auto const is = level(t, high * ratio) / level(t, low * ratio);
         changed |= is > 2;
         back |= changed && is < 1;
      }
      REQUIRE(changed);
      twice += back;
   }
   INFO(semitones << " semitones up: " << twice << " of 16 played twice");
   CHECK(twice == 0);
}

TEST_CASE("bacf_pitch_shifter: a dying note is not heard again",
   "[bacf_pitch_shifter]")
{
   // Staccato notes, bent up: a jump back to where the note was louder
   // plays some of it again, a fast echo. The output rises by 6 dB within
   // 15 ms only where the input did in the 50 ms before.
   float sps;
   auto const x = load("GStaccato", sps);
   auto const semitones = GENERATE(5.0f, 11.5f);
   auto const y = shift(x, std::exp2(semitones / 12), sps);

   auto const ms = std::size_t(0.001 * sps);
   std::vector<double> in, out;
   for (std::size_t t = 0; t + 6 * ms <= x.size(); t += ms)
   {
      in.push_back(rms(x, t, t + 6 * ms));
      out.push_back(rms(y, t, t + 6 * ms));
   }
   auto const rise = [](std::vector<double> const& v, std::size_t i)
   {
      return v[i] / (*std::min_element(&v[i-15], &v[i]) + 1e-9);
   };

   auto const loud = *std::max_element(out.begin(), out.end());
   int echoes = 0;
   std::size_t played = 0;                      // the input's last rise
   for (std::size_t i = 15; i < out.size(); ++i)
   {
      if (rise(in, i) > 1.8)
         played = i;
      if (i > played + 50 && out[i] > 0.0056 * loud && rise(out, i) > 2)
         ++echoes;
   }
   INFO(semitones << " semitones up: " << echoes << " ms of echoes");
   CHECK(echoes == 0);
}

TEST_CASE("bacf_pitch_shifter: unshifted, the input itself",
   "[bacf_pitch_shifter]")
{
   float sps;
   auto x = load("1a-Low-E", sps);
   auto y = shift(x, 1.0f, sps);
   for (std::size_t t = 0; t != x.size(); ++t)
      REQUIRE(y[t] == x[t]);
}

TEST_CASE("bacf_pitch_shifter: at rest, the next pick plays dry",
   "[bacf_pitch_shifter]")
{
   // A dive from the pick on, back to unison a second later: the read
   // stays behind until the next pick, which returns it to the input
   // within the pre-roll's crossfade.
   float sps;
   auto x = load("1a-Low-E", sps);
   x.resize(std::size_t(3.0 * sps));
   x.insert(x.end(), x.begin(), x.end());

   q::transient_detector detector{sps};
   std::size_t second = 0;
   for (auto t = std::size_t(3.0 * sps); t != x.size() && !second; ++t)
   {
      if (detector(x[t]))
         second = t;
   }
   REQUIRE(second > std::size_t(3.9 * sps));

   q::bacf_pitch_shifter shifter{sps};
   auto const dive = std::size_t(1.0 * sps);
   auto const rest = std::size_t(2.0 * sps);
   std::vector<float> y(x.size());
   for (std::size_t t = 0; t != x.size(); ++t)
      y[t] = shifter(x[t], t >= dive && t < rest ? 0.5f : 1.0f);

   bool behind = false;
   for (auto t = rest; t != rest + std::size_t(0.1 * sps); ++t)
      behind = behind || y[t] != x[t];
   REQUIRE(behind);

   auto const dry = second + std::size_t(0.001 * sps);
   for (auto t = dry; t != x.size(); ++t)
      REQUIRE(y[t] == x[t]);
}

TEST_CASE("bacf_pitch_shifter: a bend in a near-silence does no harm",
   "[bacf_pitch_shifter]")
{
   // A host's silence may be a tiny signal, not zeros: here at the Nyquist
   // frequency, from 1e-10 down. A bend in it splices on almost no energy.
   constexpr float sps = 48000;
   auto const quiet = std::size_t(1.0 * sps);
   auto const again = std::size_t(2.0 * sps);
   auto const end = std::size_t(3.0 * sps);

   for (auto level : {1e-10f, 1e-12f, 1e-15f})
   {
      for (auto ratio : {0.5f, 0.7f, 1.4f, 2.0f})
      {
         q::bacf_pitch_shifter shifter{sps};
         double sum = 0;
         bool finite = true;
         for (std::size_t t = 0; t != end && finite; ++t)
         {
            bool const silent = t >= quiet && t < again;
            bool const bent = silent && t >= quiet + std::size_t(0.3 * sps)
               && t < quiet + std::size_t(0.9 * sps);
            auto const tone = 0.2f * float(
               std::sin(2 * std::numbers::pi * 110.0 * t / sps));
            auto const hush = t & 1 ? level : -level;
            auto const y = shifter(
               silent ? hush : tone, bent ? ratio : 1.0f);

            finite = std::isfinite(y);
            if (t >= end - std::size_t(0.5 * sps))
               sum += y * y;
         }
         INFO("level " << level << ", ratio " << ratio);
         REQUIRE(finite);
         REQUIRE_THAT(std::sqrt(sum / (0.5 * sps))
          , WithinRel(0.2 / std::numbers::sqrt2, 0.02));
      }
   }
}

TEST_CASE("bacf_pitch_shifter: reset starts afresh", "[bacf_pitch_shifter]")
{
   float sps;
   auto x = load("1a-Low-E", sps);
   x.resize(std::size_t(2.0 * sps));
   q::bacf_pitch_shifter shifter{sps};
   for (auto s : x)
      shifter(s, 2.0f);
   shifter.reset();
   auto fresh = shift(x, 2.0f, sps);
   for (std::size_t t = 0; t != x.size(); ++t)
      REQUIRE(shifter(x[t], 2.0f) == fresh[t]);
}
