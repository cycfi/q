/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#if !defined(Q_EXPERIMENTS_WAVEGUIDE_STRINGS_HPP)
#define Q_EXPERIMENTS_WAVEGUIDE_STRINGS_HPP

#include <q/midi/ump_processor.hpp>
#include <q/support/literals.hpp>
#include <q/synth/gen/noise_gen.hpp>
#include <q/synth/gen/hann_gen.hpp>
#include <q/synth/sin_osc.hpp>
#include <q/fx/biquad.hpp>
#include <q/fx/map.hpp>
#include <q/fx/eq_matcher.hpp>
#include <q/fft/lpc_fit.hpp>
#include <q/synth/va/saw_osc.hpp>
#include <q/synth/va/triangle_osc.hpp>
#include <q/synth/exciter.hpp>
#include <q/synth/string_waveguide.hpp>
#include <q/synth/waveguide_junction.hpp>
#include <q/fx/envelope.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// The waveguide strings of the Ascend clip players: the clip's events,
// gathered in play order, what a trigger feeds a string, and the string
// voice. Shared by experiment_waveguide_midi_2 (offline, an A/B against the
// take) and waveguide_live (a QPlug instrument, its knobs live).
///////////////////////////////////////////////////////////////////////////////

namespace q = cycfi::q;
namespace midi = q::midi_2_0;
using namespace q::literals;

constexpr int num_strings = 6;

// The exciter's articulations (Assignable Per-Note Controller #1).
namespace art
{
   constexpr int attack = 0, legato = 1, soft = 2, damp = 3, sympathetic = 4,
      harmonic = 5, coupled = 6;
}

///////////////////////////////////////////////////////////////////////////////
// The clip's events, gathered in play order with their sample times.
///////////////////////////////////////////////////////////////////////////////
struct event
{
   enum kind_t { on, off, pitch, amplitude, articulation };

   std::size_t    time;
   int            group;
   int            channel;
   kind_t         kind;
   int            key;
   double         value;
};

struct gather : midi::processor
{
   using midi::processor::operator();

   void operator()(midi::note_on const& m, std::size_t t)
   {
      add(t, m, event::on, m.velocity());
   }

   void operator()(midi::note_off const& m, std::size_t t)
   {
      add(t, m, event::off, 0);
   }

   // Pitch 7.25: MIDI note units, 7 bits of semitone, 25 of fraction.
   void operator()(midi::registered_per_note_controller const& m,
      std::size_t t)
   {
      if (m.index() == 3 && m.group() == 0)
         add(t, m, event::pitch, m.value() / double(1 << 25));
   }

   // Assignable #1: the amplitude on the resonator (dB, bipolar around
   // 0x80000000 in 1/65536 dB), the articulation on the exciter.
   void operator()(midi::assignable_per_note_controller const& m,
      std::size_t t)
   {
      if (m.index() != 1)
         return;
      if (m.group() == 0)
         add(t, m, event::amplitude,
            (double(m.value()) - 2147483648.0) / 65536.0);
      else
         add(t, m, event::articulation, m.value());
   }

   template <typename M>
   void add(std::size_t t, M const& m, event::kind_t k, double v)
   {
      if (m.channel() < num_strings)
         events.push_back({t, m.group(), m.channel(), k, m.key(), v});
   }

   std::vector<event> events;
};

///////////////////////////////////////////////////////////////////////////////
// What a trigger feeds the string. A body IR is commuted synthesis (string
// and body are linear, so the body's response can pluck the string instead
// of filtering its output). A grain is one recorded cycle of a pick,
// grain_<string><a|b|c>-*.wav for the open string, 12th and 24th fret,
// stretched to the period. A triangle, sawtooth, half sine or Hann is a
// positive pulse w open periods wide, from Q's generators (the triangle and
// sawtooth band-limited, so their corners do not alias).
///////////////////////////////////////////////////////////////////////////////
struct excitation
{
   enum kind_t { noise, body, grain, triangle, sawtooth, half_sine, hann, additive };
   using grain_set = std::array<std::vector<float>, 3>;

   // The seed, rung if asked, at a peak of 1: the pick at full strength,
   // whatever the pitch. With a pluck point the string reflects it
   // (q::string_waveguide), so a pulse stays positive. The velocity is 0
   // to 1, below 0 when unknown.
   void operator()(std::vector<float>& b, std::size_t period,
      float open_period, int string, float fret, float velocity,
      q::white_noise_gen& gen) const
   {
      shape(b, period, open_period, string, fret, gen);
      if (ring_hz > 0)
         ring(b, ring_at(velocity));
      if (!modes.empty())
         resonate(b);
      normalize(b);
   }

   // The same burst at every pick: a pulse at a pluck point, or the body,
   // its ring fixed. The others take the note's period, fret or fresh
   // noise.
   bool fixed() const
   {
      auto const pulse = kind == triangle || kind == sawtooth
         || kind == half_sine || kind == hann;
      return ((pulse && pluck > 0) || kind == body) && ring_soft_hz <= 0;
   }

   static void normalize(std::vector<float>& b)
   {
      float peak = 0;
      for (auto v : b)
         peak = std::max(peak, std::abs(v));
      if (peak > 0)
      {
         for (auto& v : b)
            v /= peak;
      }
   }

   // A body mode: a resonance at f, its Q, at gain g of the seed at f.
   struct mode
   {
      float f, q, g;
   };

