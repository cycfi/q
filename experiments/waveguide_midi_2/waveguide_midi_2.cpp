/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#include "waveguide_strings.hpp"
#include <q_io/audio_file.hpp>
#include <q_io/midi_clip_file.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// Waveguide strings played from a MIDI 2.0 clip in the Ascend format:
// per string, a resonator channel (group 0: the gate, Pitch 7.25, the
// stored amplitude) and an exciter channel (group 1: the trigger, its
// velocity and articulation). Each string is a q::string_waveguide; a
// trigger feeds an excitation into it (see excitation below), and an
// envelope tracker makes the string follow the stored amplitude against
// its own output level, from the first sample. An attack's velocity, 0 to
// 1 through a curve, scales a pick that gives a unit level on the open
// string: the same pick at any pitch, the string's response its own.
// Nothing at a pick depends on the note's pitch.
//
// The synth reads only the clip. The take's recording is the A/B's other
// channel and nothing else: it never informs the synth, nor its level.
//
//    experiment_waveguide_midi_2 <clip.midi2> <take.flac> <out.wav> [options]
//
//    excitation:  (none)            a white-noise burst, one period
//                 --body <ir.wav>   a body IR (mono, the take's rate)
//                 --grain <dir>     one-cycle pick grains, per string
//                 --triangle <w>    a triangular pulse w open periods wide,
//                                   peaking --apex <a> of the way (0.5)
//                 --sawtooth <w>    a sawtooth pulse w open periods wide
//                 --half-sine <w>   a half-sine lobe w open periods wide
//                 --hann <w>        a Hann lobe w open periods wide
//                 --additive <t>    the note's harmonics, sines, at t dB per
//                                   octave
//    and optionally:  --pluck <p>     pluck the string p of its open length
//                                     from the bridge (default: drive the
//                                     bridge)
//                     --ring <f> <Q>  ring through a resonant lowpass
//                     --ring-soft <f> ring at f for a soft attack, rising
//                                     to the --ring frequency for a hard one
//                     --ring-vel <a>  how much of that velocity moves (0..1)
//                     --tracker off   no envelope tracker: the pick at its
//                                     level, the string's own decay
//                     --tracker <ms>  follow the stored amplitude over ms
//                     --track peak    the tracker matches the string's peak
//                                     envelope to the stored amplitude (a
//                                     peak: hz --amp-peak), not its RMS;
//                                     no pick is held
//                     --loss <p>      a one-pole loss filter at pole p, in
//                                     place of the two-point average
//                     --decay <s>     the strings' T60 while they sound
//                                     (30 s)
//                     --harmonic-loss <p>  a natural harmonic's one-pole loss
//                                     pole (0: none, its modes ring on)
//                     --harmonic-gain <dB> a natural harmonic's level over
//                                     the stored amplitude (its emphasis)
//                     --harmonic-bridge <x>  a natural harmonic's drive of
//                                     the bridge, times what it sounds (0)
//                     --harmonic-attack <dB> its attack's second partial
//                                     against the note, falling to its
//                                     steady level in 25 ms (0: level)
//                     --harmonic-sub <dB>  the open string's other modes
//                                     under the note (-43)
//                     --harmonic-click <dB>  its click, a narrow negative
//                                     pulse played once to the output, its
//                                     peak over the note's amplitude (+8)
//                     --period-loss <dB>  the strings lose dB a period (their
//                                     decay follows the note)
//                     --coupled off   a coupled trigger (set off by a
//                                     louder string, a hint) excites
//                                     nothing and the string keeps its
//                                     pitch; on (the default), it plays
//                                     as an attack
//                     --retune <m>    how a sounding string takes a jump
//                                     of pitch (over half a semitone):
//                                     glide, the default, it bends there
//                                     in 2 ms; splice, its length changes
//                                     at a quiet seam (q::string_waveguide's
//                                     splice)
//                     --pick-scale on a pick whose pitch comes with it (on
//                                     the same tick) is scaled by what its
//                                     fret gives, to start at its level
//                     --pick-open on  a pick with no pitch of its own,
//                                     where the pitch standing is one the
//                                     string cannot hold a pick at, is
//                                     made on the open string and takes
//                                     the pitch that follows
//                     --pick-none on  such a pick sounds its first pulse
//                                     only, and its string starts at the
//                                     first pitch it can hold (in place
//                                     of --pick-open)
//                     --pick-fresh on with --pick-none: so does a pick on
//                                     a gate that has just opened, which
//                                     stands at its key, the open string,
//                                     until the note's pitch comes
//                     --pluck-cap on  the pluck point is never past the
//                                     fret: the lesser of --pluck and the
//                                     fret's place on the string; and a
//                                     pick on a fret the string holds
//                                     little of is not scaled up for it
//                     --pluck-clear <frets>  with --pluck-cap, the pluck
//                                     point is kept this many frets on the
//                                     bridge side of the fret (0)
//                     --ring-out on   a closed gate lets its string ring
//                                     out, and unplayed strings sound what
//                                     the bridge gives them (with --bridge),
//                                     over --mute's T60 if given
//                     --gain <dB>     the synth's level in the A/B
//                     --hold <ms>     how long an attack holds its pick's
//                                     level (default 10)
//                     --velocity-curve <k>  the velocity's curve onto the
//                                     pick: 0 linear (default), above 0
//                                     exponential, below 0 the reverse;
//                                     about 11 is the clips' dB scale
//                     --tuning <n,...> each channel's open string as a MIDI
//                                     note, channel 0 first (default: E2 A2
//                                     D3 G3 B3 E4, low E first)
//                     --stiffness <B,...> each string's stiffness at its open
//                                     length (six values, low E first, or
//                                     one); a note's follows its length
//                     --stems <file>  also write each string's synth as
//                                     heard (the body, the gain: they sum
//                                     to the A/B's synth before its
//                                     headroom), a 6-channel WAV, no lead-in
//                     --mode <f> <Q> <g>  a body mode (any number of them)
//                     --body-wg <f> <T60> <Z> <mix>  a body waveguide at f,
//                                     joined with every string at the bridge
//                                     (impedance Z, the strings' 1), its
//                                     motion mixed in at mix
//                     --body-loss <p> the body's own one-pole loss filter
//                     --body-lpc <ir> <order> <amount>  the body as a post-
//                                     processor: the IR's spectral envelope
//                                     (all-pole, order), amount 0 to 1
//                     --bridge <Z>    no body: the strings meet at a bridge
//                                     that only absorbs (impedance Z, the
//                                     strings' 1), sharing its motion
//                     --mute <T60>    a closed gate damps its string, ringing
//                                     out over T60 seconds
//
// A lobe's width is a fraction of the open string's period, the pluck point
// of its length: a fret moves neither them nor the wave's speed, so the
// delays they make stay put. The output is read where the string leaves
// the bridge; a pickup is for a post process.
//
// The output is a stereo float WAV: left the synth, right the recording
// (its channels summed), 1 s of silence first, a 50 ms fade at the end,
// half a second of silence after.
///////////////////////////////////////////////////////////////////////////////


