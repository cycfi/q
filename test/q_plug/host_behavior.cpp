/*=============================================================================
   Copyright (c) 2019-2026 Joel de Guzman

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
// The built plugins in a host that behaves as DAWs do, and how they sound
// there. The validators check that a plugin keeps to the rules and does not
// crash; these check that it still sounds right. A bug found in a DAW gets
// a test here, so it cannot come back.
#define CATCH_CONFIG_MAIN
#include "awkward_host.hpp"
#include <numbers>

using namespace q_plug_test;

namespace
{
   constexpr double rates[] = {44100, 48000, 96000, 192000};

   // Each plugin's parameters, by the ids it gives the host
   enum gain_id : clap_id { volume = 1 };
   enum delay_id : clap_id { delay_time = 1, feedback = 2 };
   enum bender_id : clap_id { pull_up = 2, formants = 4, bend = 7 };

   // A plugin under test: settings that differ from its defaults, and a
   // change to make while it plays. The settings make its sound depend on
   // nothing but its input: Q Bender's formants are learned on a thread of
   // their own, so no two runs would be alike with them on.
   struct product
   {
      char const*             name;
      changes                 settings;
      change                  move;
   };

   std::vector<product> const products =
   {
      {"QPlug Gain", {{0, volume, -6.0}}, {0, volume, 3.0}}
    , {"QPlug Delay", {{0, delay_time, 0.05}, {0, feedback, 40.0}}
       , {0, feedback, 80.0}}
    , {"Q Bender", {{0, pull_up, 7.0}, {0, formants, 0.0}}
       , {0, bend, 1.0}}
   };

   // A sine, 0.5 at its peak
   samples tone(double f, double seconds, double sps)
   {
      samples s(std::size_t(seconds * sps));
      auto const step = 2 * std::numbers::pi * f / sps;
      for (std::size_t i = 0; i != s.size(); ++i)
         s[i] = float(0.5 * std::sin(step * double(i)));
      return s;
   }

   // What a DAW sends for silence: zeros, or a tiny signal, here at the
   // Nyquist frequency.
   samples silence(float level, double seconds, double sps)
   {
      samples s(std::size_t(seconds * sps));
      for (std::size_t i = 0; i != s.size(); ++i)
         s[i] = i & 1 ? level : -level;
      return s;
   }

   samples last(samples const& s, std::size_t n)
   {
      REQUIRE(s.size() >= n);
      return {s.end() - n, s.end()};
   }

   float peak(samples const& s)
   {
      float most = 0;
      for (auto x : s)
         most = std::max(most, std::abs(x));
      return most;
   }

   // From the upward zero crossings, each placed between its two samples
   double frequency(samples const& s, double sps)
   {
      double first = 0, last = 0;
      int count = 0;
      for (std::size_t i = 1; i != s.size(); ++i)
      {
         if (s[i - 1] < 0 && s[i] >= 0)
         {
            last = double(i) - s[i] / double(s[i] - s[i - 1]);
            if (count++ == 0)
               first = last;
         }
      }
      return count > 2 ? (count - 1) * sps / (last - first) : 0.0;
   }

   // A tone, with the product's change made partway, at an odd frame
   audio play_through(track& t, product const& p, double sps)
   {
      auto const in = tone(220, 0.3, sps);
      auto move = p.move;
      move.frame = in.size() / 3 + 1;
      return t.play({in}, {move});
   }
}

////////////////////////////////////////////////////////////////////////////////
// Every plugin
////////////////////////////////////////////////////////////////////////////////
TEST_CASE("The sound is the same whatever the block sizes")
{
   for (auto const& p : products)
   {
      for (auto sps : rates)
      {
         INFO(p.name << " at " << sps);
         track even{p.name, {.sps = sps, .settings = p.settings}};
         track odd{p.name, {
            .sps = sps
          , .blocks = {1, 64, 511, 37, 1024, 256, 3}
          , .settings = p.settings}};

         auto const a = play_through(even, p, sps);
         auto const b = play_through(odd, p, sps);
         CHECK(peak(a[0]) > 0.1f);
         CHECK(a == b);
      }
   }
}

TEST_CASE("The sound is the same with one buffer for input and output")
{
   for (auto const& p : products)
   {
      INFO(p.name);
      track two{p.name, {.settings = p.settings}};
      track one{p.name, {.in_place = true, .settings = p.settings}};
      CHECK(play_through(two, p, 48000) == play_through(one, p, 48000));
   }
}

TEST_CASE("A change made partway through a block lands on its frame")
{
   for (auto const& p : products)
   {
      INFO(p.name);
      auto const in = tone(220, 0.3, 48000);
      auto move = p.move;
      move.frame = in.size() / 3 + 1;

      track moved{p.name, {.settings = p.settings}};
      track still{p.name, {.settings = p.settings}};
      auto const a = moved.play({in}, {move})[0];
      auto const b = still.play({in})[0];

      auto const at = std::mismatch(a.begin(), a.end(), b.begin()).first;
      auto const frame = std::size_t(at - a.begin());
      CHECK(frame >= move.frame);
      CHECK(frame != a.size());
   }
}

TEST_CASE("Restarted at another rate, it sounds like new")
{
   for (auto const& p : products)
   {
      INFO(p.name);
      track used{p.name, {.sps = 48000, .settings = p.settings}};
      play_through(used, p, 48000);
      used.set(p.settings);
      if (p.move.id == bend)
         used.set({{0, bend, 0.0}});
      used.restart(96000);

      track fresh{p.name, {.sps = 96000, .settings = p.settings}};
      CHECK(play_through(used, p, 96000) == play_through(fresh, p, 96000));
   }
}

TEST_CASE("Reset while it plays, it sounds like new")
{
   for (auto const& p : products)
   {
      INFO(p.name);
      track used{p.name, {.settings = p.settings}};
      used.play({tone(330, 0.25, 48000)});
      used.reset();

      track fresh{p.name, {.settings = p.settings}};
      CHECK(play_through(used, p, 48000) == play_through(fresh, p, 48000));
   }
}

TEST_CASE("A project saved and opened again sounds the same")
{
   for (auto const& p : products)
   {
      INFO(p.name);
      track before{p.name, {.settings = p.settings}};
      before.play({tone(220, 0.1, 48000)});
      track after{p.name, {.state = before.save()}};
      for (auto const& s : p.settings)
         CHECK(after.value(s.id) == Approx(s.value));

      track fresh{p.name, {.settings = p.settings}};
      CHECK(play_through(after, p, 48000) == play_through(fresh, p, 48000));
   }
}

TEST_CASE("After a silence, the next note sounds as the first did")
{
   constexpr double sps = 48000;
   auto const note = tone(220, 0.5, sps);
   for (auto const& p : products)
   {
      for (auto level : {0.0f, 1e-10f, 1e-15f})
      {
         INFO(p.name << ", silence at " << level);
         track t{p.name, {.settings = p.settings}};
         auto const first = t.play({note})[0];
         auto const hush = t.play({silence(level, 2, sps)})[0];
         CHECK(peak(last(hush, 4800)) < 1e-6f);
         auto const next = t.play({note})[0];
         CHECK(peak(last(next, 4800))
            == Approx(peak(last(first, 4800))).epsilon(0.01));
      }
   }
}

// Some DAWs stop calling a plugin on a silent track, whatever it says.
TEST_CASE("After a spell without calls, the next note sounds")
{
   constexpr double sps = 48000;
   auto const note = tone(220, 0.5, sps);
   for (auto const& p : products)
   {
      INFO(p.name);
      track t{p.name, {.settings = p.settings}};
      auto const first = t.play({note})[0];
      t.play({silence(0, 0.5, sps)});
      t.pass(60);
      auto const next = t.play({note})[0];
      CHECK(peak(last(next, 4800))
         == Approx(peak(last(first, 4800))).epsilon(0.01));
   }
}

////////////////////////////////////////////////////////////////////////////////
// Gain
////////////////////////////////////////////////////////////////////////////////
TEST_CASE("Gain: the level is what the fader says")
{
   struct { double db; float gain; } const cases[] =
   {
      {-144, 0.0f}, {-20, 0.1f}, {-6, 0.501187f}, {0, 1.0f}, {10, 3.162278f}
   };

   for (auto sps : rates)
   {
      auto const in = tone(220, 0.1, sps);
      for (auto [db, gain] : cases)
      {
         INFO(db << " dB at " << sps);
         track t{"QPlug Gain", {.sps = sps, .settings = {{0, volume, db}}}};
         auto const out = t.play({in})[0];
         float worst = 0;
         for (std::size_t i = 0; i != in.size(); ++i)
            worst = std::max(worst, std::abs(out[i] - in[i] * gain));
         CHECK(worst < 1e-4f);
      }
   }
}

////////////////////////////////////////////////////////////////////////////////
// Delay
////////////////////////////////////////////////////////////////////////////////
TEST_CASE("Delay: each echo comes on time, at its level")
{
   for (auto sps : rates)
   {
      for (auto time : {0.01, 0.25, 1.0})
      {
         INFO(time << " s at " << sps);
         track t{"QPlug Delay", {.sps = sps, .settings = {
            {0, delay_time, time}, {0, feedback, 50.0}}}};

         auto const gap = std::size_t(std::lround(time * sps));
         samples click(gap * 5 / 2);
         click[0] = 1.0f;
         auto const out = t.play({click})[0];

         CHECK(out[0] == Approx(1.0f));
         CHECK(out[gap] == Approx(0.5f).epsilon(0.01));
         CHECK(out[2 * gap] == Approx(0.25f).epsilon(0.01));
         auto rest = out;
         rest[0] = rest[gap] = rest[2 * gap] = 0.0f;
         CHECK(peak(rest) < 0.01f);
      }
   }
}

////////////////////////////////////////////////////////////////////////////////
// Q Bender
////////////////////////////////////////////////////////////////////////////////
TEST_CASE("Q Bender: both channels of a stereo track follow the bend")
{
   for (auto sps : rates)
   {
      for (auto wheel : {-1.0, 0.0, 1.0})
      {
         INFO("wheel at " << wheel << ", " << sps);
         track t{"Q Bender", {
            .sps = sps, .channels = 2, .settings = {{0, bend, wheel}}}};
         auto const out = t.play({tone(220, 0.6, sps), tone(330, 0.6, sps)});

         auto const n = std::size_t(sps * 0.3);
         auto const ratio = std::exp2(wheel);
         CHECK(frequency(last(out[0], n), sps)
            == Approx(220 * ratio).epsilon(0.01));
         CHECK(frequency(last(out[1], n), sps)
            == Approx(330 * ratio).epsilon(0.01));
         CHECK(peak(last(out[0], n)) > 0.3f);
         CHECK(peak(last(out[1], n)) > 0.3f);
      }
   }
}

// Nuendo sends 1e-10 for silence. A bend in it once left the plugin mute.
TEST_CASE("Q Bender: a bend in a near silence does no harm")
{
   constexpr double sps = 48000;
   auto const note = tone(110, 0.5, sps);
   auto const frames = std::size_t(sps);
   for (auto level : {1e-10f, 1e-12f, 1e-15f})
   {
      for (auto wheel : {-1.0, -0.5, 0.5, 1.0})
      {
         INFO("silence at " << level << ", wheel at " << wheel);
         track t{"Q Bender"};
         t.play({note});
         t.play({silence(level, 1.5, sps)}
          , {{frames / 3, bend, wheel}, {frames, bend, 0.0}});
         auto const next = last(t.play({note})[0], 9600);
         CHECK(peak(next) == Approx(0.5f).epsilon(0.02));
         CHECK(frequency(next, sps) == Approx(110).epsilon(0.01));
      }
   }
}

// A host stops calling when the plugin says it may, and calls again for
// the next note, or when the wheel moves.
TEST_CASE("Q Bender: it sleeps through a long silence, and wakes in tune")
{
   constexpr double sps = 48000;
   auto const note = tone(220, 0.5, sps);
   for (auto level : {0.0f, 1e-10f})
   {
      INFO("silence at " << level);
      track t{"Q Bender", {.settings = {{0, bend, 1.0}}}};
      t.play({note});
      auto const hush = t.play({silence(level, 5, sps)})[0];
      CHECK(peak(last(hush, 4800)) == 0.0f);
      CHECK(t.asleep());
      t.pass(60);
      auto const same = last(t.play({note})[0], 9600);
      CHECK(frequency(same, sps) == Approx(440).epsilon(0.01));

      t.play({silence(level, 5, sps)});
      CHECK(t.asleep());
      t.pass(60);
      t.set({{0, bend, -1.0}});
      auto const moved = last(t.play({note})[0], 9600);
      CHECK(frequency(moved, sps) == Approx(110).epsilon(0.01));
   }
}