   // The body: the seed plus each mode's resonance of it (q::bandpass_cpg,
   // 0 dB at its peak, times its gain), in parallel, rung out over five of
   // the slowest mode's time constants. Commuted: the body is linear, so it
   // may shape the excitation instead of the output.
   void resonate(std::vector<float>& b) const
   {
      float tau = 0;
      for (auto const& m : modes)
         tau = std::max(tau, float(m.q / (q::pi * m.f)));
      auto const n = b.size();
      b.resize(n + std::size_t(5 * tau * sps), 0.0f);
      std::vector<q::bandpass_cpg> bp;
      for (auto const& m : modes)
         bp.emplace_back(q::frequency{double(m.f)}, sps, m.q);
      for (auto& v : b)
      {
         auto y = v;
         for (std::size_t k = 0; k != bp.size(); ++k)
            y += modes[k].g * bp[k](v);
         v = y;
      }
   }

   // The ring's frequency: ring_hz, or with ring_soft_hz, from that for a
   // soft attack to ring_hz for a hard one (log), by its velocity over the
   // clips' attack range, soft_v to hard_v (-42 to -12 dB: the clips'
   // velocity is the attack's level, -96 to 0 dB over 0 to 1); unknown
   // velocities in the middle. ring_vel is how much of that range velocity
   // moves: 0 holds the ring at ring_hz, 1 the whole way.
   static constexpr float soft_v = 54.0f / 96, hard_v = 84.0f / 96;

   float ring_at(float velocity) const
   {
      if (ring_soft_hz <= 0)
         return ring_hz;
      auto const v = velocity >= 0? velocity : 0.5f * (soft_v + hard_v);
      auto const t = std::clamp((v - soft_v) / (hard_v - soft_v), 0.0f, 1.0f);
      auto const down = ring_vel * (1 - t);
      return float(ring_hz * std::pow(ring_soft_hz / ring_hz, down));
   }

   // Ringing: the seed through a resonant lowpass (q::lowpass at f with Q
   // ring_q), its tail let ring out over five time constants.
   void ring(std::vector<float>& b, float f) const
   {
      auto const tau = ring_q / (q::pi * f);
      b.resize(b.size() + std::size_t(5 * tau * sps), 0.0f);
      q::lowpass lp{q::frequency{double(f)}, sps, ring_q};
      for (auto& v : b)
         v = lp(v);
   }

   void shape(std::vector<float>& b, std::size_t period, float open_period,
      int string, float fret, q::white_noise_gen& gen) const
   {
      switch (kind)
      {
         case additive:
         {
            // One period of the note's harmonics under Nyquist, sines, the
            // k-th at tilt dB per octave from the fundamental.
            b.assign(period, 0.0f);
            auto const kmax = (period - 1) / 2;
            for (std::size_t k = 1; k <= kmax; ++k)
            {
               auto const a = float(std::pow(10, tilt * std::log2(k) / 20));
               q::phase_iterator ph{q::frequency{double(k)}, float(period)};
               for (auto& v : b)
                  v += a * q::sin(ph++);
            }
            return;
         }

         case body:
            b = ir;
            return;

         case grain:
         {
            auto const& g = grains[string][fret < 6? 0 : fret < 18? 1 : 2];
            b.assign(period, 0.0f);
            for (std::size_t j = 0; j != period; ++j)
            {
               auto const x = double(j) * (g.size() - 1) / period;
               auto const i = std::size_t(x);
               auto const f = float(x - i);
               b[j] = g[i] + f * (g[i + 1] - g[i]);
            }
            return;
         }

         case triangle:
         case sawtooth:
         case half_sine:
         case hann:
         {
            // A positive pulse n = w open periods wide, from Q's generators
            // at one sample per second: q::hann_gen over n, q::sin_cos_gen's
            // sine over half a cycle in n, and one cycle in n of the band-
            // limited q::triangle_osc (from its trough, peaking at apex of
            // the way: a triangle at 0.5, a sawtooth toward 1, a reversed one
            // toward 0) or q::saw, lifted to
            // 0..1. The saw starts a sample into its cycle, where its
            // band-limiting step from the cycle before has passed, and runs
            // one sample past n so its fall back to 0 is band-limited too. Without a pluck position, its mean is removed
            // and it is turned to start where it crosses zero going up.
            b.assign(period + 2, 0.0f);
            auto const n = std::clamp<std::size_t>(
               std::lround(width * open_period), 2, period);
            auto const len = kind == sawtooth? n + 1 : n;
            q::hann_gen hann_lobe{q::duration{double(n)}, 1.0f};
            q::sin_cos_gen sine{q::frequency{0.5 / n}, 1.0f};
            q::triangle_osc const tri{apex};
            q::phase_iterator ph{q::frequency{1.0}, float(n)};
            if (kind == triangle)                     // from the trough
               ph._phase = q::frac_to_phase(1.0f - tri.symmetry() / 2);
            else if (kind == sawtooth)
               ph._phase = ph._step;
            float mean = 0;
            for (std::size_t j = 0; j != len; ++j)
            {
               switch (kind)
               {
                  case hann:     b[j] = hann_lobe(); break;
                  case triangle: b[j] = 0.5f * (tri(ph++) + 1); break;
                  case sawtooth: b[j] = 0.5f * (q::saw(ph++) + 1); break;
                  default:       b[j] = float(sine().first);
               }
               mean += b[j];
            }
            if (pluck > 0)
            {
               b.resize(len);
               return;
            }
            b.resize(period);
            mean /= period;
            for (auto& v : b)
               v -= mean;
            auto const z = std::find_if(b.begin(), b.end(),
               [](float v) { return v > 0; });
            std::rotate(b.begin(),
               z == b.begin()? z : z - 1 + (-*(z - 1) > *z), b.end());
            return;
         }

         default:
            b.assign(period, 0.0f);
            for (auto& v : b)
               v = gen();
      }
   }

   kind_t                              kind = noise;
   std::vector<float>                  ir;
   std::array<grain_set, num_strings>  grains;
   float                               width = 0.04f;
   float                               pluck = 0.0f;
   float                               apex = 0.5f;
   float                               tilt = -6.0f;
   float                               ring_hz = 0.0f;
   float                               ring_q = 0.0f;
   float                               ring_soft_hz = 0.0f;
   float                               ring_vel = 1.0f;
   std::vector<mode>                   modes;
   float                               sps = 44100.0f;
};