///////////////////////////////////////////////////////////////////////////////
int main(int argc, char* argv[])
{
   if (argc < 4)
   {
      std::printf("usage: experiment_waveguide_midi_2 <clip.midi2> <take.flac>"
         " <out.wav> [--body <ir.wav> | --grain <dir> | --triangle <w>"
         " [--apex <a>] | --sawtooth <w> | --half-sine <w> | --hann <w>"
         " | --additive <t>] [--pluck <p>] [--ring <f> <Q>]"
         " [--ring-soft <f>] [--ring-vel <a>] [--mode <f> <Q> <g> ...]"
         " [--body-wg <f> <T60> <Z> <mix>] [--body-loss <p>] [--bridge <Z>]"
         " [--mute <T60>] [--body-lpc <ir> <order> <amount>]"
         " [--tracker off | <ms>] [--velocity-curve <k>]"
         " [--loss <p>] [--period-loss <dB>] [--stiffness <B,...>]"
         " [--stems <file>]\n");
      return 1;
   }

   // The recording: the A/B's right channel, and the render's length.
   q::wav_reader take{argv[2]};
   q::midi_clip_file clip{argv[1]};
   if (!take || !clip)
   {
      std::printf("cannot read %s\n", !take? argv[2] : argv[1]);
      return 1;
   }
   auto const sps = take.sps();
   auto const channels = take.num_channels();
   std::vector<float> raw(take.length());
   take.read(raw);
   auto const frames = raw.size() / channels;

   // The excitation: a mono file at the take's rate for --body and --grain.
   excitation exc;
   exc.sps = sps;
   auto load = [sps](std::string const& path, std::vector<float>& v)
   {
      q::wav_reader r{path.c_str()};
      if (!r || r.num_channels() != 1 || r.sps() != sps)
      {
         std::printf("%s: need a mono file at %g Hz\n", path.c_str(),
            double(sps));
         return false;
      }
      v.resize(r.length());
      r.read(v);
      return true;
   };
   bool tracking = true;
   float track_ms = 0, velocity_k = 0, loss_pole = -1, period_loss = 0;
   float hold_ms = 10;
   float mute = 0;
   float decay_s = 30, harm_loss = 0, harm_gain_db = 0, harm_bridge = 0;
   float harm_attack_db = 0, harm_sub_db = -43, harm_click_db = 8;
   float gain_db = 0;
   bool ring_out = false;
   bool coupled = true;
   bool splice = false;
   bool pick_scale = false, pick_open = false, pick_none = false;
   bool pick_fresh = false;
   bool track_peak = false;
   bool pluck_cap = false;
   float pluck_clear = 0.0f;
   std::array<float, num_strings> stiff{};
   // Standard tuning, channel 0 the low E, unless --tuning says otherwise.
   std::array<float, num_strings> open_pitch = { 40, 45, 50, 55, 59, 64 };
   std::string stems_path;
   struct
   {
      float hz = 0, t60 = 0, impedance = 0, mix = 0, loss = -1;
   } body_wg;
   float bridge_z = 0;
   std::string body_lpc_path;
   std::size_t body_lpc_order = 32;
   float body_lpc_amount = 0;
   for (int a = 4; a < argc; ++a)
   {
      std::string const opt = argv[a];
      auto const arg = [&]() -> char const*
      {
         return a + 1 < argc? argv[++a] : nullptr;
      };
      char const* v = nullptr;
      if (!(v = arg()))
      {
         std::printf("%s: missing its argument\n", opt.c_str());
         return 1;
      }
      if (opt == "--body")
      {
         exc.kind = excitation::body;
         if (!load(v, exc.ir))
            return 1;
      }
      else if (opt == "--grain")
      {
         exc.kind = excitation::grain;
         char const* names[] = {
            "Low-E", "A", "D", "G", "B", "High-E" };
         char const* frets[] = { "", "-12th", "-24th" };
         for (int i = 0; i != num_strings; ++i)
            for (int j = 0; j != 3; ++j)
               if (!load(std::string{v} + "/grain_"
                  + std::to_string(i + 1) + char('a' + j) + '-' + names[i]
                  + frets[j] + ".wav", exc.grains[i][j]))
                  return 1;
      }
      else if (opt == "--triangle" || opt == "--sawtooth")
      {
         exc.kind = opt == "--triangle"?
            excitation::triangle : excitation::sawtooth;
         exc.width = std::stof(v);
      }
      else if (opt == "--half-sine" || opt == "--hann")
      {
         exc.kind = opt == "--hann"? excitation::hann : excitation::half_sine;
         exc.width = std::stof(v);
      }
      else if (opt == "--additive")
      {
         exc.kind = excitation::additive;
         exc.tilt = std::stof(v);
      }
      else if (opt == "--ring")
      {
         exc.ring_hz = std::stof(v);
         if (!(v = arg()))
         {
            std::printf("--ring: needs a frequency and a Q\n");
            return 1;
         }
         exc.ring_q = std::stof(v);
      }
      else if (opt == "--tracker")
      {
         tracking = std::string{v} != "off";
         if (tracking)
            track_ms = std::stof(v);
      }
      else if (opt == "--tuning")
      {
         // six comma-separated MIDI notes, one per channel, channel 0 first
         std::string list = v;
         std::size_t at = 0;
         for (auto& p : open_pitch)
         {
            auto const next = list.find(',', at);
            p = std::stof(list.substr(at, next - at));
            if (next == std::string::npos)
               break;
            at = next + 1;
         }
      }
      else if (opt == "--stiffness")
      {
         // six comma-separated values, low E first, or one for all
         std::string list = v;
         std::size_t i = 0, at = 0;
         while (i < stiff.size())
         {
            auto const next = list.find(',', at);
            stiff[i++] = std::stof(list.substr(at, next - at));
            if (next == std::string::npos)
               break;
            at = next + 1;
         }
         if (i == 1)
            stiff.fill(stiff[0]);
      }
      else if (opt == "--mute")
      {
         mute = std::stof(v);
      }
      else if (opt == "--loss")
      {
         loss_pole = std::stof(v);
      }
      else if (opt == "--decay")
      {
         decay_s = std::stof(v);
      }
      else if (opt == "--harmonic-loss")
      {
         harm_loss = std::stof(v);
      }
      else if (opt == "--harmonic-gain")
      {
         harm_gain_db = std::stof(v);
      }
      else if (opt == "--harmonic-bridge")
      {
         harm_bridge = std::stof(v);
      }
      else if (opt == "--harmonic-attack")
      {
         harm_attack_db = std::stof(v);
      }
      else if (opt == "--harmonic-sub")
      {
         harm_sub_db = std::stof(v);
      }
      else if (opt == "--harmonic-click")
      {
         harm_click_db = std::stof(v);
      }
      else if (opt == "--period-loss")
      {
         period_loss = std::stof(v);
      }
      else if (opt == "--hold")
      {
         hold_ms = std::stof(v);
      }
      else if (opt == "--velocity-curve")
      {
         velocity_k = std::stof(v);
      }
      else if (opt == "--stems")
      {
         stems_path = v;
      }
      else if (opt == "--ring-soft")
      {
         exc.ring_soft_hz = std::stof(v);
      }
      else if (opt == "--ring-vel")
      {
         exc.ring_vel = std::clamp(std::stof(v), 0.0f, 1.0f);
      }
      else if (opt == "--body-wg")
      {
         body_wg.hz = std::stof(v);
         char const* w[3];
         for (auto& x : w)
            if (!(x = arg()))
            {
               std::printf("--body-wg: needs a frequency, a T60, an "
                  "impedance and a mix\n");
               return 1;
            }
         body_wg.t60 = std::stof(w[0]);
         body_wg.impedance = std::stof(w[1]);
         body_wg.mix = std::stof(w[2]);
      }
      else if (opt == "--body-lpc")
      {
         body_lpc_path = v;
         auto const o = arg();
         auto const a = o? arg() : nullptr;
         if (!a)
         {
            std::printf("--body-lpc: needs an IR, an order and an amount\n");
            return 1;
         }
         body_lpc_order = std::size_t(std::stoi(o));
         body_lpc_amount = std::stof(a);
      }
      else if (opt == "--bridge")
      {
         bridge_z = std::stof(v);
      }
      else if (opt == "--body-loss")
      {
         body_wg.loss = std::stof(v);
      }
      else if (opt == "--mode")
      {
         excitation::mode m{std::stof(v), 0, 0};
         auto const q_ = arg();
         auto const g_ = q_? arg() : nullptr;
         if (!g_)
         {
            std::printf("--mode: needs a frequency, a Q and a gain\n");
            return 1;
         }
         m.q = std::stof(q_);
         m.g = std::stof(g_);
         exc.modes.push_back(m);
      }
      else if (opt == "--apex")
      {
         exc.apex = std::stof(v);
      }
      else if (opt == "--gain")
      {
         gain_db = std::stof(v);
      }
      else if (opt == "--ring-out")
      {
         ring_out = std::string{v} == "on";
      }
      else if (opt == "--coupled")
      {
         coupled = std::string{v} != "off";
      }
      else if (opt == "--retune")
      {
         splice = std::string{v} == "splice";
      }
      else if (opt == "--pick-scale")
      {
         pick_scale = std::string{v} == "on";
      }
      else if (opt == "--pick-open")
      {
         pick_open = std::string{v} == "on";
      }
      else if (opt == "--pick-none")
      {
         pick_none = std::string{v} == "on";
      }
      else if (opt == "--pick-fresh")
      {
         pick_fresh = std::string{v} == "on";
      }
      else if (opt == "--track")
      {
         track_peak = std::string{v} == "peak";
      }
      else if (opt == "--pluck-cap")
      {
         pluck_cap = std::string{v} == "on";
      }
      else if (opt == "--pluck-clear")
      {
         pluck_clear = std::stof(v);
      }
      else if (opt == "--pluck")
      {
         exc.pluck = std::stof(v);
      }
      else
      {
         std::printf("unknown option %s\n", opt.c_str());
         return 1;
      }
   }

   gather g;
   clip(sps, g);

   q::white_noise_gen noise;
   std::vector<string_voice> voices;
   for (int s = 0; s != num_strings; ++s)
   {
      voices.emplace_back(sps, noise, exc, s, open_pitch[s]);
      voices.back().set_decay(decay_s);         // before a resting hand damps it
      voices.back().tracking = tracking;
      voices.back().curve = q::velocity_curve{velocity_k};
      voices.back().hold_s = hold_ms / 1000;
      voices.back().period_loss_db = period_loss;
      voices.back().mute_s = mute;
      voices.back().ring_out = ring_out;
      voices.back().splice = splice;
      voices.back().pick_scale = pick_scale;
      voices.back().pick_open = pick_open;
      voices.back().pick_none = pick_none;
      voices.back().pick_fresh = pick_fresh;
      voices.back().track_peak = track_peak;
      voices.back().pluck_cap = pluck_cap;
      voices.back().pluck_clear = pluck_clear;
      if (ring_out)
      {
         voices.back().gain = 1.0f;     // an unplayed string at its own level
         if (mute > 0)                  // damped by the resting hand
            for (auto& w : voices.back().strings)
               w.decay(q::duration{double(mute)});
      }
      voices.back().stiff_open = stiff[s];
      voices.back().harm_loss = harm_loss;
      voices.back().harm_bridge = harm_bridge;
      voices.back().harm_attack = float(std::pow(10, harm_attack_db / 20));
      voices.back().harm_sub = float(std::pow(10, harm_sub_db / 20));
      voices.back().harm_click = float(std::pow(10, harm_click_db / 20));
      voices.back().harm_gain = float(std::pow(10, harm_gain_db / 20));
      voices.back().set_loss(loss_pole);
      if (track_ms > 0)
         voices.back().track_over(track_ms);
   }
   // --pick-open: where each string stops holding a pick.
   for (int s = 0; (pick_open || pick_none) && exc.fixed()
      && s != num_strings; ++s)
   {
      auto probe = voices[s];       // a copy: the voice is primed at its pick
      probe.prime();
      auto st = 0.0f;
      while (st < string_voice::frets && probe.holds(st))
         st += 0.25f;
      std::printf("string %d holds a pick up to %.2f semitones over open\n"
       , s + 1, st);
   }

   // The body: a waveguide of its own, joined with every string (both of
   // each voice) at the bridge. Strings' impedance 1, the body's as given.
   q::string_waveguide body{
      q::frequency{body_wg.hz > 0? body_wg.hz : 100.0f}, sps,
      q::duration{body_wg.t60 > 0? body_wg.t60 : 0.1f}};
   // With --bridge instead, the last port is a load: impedance bridge_z,
   // sending nothing back, so the strings share the bridge's motion
   // (sympathetic resonance) and it only absorbs, with no modes of its own.
   body.loss(body_wg.loss);
   q::waveguide_junction bridge{2 * num_strings + 1};
   bridge.impedance(2 * num_strings,
      body_wg.hz > 0? body_wg.impedance : bridge_z);
   std::vector<float> waves_in(bridge.size()), waves_out(bridge.size());

   std::vector<float> synth(frames, 0.0f);
   std::vector<float> stems(stems_path.empty()? 0 : frames * num_strings);
   std::array<int, num_strings> pending;
   std::array<float, num_strings> pending_velocity;
   std::array<float, num_strings> held;         // the pitch before this tick's events
   std::array<float, num_strings> clip_pitch;   // the clip's, also while held
   std::array<bool, num_strings> hold_pitch;
   std::array<bool, num_strings> pitch_now;     // a pitch came this tick
   pending.fill(-1);
   clip_pitch.fill(0.0f);
   hold_pitch.fill(false);

   std::size_t k = 0;
   for (std::size_t i = 0; i != frames; ++i)
   {
      // This sample's events, then the triggers they raised: a trigger's
      // articulation arrives on its own tick, after the Note On.
      for (int s = 0; s != num_strings; ++s)
         held[s] = voices[s].midi_pitch;
      pitch_now.fill(false);
      for (; k < g.events.size() && g.events[k].time <= i; ++k)
      {
         auto const& e = g.events[k];
         auto& v = voices[e.channel];
         if (e.group == 0)
         {
            if (e.kind == event::on)
            {
               v.gate(true);
               v.midi_pitch = v.smoothed = float(e.key);
               v.keyed = true;
               if (v.empty() && pending[e.channel] < 0)
               {
                  pending[e.channel] = 0;             // an attack
                  pending_velocity[e.channel] = -1.0f;    // unknown
               }
            }
            else if (e.kind == event::off)
            {
               v.gate(false);
            }
            else if (e.kind == event::pitch)
            {
               clip_pitch[e.channel] = float(e.value);
               if (!hold_pitch[e.channel])
               {
                  v.pitch_came(float(e.value));
                  v.await_n = 0;
                  pitch_now[e.channel] = true;
               }
            }
            else if (e.kind == event::amplitude)
            {
               v.target = float(std::pow(10, e.value / 20));
            }
         }
         else if (e.kind == event::on)
         {
            pending[e.channel] = 0;
            pending_velocity[e.channel] = e.value <= 0? -1.0f
               : float(e.value / 65535.0);
         }
         else if (e.kind == event::articulation && pending[e.channel] >= 0)
         {
            pending[e.channel] = int(e.value);
         }
      }
      for (int s = 0; s != num_strings; ++s)
      {
         // A damp excites nothing: the stored amplitude carries its fall.
         // A sympathetic swell excites nothing either: with the bridge
         // modelled the strings make their own swells, its gate left to
         // them; without it, it sounds as a soft trigger, the stored
         // amplitude its swell.
         // A coupled trigger is an attack, or with --coupled off nothing:
         // the string carries on at the pitch it had, until its next
         // trigger.
         if (pending[s] == art::coupled)
         {
            if (coupled)
               pending[s] = art::attack;
            else
            {
               voices[s].midi_pitch = held[s];
               hold_pitch[s] = true;
               pending[s] = -1;
            }
         }
         else if (pending[s] >= 0 && pending[s] != art::damp && hold_pitch[s])
         {
            // A trigger of its own: the clip's pitch again, this tick's too.
            hold_pitch[s] = false;
            if (clip_pitch[s] > 0)
            {
               voices[s].midi_pitch = clip_pitch[s];
               voices[s].keyed = false;
            }
         }
         if (pending[s] == art::sympathetic)
         {
            if (body_wg.hz > 0 || bridge_z > 0)
               voices[s].driven = true;
            else
               voices[s].trigger(art::soft, pending_velocity[s]);
         }
         else if (pending[s] >= 0 && pending[s] != art::damp)
            voices[s].trigger(pending[s], pending_velocity[s], pitch_now[s]);
         pending[s] = -1;
      }
      if (body_wg.hz > 0 || bridge_z > 0)
      {
         for (int s = 0; s != num_strings; ++s)
            for (int k = 0; k != 2; ++k)
               waves_in[2 * s + k] = voices[s].to_bridge(k);
         waves_in.back() = body_wg.hz > 0? body.incoming() : 0.0f;
         auto const motion = bridge(waves_in, waves_out);
         for (int s = 0; s != num_strings; ++s)
         {
            auto const y = voices[s](&waves_out[2 * s]);
            synth[i] += y;
            if (!stems_path.empty())
               stems[i * num_strings + s] = y;
         }
         if (body_wg.hz > 0)
         {
            body(0.0f, waves_out.back());
            synth[i] += body_wg.mix * motion;
         }
      }
      else
      {
         for (int s = 0; s != num_strings; ++s)
         {
            auto const y = voices[s]();
            synth[i] += y;
            if (!stems_path.empty())
               stems[i * num_strings + s] = y;
         }
      }
   }

   // The body as a post-processor: q::eq_matcher colouring the strings'
   // sum with the all-pole model (q::lpc_fit) of a body IR's spectrum, from
   // a flat source whose level gives the colour an average power gain of 1.
   if (!body_lpc_path.empty())
   {
      std::vector<float> ir;
      if (!load(body_lpc_path, ir))
         return 1;
      std::size_t const n = 16384, bins = n / 2 + 1;
      ir.resize(n, 0.0f);
      std::vector<float> db(bins);
      for (std::size_t b = 0; b != bins; ++b)
      {
         double re = 0, im = 0;
         for (std::size_t j = 0; j != n; ++j)
         {
            if (ir[j] == 0.0f)
               continue;
            auto const ph = 2 * q::pi * b * j / n;
            re += ir[j] * std::cos(ph);
            im -= ir[j] * std::sin(ph);
         }
         db[b] = float(10 * std::log10(re * re + im * im + 1e-20));
      }
      q::lpc_fit fit{bins, body_lpc_order};
      std::vector<float> k(body_lpc_order), flat(body_lpc_order, 0.0f);
      auto const err = fit(db, k);
      std::vector<float> mag2(bins);
      fit.response(mag2);
      double mean = 0;
      for (auto m : mag2)
         mean += err / m;
      mean /= bins;
      q::eq_matcher body_eq{body_lpc_order};
      body_eq.source(flat, float(std::sqrt(mean)));
      body_eq.target(k, float(std::sqrt(err)));
      body_eq.amount(body_lpc_amount);
      // Each string through a copy of the body of its own: the body is
      // linear, so the strings sum to the coloured whole.
      std::vector<q::eq_matcher> string_eq(stems.empty()? 0 : num_strings,
         body_eq);
      // A guitar's energy sits low, where a body boosts, so the colour is
      // matched to the dry sum's RMS: the body changes the tone, not the
      // level.
      double dry = 0, wet = 0;
      for (auto& y : synth)
      {
         dry += double(y) * y;
         y = body_eq(y);
         wet += double(y) * y;
      }
      auto const match = wet > 0? float(std::sqrt(dry / wet)) : 1.0f;
      for (auto& y : synth)
         y *= match;
      for (std::size_t i = 0; i != stems.size(); ++i)
         stems[i] = string_eq[i % num_strings](stems[i]) * match;
   }

   // --gain: the synth's level, in dB, before the A/B.
   if (gain_db != 0)
   {
      auto const g = float(std::pow(10, gain_db / 20));
      for (auto& y : synth)
         y *= g;
      for (auto& y : stems)
         y *= g;
   }

   // The A/B: one factor for both channels, only for headroom.
   std::vector<float> orig(frames, 0.0f);
   for (std::size_t i = 0; i != frames; ++i)
      for (std::size_t c = 0; c != channels; ++c)
         orig[i] += raw[i * channels + c];
   float peak = 0;
   for (std::size_t i = 0; i != frames; ++i)
      peak = std::max({peak, std::abs(synth[i]), std::abs(orig[i])});
   auto const scale = peak > 0.89f? 0.89f / peak : 1.0f;

   auto const lead = std::size_t(sps), tail = std::size_t(sps / 2);
   auto const fade = std::min(std::size_t(0.050f * sps), frames);
   std::vector<float> out(2 * (lead + frames + tail), 0.0f);
   for (std::size_t i = 0; i != frames; ++i)
   {
      auto f = scale;
      if (i >= frames - fade)
         f *= float(frames - i) / fade;
      out[2 * (lead + i)] = synth[i] * f;
      out[2 * (lead + i) + 1] = orig[i] * f;
   }
   q::wav_writer{argv[3], 2, sps}.write(out);
   if (!stems_path.empty())
      q::wav_writer{stems_path.c_str(), num_strings, sps}.write(stems);
   std::printf("wrote %s: %.1f s + 1 s lead-in; left synth, right original\n",
      argv[3], frames / sps);
   return 0;
}