///////////////////////////////////////////////////////////////////////////////
// One string: the waveguide, the excitation it is fed and the envelope
// tracker. The waveguide is plucked and read where the options say: by
// default it is driven and read at the bridge.
///////////////////////////////////////////////////////////////////////////////
struct string_voice
{
   static constexpr float max_gain = 10.0f;        // the tracker's ceiling
   static constexpr float fall_slack = 1.06f;      // 0.5 dB: a falling note's ripple
   static constexpr float fade_s = 0.005f;         // a re-picked ring's fade
   static constexpr float slack = 2.0f;            // semitones under open
   static constexpr float splice_st = 0.5f;        // a jump, not a glide
   static constexpr int frets = 36;                // the table of gives
   static constexpr float rise_s = 0.001f;         // a held string's fade-in

   // The voices share one noise generator, so no two bursts are alike.
   string_voice(float sps, q::white_noise_gen& noise,
      excitation const& exc, int index, float open_pitch)
    : strings{   // their decay: set_decay
         q::string_waveguide{
            q::frequency{note_hz(open_pitch - slack)}, sps, 30_s}
       , q::string_waveguide{
            q::frequency{note_hz(open_pitch - slack)}, sps, 30_s}
      }
    , noise{&noise}
    , exc{&exc}
    , index{index}
    , open_pitch{open_pitch}
    , midi_pitch{open_pitch}
    , smoothed{open_pitch}
    , sps{sps}
    , a_level{1.0f - std::exp(-1.0f / (0.003f * sps))}
    , a_gain{1.0f - std::exp(-1.0f / (0.001f * sps))}
    , a_close{a_gain}
    , a_pitch{1.0f - std::exp(-1.0f / (0.002f * sps))}
    , hold_release{std::exp(-1.0f / (0.003f * sps))}
    , fade_len{std::max<std::size_t>(1, std::size_t(fade_s * sps))}
    , trace_every{std::max<std::size_t>(1, std::size_t(0.010f * sps))}
    , seeds{q::exciter{sps}, q::exciter{sps}, q::exciter{sps}}
   {
      // The pluck point is a fraction of the open string; the waveguide's
      // is of its length at the lowest, slack semitones down.
      auto const k = std::pow(2.0f, -slack / 12);
      for (auto& s : strings)
         s.pluck(exc.pluck * k);
      // --track peak: hz's peak envelope, on a base 6% under open.
      auto const base = 1.0 / (note_hz(open_pitch) * 0.94);
      pk_hold = q::duration{0.6 * base};
      pk_fast = q::fast_envelope_follower{pk_hold, sps};
      pk_lp = q::peak_envelope_follower{q::duration{base}, sps};
   }

   static float note_hz(float pitch)
   {
      return 440.0f * std::pow(2.0f, (pitch - 69) / 12);
   }

   // The gate opens and closes the output, not the string: a gate that
   // closes in a dip may reopen on the same note with no new trigger, and
   // the stored amplitude already carries the string's fall.
   // With mute_s, a closed gate also damps the strings (a hand on them),
   // ringing out over mute_s, so an unplayed string does not keep
   // sympathetic energy from the bridge; open, they ring their own 30 s.
   void gate(bool on)
   {
      if (ring_out && open && !on && traced >= trace.size())
      {
         // Released: the strings themselves carry on falling at the rate
         // the level was falling (its slope over the trace, oldest at
         // trace_at), so the bridge can still drive them; a rise or a hold
         // leaves them their own 30 s.
         auto const newest = trace[(trace_at + trace.size() - 1) % trace.size()];
         auto const oldest = trace[trace_at];
         auto const span = float(trace.size() - 1) * trace_every / sps;
         auto const slope = (newest - oldest) / span;           // dB/s
         auto const t60 = slope < 0? std::clamp(-60.0f / slope, 0.05f, t60_s)
            : t60_s;
         for (auto& s : strings)
            s.decay(q::duration{double(t60)});
         // The fretting finger lifts: what still rings, and what the
         // bridge stirs, is the open string. A harmonic already is the
         // open string, in its mode: it falls at its own pitch.
         if (harm_n == 1)
            midi_pitch = open_pitch;
      }
      else if (ring_out && on && !open)
      {
         for (auto& s : strings)
            s.decay(q::duration{double(t60_s)});
         traced = 0;
      }
      open = on;
      falling = false;
      if (!on)
      {
         await_n = 0;
         waiting = false;
      }
      if (mute_s > 0 && !ring_out)
         for (auto& s : strings)
            s.decay(q::duration{double(on? t60_s : mute_s)});
   }

   // An empty string sounds only once something excites it.
   bool empty() const
   {
      return level < 1e-8f * seed_scale * seed_scale;
   }

   // A trigger: the excitation for attack and soft (soft lowpassed and
   // halved), none for legato. The excitation is the curved velocity
   // times a seed that gives a unit level on the open string: the same
   // pick at any pitch, what the string gives back its own. The tracker
   // follows the stored amplitude from the first sample, the pick's level
   // held for hold_s while the amplitude arrives; after an attack the
   // level only falls until the next trigger or gate (a plucked string
   // gets no energy after its pick). On a sounding string the pick starts on the voice's
   // other, empty string, while the ringing one fades over fade_s (the
   // pick damps it) and is then silenced: a gain changed under a ringing
   // loop would rescale it, a step and an overshoot.
   //
   // A natural harmonic (its pitch n times the open string's) is the open
   // string sounding in its n-th mode and that mode's multiples: the loop
   // runs at the note's length, seeded with the note and its second
   // partial, nothing else, with harm_loss for its loss (none by default:
   // the modes a touched node leaves ring on; the one-pole loss, tuned on
   // picked notes, took the second partial 20 dB under the raw's in a
   // second), and harm_gain over the stored amplitude.
   //
   // pitched: the clip gave this pick its pitch on the same tick. With
   // pick_scale the pick is then scaled by what its fret gives of it
   // (gives), so the note starts at its level. Without one the pick
   // sounds at the pitch standing, unless the string cannot hold a pick
   // there (holds): then pick_open makes it on the open string, the
   // longest, and the pitch that follows only shortens the string. With
   // none in the attack's own length, the one that stood is taken.
   void trigger(int articulation, float velocity, bool pitched = false)
   {
      await_n = 0;
      waiting = false;
      if ((pick_open || pick_none || pick_scale) && exc->fixed())
         prime();
      // A gate that has just opened stands at its key, the open string:
      // no pitch of the note's has come yet, so with pick_fresh this pick
      // has none either, whatever the key can hold.
      auto const unheld = !pitched && articulation != art::legato
         && articulation != art::harmonic
         && ((pick_fresh && keyed) || !holds(midi_pitch - open_pitch));
      if (pick_none && unheld)
      {
         // No pitch: the pick's first pulse sounds, the same at any pitch
         // (it leaves before anything returns from the open string's far
         // end), and the string waits for the note's pitch (pitch_came).
         refused = midi_pitch;
         midi_pitch = open_pitch;
         waiting = true;
         since_pick = rise_n = 0;
         wait_n = std::size_t((2 / open_hz() + 0.010f) * sps);
      }
      else if (pick_open && unheld)
      {
         standing = midi_pitch;
         midi_pitch = open_pitch;
         await_n = std::size_t((2 / open_hz() + 0.010f) * sps);
      }
      auto const scaled = pick_scale && pitched;
      auto const hz = 440.0f * std::pow(2.0f, (midi_pitch - 69) / 12);
      auto const period = std::size_t(sps / hz);
      auto const open_period = sps / open_hz();
      // The harmonic tag is a hint: at the 12th fret (mode 2) the regular
      // note has the harmonic's partials and sounded more natural (Joel,
      // Natalia take 82 against 83), so the harmonic voice plays from mode 3.
      harm_n = articulation == art::harmonic?
         std::max(1, int(std::lround(hz / open_hz()))) : 1;
      if (harm_n < 3)
      {
         harm_n = 1;
         if (articulation == art::harmonic)
            articulation = art::attack;
      }
      auto const loop_hz = hz;
      harm_t = 0;
      harm_hz = hz;
      harm_bp.config(q::frequency{2.0 * hz}, sps, 4.0);
      driven = false;
      falling = articulation == art::attack || articulation == art::harmonic;
      cap = 0.0f;
      settle_n = std::size_t((2 * open_period / sps + 0.010f) * sps);
      if (articulation == art::legato)
      {
         seeds[now].stop();
         return;
      }
      {
         smoothed = midi_pitch;     // a new pick starts on its own pitch
         scale_loss();
         click.clear();
         click_pos = 0;
         if (harm_n > 1)
         {
            // Its click, played once to the output (in the lossless loop it
            // would ring on): a narrow negative pulse harm_click_s wide, as
            // the raw's pluck at the node shows (the regular pluck's pulse,
            // positive and 0.8 ms wide, looked nothing like it); scaled
            // below once the level is known.
            {
               auto const w = std::max<std::size_t>(2, std::size_t(harm_click_s * sps));
               click.assign(w, 0.0f);
               for (std::size_t j = 0; j != w; ++j)
                  click[j] = -std::sin(q::pi * (j + 0.5f) / w);
            }
         }
         // A harmonic's loop is the note's own length (it holds only the
         // note's multiples; an open-length loop took the open string's
         // modes too, the octave below 26 dB over the raw's), seeded with
         // one period of the note and its second partial harm2_db under it,
         // all at once (its fractional last sample weighted, so it fits the
         // loop): the regular pluck left Fabio's 7th and 5th-fret harmonics'
         // second partial 6 to 8 dB over the raw's, an octave up. Fitted
         // to them.
         if (harm_n > 1)
         {
            auto const loop_p = sps / loop_hz;
            auto const whole = std::size_t(loop_p);
            auto const frac = float(loop_p - whole);
            std::vector<float> b(whole + 1, 0.0f);
            auto const a2 = float(std::pow(10, harm2_db / 20));
            for (std::size_t j = 0; j != b.size(); ++j)
            {
               auto const w = 2 * q::pi * float(j) / loop_p;
               b[j] = (std::sin(w) + a2 * std::sin(2 * w))
                  * (j == whole? frac : 1.0f);
            }
            now = 2;
            seeds[now].shape(std::move(b));
         }
         else if (exc->fixed())
         {
            prime();
            now = articulation == art::soft? 1 : 0;
         }
         else
         {
            std::vector<float> b;
            (*exc)(b, period, open_period, index, midi_pitch - open_pitch,
               velocity, *noise);
            if (articulation == art::soft)
               soften(b);
            now = 2;
            seeds[now].shape(std::move(b));
         }
      }
      {
         // The pick's level: the curved velocity for an attack (the
         // stored amplitude, if higher), held for hold_s; the stored
         // amplitude for a soft note, a harmonic or an unknown velocity.
         auto const pick_hit = velocity >= 0 && articulation != art::soft
            && harm_n == 1;
         auto const pick = pick_hit?
            std::max(curve(velocity), aim()) : aim();
         if (pick_hit && !track_peak)
         {
            hold = pick;
            hold_n = std::size_t(hold_s * sps);
         }
         // A unit pick gives a unit level on the open string, the string's
         // own constant (precomputed for a fixed burst): a note gives what
         // its length makes of it. A harmonic's seed is the note's period,
         // so it is measured there, after the seed.
         auto& seed = seeds[now];
         if (harm_n > 1)
            seed.normalize(probe_string(loop_hz, false)
             , q::frequency{loop_hz}, seed.burst().size());
         else if (now == 2 && scaled)
            seed.normalize(probe_note(hz), q::frequency{hz});
         else if (now == 2)
            seed.normalize(probe_string(open_hz(), true)
             , q::frequency{open_hz()});
         if (!empty())
         {
            old_gain = gain;
            fade_n = fade_len;
            // The DC blocker goes with its string: the fading one keeps
            // its state, the new one starts clear.
            old_dc_x = dc_x;
            old_dc_y = dc_y;
            dc_x = dc_y = 0.0f;
            cur ^= 1;
            strings[cur].reset();
         }
         if (pluck_cap)
            strings[cur].pluck(pluck_for(midi_pitch - open_pitch));
         if (!click.empty())
         {
            // Its peak harm_click over the note's amplitude (an RMS: times
            // the square root of 2; with --track peak, a peak).
            auto const k = harm_click
               * (track_peak? 1.0f : std::sqrt(2.0f)) * aim();
            for (auto& v : click)
               v *= k;
         }
         // With no level known yet (a gate opening before its first
         // amplitude) the pick enters at unit level and the gain starts
         // at 0, to grow as the level arrives.
         // With pluck_cap a capped pick is scaled as one on the fret where
         // the settings' pluck point is as far along the sounding string
         // (cap_st), and none further than one on hold_st, the highest
         // fret the string holds a pick at.
         auto const fret = midi_pitch - open_pitch;
         auto const boost = scaled && harm_n == 1 && now != 2?
            1.0f / gives_at(now, pluck_cap?
               std::min({fret, cap_st(), hold_st}) : fret)
            : 1.0f;
         pick_level = (pick > 0? pick : 1.0f) * boost;
         seed.pick(pick_level);
         pulse_n = std::size_t(exc->pluck * 0.5f * open_period)
            + seed.burst().size() + 8;
         seed_scale = seed.gain();
         level = pick > 0? pick * pick : 1.0f;
         gain = pick > 0 || !tracking? 1.0f : 0.0f;
         if (track_peak)
            start_peak(pick > 0? pick : 1.0f);
      }
   }

   // --track peak: a pick's peak envelope starts at its level times
   // pick_crest, and the gain where that puts the stored amplitude.
   void start_peak(float pick)
   {
      pk_fast = q::fast_envelope_follower{pk_hold, sps};
      pk_lp = pick * pick_crest;
      if (tracking && aim() > 0)
         gain = std::min(aim() / pk_lp(), max_gain / seed_scale);
   }

   // A copy of the string to normalise a burst on, at hz (q::exciter
   // resets and tunes it); open, with the open string's loss.
   q::string_waveguide probe_string(float hz, bool open) const
   {
      auto copy = strings[cur];
      if (open && loss_open >= 0)
         copy.loss(loss_open);
      if (period_loss_db > 0)
         copy.decay(q::duration{60.0 / (period_loss_db * hz)});
      return copy;
   }

   // The clip's pitch moved. A pick waiting for one (pick_none) takes the
   // first that comes after it, the note's: the string starts there as far
   // along as it would be had it been picked there, stepped unheard, and
   // fades in over rise_s. Until then it stays at the open string's. A
   // pitch the string cannot hold a pick at (a high fret) is taken too:
   // passing it over left a note high on the string silent, since no
   // lower pitch ever came. With pluck_cap its pick is made as it is,
   // the pluck point no further than the fret; without, scaled up by what
   // the fret gives of it, which sends the pick's own pulse out too loud.
   void pitch_came(float pitch)
   {
      keyed = false;
      if (!waiting)
      {
         midi_pitch = pitch;
         return;
      }
      auto const lift = !pluck_cap && pick_scale && now != 2
         && !holds(pitch - open_pitch)?
         1.0f / gives_at(now, pitch - open_pitch) : 1.0f;
      pick_level *= lift;
      midi_pitch = smoothed = pitch;
      waiting = false;
      scale_loss();
      strings[cur].reset();
      if (pluck_cap)
         strings[cur].pluck(pluck_for(pitch - open_pitch));
      strings[cur].frequency(q::frequency{note_hz(pitch)});
      seeds[now].pick(pick_level);
      dc_x = dc_y = 0.0f;
      for (std::size_t i = 0; i != since_pick; ++i)
      {
         auto const raw = strings[cur](seeds[now]());
         auto const y = raw - dc_x + dc_r * dc_y;
         dc_x = raw;
         dc_y = y;
      }
      if (track_peak)
         start_peak(pick_level);
      else
      {
         hold = pick_level;
         hold_n = std::size_t(hold_s * sps);
      }
      rise_len = std::max<std::size_t>(1, std::size_t(rise_s * sps));
      rise_n = rise_len;
   }

   // The string at a note, to measure a burst on: its loss the note's.
   q::string_waveguide probe_note(float hz) const
   {
      auto copy = strings[cur];
      if (loss_open >= 0)
         copy.loss(loss_open / std::max(1.0f, hz / open_hz()));
      if (period_loss_db > 0)
         copy.decay(q::duration{60.0 / (period_loss_db * hz)});
      return copy;
   }

   // What a fixed burst gives st semitones up the string, the open
   // string's 1.
   float gives_at(int i, float st) const
   {
      auto const& g = gives[i];
      auto const x = std::clamp(st, 0.0f, float(g.size() - 1));
      auto const k = std::min(std::size_t(x), g.size() - 2);
      return std::max(0.05f, g[k] + (x - k) * (g[k + 1] - g[k]));
   }

   // The pluck point for a pick st semitones over open, in the waveguide's
   // unit (its length at the lowest, slack semitones under open): where
   // the settings put it, a fraction of the open string, and never past
   // the fret (pluck_cap; Joel: pick_point = min(fret_pos, pick_point)),
   // nor nearer it than pluck_clear frets: a pick close to the fretting
   // finger gives a narrow one-sided pulse.
   float pluck_for(float st) const
   {
      auto const fret_pos = std::pow(2.0f, -(st + pluck_clear) / 12);  // of the open string
      auto const at = pluck_cap? std::min(fret_pos, exc->pluck) : exc->pluck;
      return at * std::pow(2.0f, -slack / 12);
   }

   // The fret from which pluck_for() caps the pluck point: where the
   // settings' point is pluck_clear frets short of the fret.
   float cap_st() const
   {
      return std::max(0.0f, -12 * std::log2(std::max(exc->pluck, 1e-6f)) - pluck_clear);
   }

   // Whether the string st semitones up still holds a pick: it gives at
   // least half the power the open string does. Past that the fret is
   // near or beyond where the string is plucked, and the pulse no longer
   // fits.
   bool holds(float st) const
   {
      return gives[0].empty() || gives_at(0, st) >= 0.7071f;
   }

   // The fixed burst, for an attack and a soft note (lowpassed), each
   // normalised on the open string, once for the settings.
   void prime()
   {
      if (primed)
         return;
      auto const open_period = sps / open_hz();
      std::vector<float> b;
      (*exc)(b, std::size_t(open_period), open_period, index, 0.0f, -1.0f
       , *noise);
      auto soft = b;
      soften(soft);
      seeds[0].shape(std::move(b));
      seeds[1].shape(std::move(soft));
      for (int i = 0; i != 2; ++i)
         seeds[i].normalize(probe_string(open_hz(), true)
          , q::frequency{open_hz()});
      // What each fret gives of the same burst (pick_scale, pick_open).
      for (int i = 0; (pick_scale || pick_open) && i != 2; ++i)
      {
         seeds[i].pick(1.0f);
         auto const g0 = seeds[i].gain();
         seeds[i].stop();
         gives[i].clear();
         for (int f = 0; f <= frets; ++f)
         {
            auto at = seeds[i];
            auto const hz = open_hz() * std::pow(2.0f, f / 12.0f);
            at.normalize(probe_note(hz), q::frequency{hz});
            at.pick(1.0f);
            gives[i].push_back(g0 / at.gain());
         }
      }
      // The highest fret the string holds a pick at with the pluck point
      // as set: where what it gives crosses half power.
      hold_st = float(frets);
      for (std::size_t f = 1; f < gives[0].size(); ++f)
         if (gives[0][f] < 0.7071f)
         {
            auto const a = gives[0][f - 1], b = gives[0][f];
            hold_st = float(f - 1) + (a > b? (a - 0.7071f) / (a - b) : 0.0f);
            break;
         }
      primed = true;
   }

   // The settings the fixed burst depends on changed: built afresh at the
   // next pick.
   void unprime()
   {
      primed = false;
   }

   // A soft note's burst: a four-point average, halved.
   static void soften(std::vector<float>& burst)
   {
      float z1 = 0, z2 = 0, z3 = 0;
      for (auto& b : burst)
      {
         auto const s = 0.125f * (b + z1 + z2 + z3);
         z3 = z2;
         z2 = z1;
         z1 = b;
         b = s;
      }
   }

   // One sample. Joined to a junction, `outgoing` holds what it sends
   // back into each of the two strings; both are stepped every sample,
   // the silent one an empty port.
   float operator()(float const* outgoing = nullptr)
   {
      // A pick on the open string for want of its pitch: none came.
      if (await_n > 0 && --await_n == 0)
         midi_pitch = standing;
      // --retune splice: a jump of pitch is a change of length, made at
      // a seam, the loss following the new length; smaller moves glide,
      // as a bend does, once it is made.
      auto const jump = splice && !waiting
         && std::abs(midi_pitch - smoothed) > splice_st;
      if (jump)
      {
         smoothed = midi_pitch;
         scale_loss();
      }
      else if (!strings[cur].splicing() && !waiting)
      {
         smoothed += a_pitch * (midi_pitch - smoothed);
      }
      auto const hz = 440.0 * std::pow(2.0, (smoothed - 69) / 12);
      if (jump)
         strings[cur].splice(q::frequency{hz});
      else if (!strings[cur].splicing() && (!waiting || since_pick == 0))
         strings[cur].frequency(q::frequency{hz});
      if (period_loss_db > 0)
         strings[cur].decay(q::duration{60.0 / (period_loss_db * hz)});
      // A stiff string's B goes as 1 / length^2: the open string's, times
      // (f / f_open)^2; redesigned when it moves by more than 1%.
      if (stiff_open > 0)
      {
         auto const r = float(hz) / open_hz();
         auto const b = stiff_open * r * r;
         if (std::abs(b - stiff_now[cur]) > 0.01f * b)
         {
            strings[cur].stiffness(b, stiff_stages);
            stiff_now[cur] = b;
         }
      }

      auto const ex = seeds[now]();
      auto step = [&](int k, float e)
      {
         return outgoing && harm_n == 1? strings[k](e, outgoing[k]) : strings[k](e);
      };
      // The pulse's DC passes the loss untouched; blocked here (a highpass
      // near 4 Hz), the tracker never raises it to the stored level.
      auto const raw = step(cur, ex);
      auto const y = raw - dc_x + dc_r * dc_y;
      dc_x = raw;
      dc_y = y;
      auto const old = step(cur ^ 1, 0.0f);

      float faded = 0;
      if (fade_n > 0)
      {
         auto const x = float(fade_n--) / fade_len;
         auto const o = old - old_dc_x + dc_r * old_dc_y;
         old_dc_x = old;
         old_dc_y = o;
         faded = o * old_gain * (0.5f - 0.5f * std::cos(q::pi * x));
         if (fade_n == 0)
            strings[cur ^ 1].reset();
      }

      if (hold_n > 0)
         --hold_n;
      else
         hold *= hold_release;
      // The ceiling after a pick: once the stored level (an RMS over two
      // open periods) has caught up with the pick, the higher of it and
      // what the string gives. Set at the pick it held re-picks on a
      // ringing string 3 to 6 dB low.
      if (open && falling && cap == 0.0f)
      {
         if (settle_n > 0)
            --settle_n;
         else
            cap = std::max(gain * measured(), aim());
      }
      // The tracker: following the stored amplitude from the first
      // sample; a closed gate always closes at the fast rate.
      // A string waiting for its pitch gives the tracker nothing to
      // follow: once its pulse is out it is silent.
      if (waiting && ++since_pick == pulse_n)
         strings[cur].reset();
      // With no pitch in the attack's own length, the one that stood at
      // the pick is the note's: the same note picked again.
      if (waiting && since_pick >= wait_n)
         pitch_came(refused);
      if (!waiting)
         level += a_level * (y * y - level);
      if (track_peak && !waiting)
         pk_lp(pk_fast(std::abs(y)));
      if (!open)
      {
         // A closed gate silences the string, unless it rings out: then
         // it keeps its gain and falls as gate() set its strings to (a
         // released string), and an unplayed one sounds what the bridge
         // gives it (sympathetic resonance).
         if (!ring_out)
            gain += a_close * (0.0f - gain);
      }
      else if (!driven && !waiting)
      {
         auto to = std::max(aim(), hold);
         if (falling && cap > 0.0f)
         {
            to = std::min(to, cap);
            cap = std::min(cap, to * fall_slack);
         }
         auto const want = !tracking? 1.0f :
            std::min(to / measured(), max_gain / seed_scale);
         gain += a_gain * (want - gain);
      }
      // driven: a sympathetic swell with the bridge modelled; its level
      // is the physics', not the stored amplitude's, or it rings twice.
      if (open && ++trace_n >= trace_every)
      {
         trace_n = 0;
         trace[trace_at] = 20 * std::log10(target + 1e-9f);
         trace_at = (trace_at + 1) % trace.size();
         ++traced;
      }
      auto const cl = click_pos < click.size()? click[click_pos++] : 0.0f;
      auto rise = 1.0f;
      if (rise_n > 0)
      {
         auto const x = float(rise_n--) / rise_len;
         rise = 0.5f + 0.5f * std::cos(q::pi * x);
      }
      return (y + harmonic_extra(y)) * gain * rise + cl + faded;
   }

   float open_hz() const
   {
      return note_hz(open_pitch);
   }

   // What a harmonic has besides its loop, riding on the note's own level
   // (its amplitude in y, from the tracked mean square, the second partial
   // 9 dB under): its attack, the second partial harm_attack_db over the
   // note (relative: 0 dB is level with it), falling in harm_attack_s (the
   // raw's goes from level with the note to its steady 10 dB under in 70
   // ms), and the open string's other
   // modes, the touch never a perfect node: the 1st to 3rd harm_sub_db
   // under the note, the 5th to 7th 10 dB further (Fabio's: -42 to -50,
   // -55). Fitted to Fabio's 5th-fret harmonic.
   float harmonic_extra(float y)
   {
      if (harm_n == 1)
         return 0.0f;
      auto const t = float(harm_t++) / sps;
      auto const a = std::sqrt(2 * level / 1.126f);
      auto const w = 2 * q::pi * harm_hz * t;
      float x = 0;
      for (int k = 1; k < 2 * harm_n; ++k)
         if (k % harm_n)
            x += (k < harm_n? harm_sub : harm_sub * 0.316f) * std::sin(w * k / harm_n);
      // The attack: the loop's own second partial (in phase with it),
      // raised from its steady 6 dB under the note to harm_attack_db.
      auto const lift = harm_attack * 1.995f - 1.0f;
      return a * x + std::max(lift, 0.0f) * std::exp(-t / harm_attack_s) * harm_bp(y);
   }

   // What a string sends the bridge: its loop's wave. A harmonic takes
   // nothing back, reflecting at a rigid end (the bridge's reflections
   // raised its second partial 12 dB in a second), and sends what it
   // sounds times harm_bridge, none by default (its loop, without loss,
   // holds far more than the tracker lets out and drove the D string 24
   // dB over the raw).
   float to_bridge(int k) const
   {
      return harm_n > 1? strings[k].incoming() * gain * harm_bridge : strings[k].incoming();
   }

   // What the tracker measures of the string: its RMS, or its peak
   // envelope with --track peak.
   float measured() const
   {
      return track_peak? std::max(pk_lp(), 1e-6f) : std::sqrt(level + 1e-12f);
   }

   // The level the tracker aims at: the stored amplitude, a harmonic's
   // raised by harm_gain (its emphasis).
   float aim() const
   {
      return harm_n > 1? target * harm_gain : target;
   }

   // The strings' own decay (T60) while they sound, and when released.
   void set_decay(float s)
   {
      t60_s = s;
      unprime();
      for (auto& w : strings)
         w.decay(q::duration{double(s)});
   }

   // The loss is a one-pole at the open string's pole (loss_open), once a
   // trip. A shorter loop makes more trips a second, so a higher note's
   // pole shrinks by the pitch ratio: its highs fall as fast a second as
   // the open string's do, not faster. Below 0, the two-point average.
   void set_loss(float pole)
   {
      loss_open = pole;
      unprime();
      scale_loss();
   }

   void scale_loss()
   {
      if (loss_open < 0)
         return;
      auto const r = std::max(1.0f, note_hz(midi_pitch) / open_hz());
      for (auto& s : strings)
         s.loss(harm_n > 1? harm_loss : loss_open / r);   // a harmonic: its own
   }

   std::array<q::string_waveguide, 2> strings;   // the sounding one: cur
   int                  cur = 0;
   bool                 tracking = true;        // --tracker off: gain 1
   bool                 ring_out = false;       // --ring-out: a closed gate rings on
   bool                 splice = false;         // --retune: see operator()
   bool                 pick_scale = false;     // see trigger()
   bool                 pick_open = false;      // see trigger()
   bool                 pick_none = false;      // see trigger()
   bool                 pick_fresh = false;     // see trigger()
   // --track peak: the tracker matches the string's peak envelope to the
   // stored amplitude (a peak: hz --amp-peak), not its RMS. The follower
   // is hz's: held 0.6 of a period, released over one. A pick is not
   // held (the amplitude is at level from the first period); its
   // envelope starts at its level times pick_crest, the string's peak
   // over its RMS at an attack (7 dB on take 127's stems).
   static constexpr float pick_crest = 2.239f;
   bool                 track_peak = false;
   q::duration          pk_hold{0.001};
   q::fast_envelope_follower pk_fast{std::size_t(48)};
   q::peak_envelope_follower pk_lp{q::duration{0.001}, 48000.0f};
   bool                 keyed = false;          // the gate's key, no pitch yet
   bool                 pluck_cap = false;      // see pluck_for()
   float                pluck_clear = 0.0f;     // ... frets kept clear of the fret
   float                hold_st = 1e9f;         // ... set by prime()
   bool                 waiting = false;        // pick_none: for a pitch
   std::size_t          since_pick = 0;         // ... samples so far
   std::size_t          pulse_n = 0;            // the pick's pulse, samples
   float                pick_level = 0.0f;      // the last pick's
   std::size_t          rise_len = 1, rise_n = 0;
   std::array<std::vector<float>, 2> gives;     // each fret's, open's 1
   float                standing = 0.0f;        // the pitch before it
   float                refused = 0.0f;         // pick_none: the pitch at the pick
   std::size_t          wait_n = 0;             // ... and how long it waits
   std::size_t          await_n = 0;            // samples it waits
   bool                 driven = false;         // a sympathetic gate, the bridge's to ring
   float                loss_open = -1.0f;      // the open string's loss pole
   float                dc_x = 0.0f, dc_y = 0.0f, dc_r = 0.9995f;   // DC blocker
   float                old_dc_x = 0.0f, old_dc_y = 0.0f;           // the fading string's
   std::array<float, 31> trace{};               // the level, every 10 ms, dB
   std::size_t          trace_at = 0, traced = 0, trace_n = 0;
   std::size_t          trace_every = 480;      // 10 ms, set at construction
   float                seed_scale = 1.0f;      // the excitation's, for empty()
   float                old_gain = 0.0f;
   std::size_t          fade_len, fade_n = 0;
   q::white_noise_gen*  noise;
   excitation const*    exc;
   int                  index;
   float                open_pitch;
   float                sps;
   float                a_level, a_gain, a_close, a_pitch, hold_release;
   float                period_loss_db = 0;     // --period-loss: dB a trip
   float                mute_s = 0;             // --mute: closed-gate T60
   float                stiff_open = 0;         // --stiffness: B, open
   std::size_t          stiff_stages = 32;
   std::array<float, 2> stiff_now{};

   // --tracker <ms>: the level and gain follow over ms instead of 3 and 1.
   void track_over(float ms)
   {
      a_level = a_gain = 1.0f - std::exp(-1.0f / (0.001f * ms * sps));
   }
   bool                 open = false;
   float                midi_pitch;             // the open string until known
   float                smoothed;
   float                target = 0.0f;          // the stored amplitude, linear
   float                level = 1e-12f;         // the string's own, tracked
   float                gain = 0.0f;
   std::array<q::exciter, 3> seeds;             // attack, soft, this pick's
   int                  now = 0;                // the one playing
   bool                 primed = false;         // the fixed ones are built
   q::velocity_curve    curve;                  // --velocity-curve: linear
   float                hold = 0.0f;            // the pick's level
   float                hold_s = 0.010f;        // how long it is held
   std::size_t          hold_n = 0;
   bool                 falling = false;        // after an attack, until the next event
   float                cap = 0.0f;             // the level it may not rise above, linear
   std::size_t          settle_n = 0;           // samples until the cap is set
   int                  harm_n = 1;             // a natural harmonic's mode, 1 otherwise
   float                harm2_db = -17.0f;      // from mode 3, its second partial, seeded
   float                harm_loss = 0.0f;       // --harmonic-loss: a harmonic's loss pole
   float                harm_gain = 1.0f;       // --harmonic-gain: its emphasis, linear
   float                harm_bridge = 0.0f;     // --harmonic-bridge: its one-way drive of the bridge
   float                harm_attack = 1.0f;     // --harmonic-attack: its attack's second partial (0 dB)
   float                harm_attack_s = 0.025f; // and how fast it falls
   float                harm_sub = 0.00708f;    // --harmonic-sub: the open string's modes (-43 dB)
   float                harm_click = 2.512f;    // --harmonic-click: its click's peak over the note (+8 dB)
   float                harm_click_s = 0.0002f; // and its width
   std::vector<float>   click;                  // a harmonic's click, to the output
   std::size_t          click_pos = 0;
   std::size_t          harm_t = 0;             // samples since a harmonic began
   float                harm_hz = 0.0f;         // its pitch
   q::bandpass_cpg      harm_bp{q::frequency{1000.0}, 48000.0f, 4.0}; // its second partial
   float                t60_s = 30.0f;          // --decay: the strings' T60
};

#endif
