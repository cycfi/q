/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#if !defined(CYCFI_Q_BACF_PITCH_SHIFTER_NOVEMBER_1_2026)
#define CYCFI_Q_BACF_PITCH_SHIFTER_NOVEMBER_1_2026

#include <q/fx/envelope.hpp>
#include <q/fx/transient_detector.hpp>
#include <q/fx/varispeed_tap.hpp>
#include <q/fx/median.hpp>
#include <q/fx/moving_average.hpp>
#include <q/pitch/bacf_follower.hpp>
#include <q/support/literals.hpp>
#include <q/utility/best_lag.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

namespace cycfi::q
{
   ////////////////////////////////////////////////////////////////////////////
   // bacf_pitch_shifter: a time-domain pitch shifter on a tracked period,
   // with no need to resolve the note: a period or a multiple of one
   // splices alike. A varispeed_tap reads at the ratio; going up its delay
   // runs out and it splices back by a period, keeping only the headroom
   // the next fade needs; going down it falls behind and splices forward
   // by as many periods as fit. A chord may have no one period: a semitone
   // up or more, a jump that would detune its strings gives way to one
   // that keeps them in tune.
   //
   // The whole machinery (the tap, its splices and the bacf_follower that
   // gives the period) runs on the input through a 1 kHz one-pole low-pass,
   // and the output is that low-pass undone at 1 kHz times the ratio. The
   // lag is smoothed; each splice refines it within 4 samples.
   //
   // At each pick the read restarts at the pick's own start: going down at
   // once, going up on the pick's first estimate of its period, its lock,
   // or after `max_latency` at the latest, which is what latency() reports.
   // A pick is a transient that breaks the period: one the input repeats
   // through is none. A splice in flight is never cut, but going up it
   // hurries, or turns around, so that a pick plays once. Crossfades are
   // half a jump (2 to 8 ms); no lag is under 1.25 crossfades or over 45 ms.
   //
   // The ratio may change every sample, from 0.5 to 2 (never near 0). Going
   // down, picks come out a millisecond behind the input. At rest the output
   // is the input itself, bit for bit, and a pull-up splices from there.
   ////////////////////////////////////////////////////////////////////////////
   class bacf_pitch_shifter
   {
   public:

                           bacf_pitch_shifter(
                              float sps
                            , duration max_latency = duration{0.010}
                           );

      float                operator()(float s, float ratio);
      std::size_t          latency() const;
      void                 reset();

   private:

      void                 trigger(float ratio);
      void                 track(float s);
      bool                 repeats(float lag);
      void                 settle();
      bool                 due(float ratio) const;
      void                 restart(float ratio, float env);
      float                restore(float y, float ratio);
      void                 transient();
      float                room(float ratio) const;
      void                 keep_off(float ratio);
      void                 in_place();
      float                headroom(float ratio) const;
      bool                 lasts(float ratio) const;
      void                 up(float delay, float ratio);
      void                 down(float delay);
      float                jump(float delay, float ratio);
      float                search(
                              float delay, float lag
                            , std::size_t most, float ratio
                           );
      float                best_jump(
                              std::size_t from, std::size_t most
                            , float ratio, float quietest, float bar
                           );
      float                mismatch(float delay, float lag, float ratio);
      static float         mismatch(
                              std::span<float const> a
                            , std::span<float const> b
                            , float aa, float bb
                            , float step, float jump, float ratio
                            , float quietest
                           );
      void                 splice(float to);
      float                refine(float from, float to);
      std::size_t          fade() const;
      float                lag_in_use() const;
      std::size_t          lag_lo() const;

      static constexpr float        lag_floor      = 1.25f; // crossfades
      static constexpr float        silence_floor  = 0.001f;
      static constexpr float        lp_corner      = 1000.0f; // Hz
      // See note 1.
      static constexpr float        hold_ratio     = 1.0594631f;
      // The search for a jump: see mismatch().
      static constexpr float        roughness      = 20.0f; // against cents
      static constexpr float        good_match     = 12.4f;
      static constexpr float        no_match       = 1e6f;
      static constexpr float        least_gain     = 0.7f;  // -3 dB
      static constexpr float        faint          = 1e-6f; // -60 dB, power

      using envelope_follower = peak_envelope_follower;
      using lag_average = exp_moving_average<8>;

      // What a trigger changes, kept while it is in doubt
      struct before
      {
         std::size_t       since = 0;
         std::size_t       fitted = 0;
         float             lag = 0.0f;
         float             last_lag = 0.0f;
         bool              picked = false;
         bool              in_place = false;
      };

      float                _sps;
      std::size_t          _latency;
      std::size_t          _preroll;
      std::size_t          _window;
      std::size_t          _lag_min;
      std::size_t          _lag_max;
      std::size_t          _fade_min;
      std::size_t          _fade_max;
      float                _fade_least;
      std::size_t          _match;             // the search's window
      std::size_t          _step;              // and its samples' spacing
      std::size_t          _patience;          // with a lag that misfits

      varispeed_tap        _tap;
      envelope_follower    _env;
      transient_detector   _transient;
      float                _lp_g;              // the one-pole's gain
      float                _lp = 0.0f;         // its state
      float                _inv_step;          // the inverse's, per ratio
      float                _inv_ratio = 0.0f;  // the inverse's, at its ratio
      float                _inv_gain = 1.0f;
      float                _inv = 0.0f;
      bacf_follower        _follower;

      std::size_t          _since;
      bool                 _doubt = false;     // a trigger, not yet a pick
      before               _before;
      bool                 _pending = false;
      bool                 _in_place = false;  // the pick, by the old read
      bool                 _acquired = false;
      float                _lag = 0.0f;
      float                _lag_raw = 0.0f;
      float                _prov = 0.0f;       // the pick's first estimate
      float                _jump = 0.0f;       // the search's last
      std::size_t          _fitted = 0;        // _since, as the lag last fit
      std::vector<float>   _scratch;           // the refine's windows
      std::vector<float>   _past;              // the search's two windows
      median3              _lag_median;
      lag_average          _lag_average;
      float                _last_lag = 0.0f;
      bool                 _picked = false;    // a pick since the start
   };

   // Note 1: below a semitone up the read is near the input. With no period
   // yet it holds at the headroom (the input's own pitch, the smaller
   // error), and a splice in flight at a pick turns around. Above, the last
   // lag stands in and the splice completes.

   ////////////////////////////////////////////////////////////////////////////
   // Inlines
   ////////////////////////////////////////////////////////////////////////////
   inline bacf_pitch_shifter::bacf_pitch_shifter(
      float sps, duration max_latency)
    : _sps{sps}
    , _latency{std::size_t(as_double(max_latency) * sps)}
    , _preroll{std::size_t(0.001 * sps)}
    , _window{std::size_t(
         (as_double(max_latency) > 0 ? 0.008 : 0.004) * sps)}
    , _lag_min{std::size_t(0.002 * sps)}
    , _lag_max{std::size_t(0.045 * sps)}
    , _fade_min{std::size_t(0.002 * sps)}
    , _fade_max{std::size_t(0.008 * sps)}
    , _fade_least{0.0005f * sps}
    , _match{std::size_t(0.016 * sps)}
    , _step{std::max(std::size_t(sps / 5500), std::size_t(4))}
    , _patience{std::size_t(0.050 * sps)}
    , _tap{_latency + 4 * _lag_max + _fade_max + 4 * _window}
    , _env{duration{0.1}, sps}
    , _transient{sps}
    , _lp_g{float(1.0 - std::exp(-2_pi * lp_corner / sps))}
    , _inv_step{float(-2_pi * lp_corner / sps)}
    , _follower{
         duration{double(lag_lo()) / sps}
       , duration{double(_lag_max) / sps}
       , sps
      }
    , _since{_tap.max_delay()}
    , _scratch(2 * _fade_max + 8)
    , _past(2 * (_match / _step))
   {}

   inline std::size_t bacf_pitch_shifter::latency() const
   {
      return _latency + _preroll;
   }

   inline void bacf_pitch_shifter::reset()
   {
      _tap.reset();
      _env = envelope_follower{duration{0.1}, _sps};
      _transient = transient_detector{_sps};
      _lp = 0.0f;
      _inv_ratio = 0.0f;
      _inv = 0.0f;
      _follower.reset();
      _since = _tap.max_delay();
      _doubt = false;
      _pending = false;
      _in_place = false;
      _acquired = false;
      _lag = 0.0f;
      _prov = 0.0f;
      _last_lag = 0.0f;
      _jump = 0.0f;
      _fitted = 0;
      _picked = false;
   }

   // The shortest lag: lag_floor crossfades, so a short period is spliced
   // two or more at a time.
   inline std::size_t bacf_pitch_shifter::lag_lo() const
   {
      return std::max(_lag_min, std::size_t(lag_floor * float(_fade_min)));
   }

   inline float bacf_pitch_shifter::operator()(float s, float ratio)
   {
      auto const env = _env(s);
      ++_since;
      if (_transient(s))
         trigger(ratio);
      if (_pending && ratio >= hold_ratio)
         keep_off(ratio);

      track(s);
      if (_doubt)
         settle();
      restart(ratio, env);

      // A restart that is due goes first, at the next sample: no new splice
      // may hold it off.
      bool const waiting = due(ratio);
      auto const y = _tap(_lp, ratio);
      if (!_tap.splicing() && !waiting)
      {
         auto const delay = _tap.delay();
         if (ratio > 1.0f)
            up(delay, ratio);
         else if (ratio < 1.0f)
            down(delay);
      }

      // At rest the read is the input's own sample, so the input itself
      // goes out.
      auto const out = restore(y, ratio);
      if (ratio == 1.0f && !_tap.splicing() && _tap.delay() == 0.0f)
         return s;
      return out;
   }

   // The transient detector's trigger. A pick breaks the period: with the
   // input still repeating at the lag held, the trigger is in doubt until
   // it does. See settle().
   inline void bacf_pitch_shifter::trigger(float ratio)
   {
      _doubt = _acquired && repeats(_lag);
      _before = {_since, _fitted, _lag, _last_lag, _picked, _in_place};
      transient();

      // A splice in flight is never cut, but near unity its outgoing read
      // may be at the pick's onset already: the splice turns around, so the
      // onset plays once, where the read is.
      if (ratio != 1.0f && ratio < hold_ratio && _tap.splicing()
         && _tap.delay() <= float(_preroll + fade()))
         _tap.reverse();

      // A read within a fade of the pick's start plays the pick's onset
      // before a jump could cross away from it, so a restart would play it
      // twice: the pick plays where the read is (or lands, with a splice in
      // flight).
      bool const there = ratio >= hold_ratio ? lasts(ratio)
         : ratio != 1.0f && _tap.target() <= float(_preroll + fade());
      if (there)
         in_place();
   }

   // A lock since the last transient gives the lag; without one, the pick's
   // first estimate or the last lag stands in.
   inline void bacf_pitch_shifter::track(float s)
   {
      _lp += _lp_g * (s - _lp);
      if (auto const l = _follower(_lp))
      {
         // As the period detectors do: a new lock, or a jump (another
         // multiple, a new note), is set outright; otherwise each new
         // reading goes through a median of 3 (a one-edge outlier never
         // reaches a splice) and an average.
         if (!_acquired || std::abs(l - _lag) > 0.1f * _lag)
         {
            _lag_median = median3{l};
            _lag_average = lag_average{l};
            _lag = l;
         }
         else if (l != _lag_raw)
         {
            _lag = _lag_average(_lag_median(l));
         }
         _lag_raw = l;
         _acquired = true;
      }
      if (!_acquired && _prov == 0.0f)
         _prov = _follower.provisional();
   }

   // Whether the input still repeats at the lag: a jump by it, from the
   // newest input, would be a good match.
   inline bool bacf_pitch_shifter::repeats(float lag)
   {
      return mismatch(0.0f, lag, 1.0f) < good_match;
   }

   // A trigger in doubt is a pick once the period breaks, looked for a
   // pre-roll apart. A sound playing on (a pad's click, a slide's scrape)
   // still repeats when the restart falls due: the trigger is taken back,
   // and the note goes on as before it.
   inline void bacf_pitch_shifter::settle()
   {
      bool const due = _acquired || _prov > 0.0f || _since >= _latency;
      if (!due && (_since == 0 || _since % _preroll != 0))
         return;

      if (!repeats(_before.lag))
      {
         _doubt = false;
      }
      else if (due)
      {
         _doubt = false;
         _pending = false;
         _in_place = _before.in_place;
         _since += _before.since;
         _fitted = _before.fitted;
         _last_lag = _before.last_lag;
         _picked = _before.picked;
         _prov = 0.0f;
         if (!_acquired)
            _lag = _before.lag;
         _acquired = true;
      }
   }

   // Whether a pick's restart is due: going down at once (the read never
   // runs out), going up once the pick has an estimate or a lock of its
   // period, or once `max_latency` of it exists. A trigger in doubt is
   // settled first.
   inline bool bacf_pitch_shifter::due(float ratio) const
   {
      bool const at_once = ratio < 1.0f && !_doubt;
      return _pending
         && (at_once || _acquired || _prov > 0.0f || _since >= _latency);
   }

   // The new pick plays from its own start, a pre-roll before the
   // detection, once due. Unshifted, the pick returns the read to the input
   // itself, crossfading over the pre-roll, as does silence. A splice in
   // flight is never cut: these wait for it.
   inline void bacf_pitch_shifter::restart(float ratio, float env)
   {
      if (ratio == 1.0f)
      {
         if (_pending && !_tap.splicing() && !_doubt)
         {
            _pending = false;
            if (_tap.target() > 0.0f)
               _tap.splice(0.0f, _preroll);
         }
         else if (env < silence_floor && _tap.target() > 0.0f
            && !_tap.splicing())
         {
            _tap.splice(0.0f, _fade_min);
         }
      }
      if (!due(ratio) || _tap.splicing())
         return;

      _pending = false;
      auto const to = float(_since + _preroll);
      if (ratio > 1.0f)
      {
         // Both reads move at the ratio, so the old one closes on the
         // pick's start by `ratio` a sample: the fade ends before it.
         auto const most = (_tap.delay() - to - 4.0f) / ratio;
         _tap.splice(to, std::size_t(
            std::clamp(most, _fade_least, float(fade()))));
      }
      else
      {
         splice(to);
      }
   }

   // The low-pass undone, at its corner times the ratio.
   inline float bacf_pitch_shifter::restore(float y, float ratio)
   {
      if (ratio != _inv_ratio)
      {
         _inv_ratio = ratio;
         _inv_gain = 1.0f / (1.0f - fast_exp(_inv_step * ratio));
      }
      auto const out = _inv + (y - _inv) * _inv_gain;
      _inv = y;
      return out;
   }

   inline void bacf_pitch_shifter::transient()
   {
      _since = 0;
      _fitted = 0;
      _pending = true;
      _in_place = false;
      // A lock before the first pick (hum, a scrape) is no note's lag.
      if (_acquired && _picked)
         _last_lag = _lag;
      _picked = true;
      _acquired = false;
      _prov = 0.0f;
      _follower.drop(_last_lag);
   }

   // The outputs left before the read, moving at the ratio, is at the
   // pick's start.
   inline float bacf_pitch_shifter::room(float ratio) const
   {
      return (_tap.delay() - float(_since + _preroll)) / ratio;
   }

   // Going up, the pick is the restart's to play: a splice in flight takes
   // its old read out before the pick's start. A read already there plays
   // the pick where it is.
   inline void bacf_pitch_shifter::keep_off(float ratio)
   {
      auto const left = room(ratio);
      if (_tap.splicing())
      {
         // Already there, and still the louder of the two: it stays
         if (left < _fade_least && _tap.progress() < 0.5f)
         {
            _tap.reverse();
            in_place();
         }
         else
         {
            _tap.hurry(std::size_t(std::max(left, _fade_least)));
         }
      }
      else if (left < _fade_least)
      {
         in_place();
      }
   }

   inline void bacf_pitch_shifter::in_place()
   {
      _pending = false;
      _in_place = true;
   }

   // The headroom the next fade-out needs: it runs `fade` outputs at the
   // ratio, gaining fade * (ratio - 1) on the input.
   inline float bacf_pitch_shifter::headroom(float ratio) const
   {
      auto const span = lag_in_use() > 0 ? float(fade()) : float(_fade_max);
      return span * (ratio - 1.0f) + 4.0f;
   }

   // Whether a read about to play a pick can run on until a period of it
   // is behind the read (the last note's, for want of its own).
   inline bool bacf_pitch_shifter::lasts(float ratio) const
   {
      auto const delay = _tap.delay();
      auto const reach = headroom(ratio);
      return !_tap.splicing() && _last_lag > 0.0f
         && delay <= float(_preroll + fade())
         && float(_preroll) + (delay - reach) / (ratio - 1.0f)
            >= reach + _last_lag;
   }

   // The lag since the last pick: its lock, its first estimate, or for want
   // of both the last note's.
   inline float bacf_pitch_shifter::lag_in_use() const
   {
      if (_doubt)
         return _before.lag;
      return _acquired ? _lag : _prov > 0.0f ? _prov : _last_lag;
   }

   // Half a period, from the lag in use, or half the search's jump once a
   // note is long enough to search
   inline std::size_t bacf_pitch_shifter::fade() const
   {
      bool const searched = _jump > 0.0f && !_pending
         && _since >= 6 * _fade_max;
      auto const lag = searched ? _jump : lag_in_use();
      return lag > 0
         ? std::clamp(std::size_t(0.5f * lag), _fade_min, _fade_max)
         : _fade_min;
   }

   inline void bacf_pitch_shifter::splice(float to)
   {
      _tap.splice(to, fade());
   }

   // Going up, the read runs toward delay 0: back a period before it gets
   // there. While a pick waits for its turn, the old note keeps playing
   // from before it, back by as many of its periods as that takes.
   inline void bacf_pitch_shifter::up(float delay, float ratio)
   {
      auto const reach = headroom(ratio);
      if (_pending)
      {
         // Behind the pick's start by the restart's whole fade
         auto const keep_off = float(_since + _preroll)
            + reach + float(fade()) * ratio;
         if (delay < keep_off)
         {
            // By the lag a trigger in doubt still repeats at
            auto const lag = _doubt ? _before.lag
               : _last_lag > 0 ? _last_lag : float(_lag_max);
            auto const k = std::max(1.0f, std::ceil(
               (keep_off + float(_fade_min) * (ratio + 1.0f) - delay)
               / lag));
            _tap.splice(refine(delay, delay + k * lag), std::size_t(
               std::clamp(room(ratio), _fade_least, float(fade()))));
         }
         return;
      }

      if (delay < reach)
      {
         auto const lag = jump(delay, ratio);
         // A pick played in place is never gone back behind
         bool const behind = _in_place
            && delay + lag > float(_since + _preroll);
         if (lag > 0.0f && !behind)
         {
            // In the headroom left, short after a splice turned around
            auto const most = (delay - 4.0f) / (ratio - 1.0f);
            _tap.splice(refine(delay, delay + lag), std::size_t(
               std::clamp(most, _fade_least, float(fade()))));
         }
         else if (_in_place || reach - delay < ratio)
         {
            // Hold where the read is, at the input's pitch
            _tap.delay(std::min(reach, delay + ratio - 1.0f));
         }
         else
         {
            // Too close to the input: back, to end at the headroom and hold
            _tap.splice(
               reach + _fade_least * (ratio - 1.0f)
             , std::size_t(_fade_least));
         }
      }
   }

   // Going up, how far back to jump: by the lag in use, or, once the note is
   // long enough to tell, by the search's. Until then the last note's lag
   // gives way to its jump, if that does not land behind the pick.
   inline float bacf_pitch_shifter::jump(float delay, float ratio)
   {
      bool const own = _acquired || _prov > 0.0f;
      auto const lag = own || ratio >= hold_ratio ? lag_in_use() : 0.0f;
      if (ratio < hold_ratio)
      {
         _jump = 0.0f;
         return lag;
      }

      auto const from = std::size_t(delay);
      auto const have = std::min(_since, _tap.max_delay());
      if (have < from + _match + 2 * _fade_max)
      {
         bool const fits = _jump > 0.0f
            && delay + _jump + float(_preroll) < float(_since);
         return !own && fits ? _jump : lag;
      }

      auto const most = std::min(_lag_max, have - from - _match);
      if (lag > float(most))
         return lag;

      // A note that changes with no pick (a hammer-on, a slide) misfits the
      // lag for a moment, and a new long jump would play the change again.
      // A chord goes on misfitting it. The jump made last is no new one.
      auto const last = _jump;
      _jump = search(delay, lag, most, ratio);
      if (_jump == lag)
         _fitted = _since;
      else if (_jump != last && lag > 0.0f
         && _since < _fitted + _patience + std::size_t(lag))
         _jump = lag;
      return _jump;
   }

   // The lag, if a jump by it is a good match. If not, the jump from 8 ms to
   // `most` that is the best one, if it is twice as good as the lag.
   inline float bacf_pitch_shifter::search(
      float delay, float lag, std::size_t most, float ratio)
   {
      auto const n = _match / _step;
      auto const from = std::size_t(delay);
      float power = 0;
      for (std::size_t i = 0; i != n; ++i)
      {
         _past[i] = _tap[from + i * _step];
         power += _past[i] * _past[i];
      }
      // This faint, hum and hiss would be matched, not strings
      if (power < faint * float(n))
         return lag;

      auto by_lag = lag > 0.0f ? mismatch(delay, lag, ratio) : no_match;
      if (by_lag < good_match)
         return lag;

      // A chord's lock steps between its strings' periods while the chord
      // repeats as before: where the lag has stepped off the jump made last
      // and fits worse than it, that jump stands in for the lag.
      bool const stepped = lag > 0.0f && _jump > 0.0f
         && _jump <= float(most) && std::abs(lag - _jump) > 0.1f * _jump;
      if (stepped)
      {
         auto const by_last = mismatch(delay, _jump, ratio);
         if (by_last < by_lag)
         {
            lag = _jump;
            by_lag = by_last;
         }
         if (by_lag < good_match)
            return lag;
      }

      // A dying note is not played again from where it was louder
      auto const gain = lag > 0.0f ? least_gain : 0.0f;
      auto const at = best_jump(from, most, ratio, gain, 0.5f * by_lag);
      if (at == 0.0f)
         return lag;

      // One note: its own period, which the search found some periods on
      auto const periods = lag > 0.0f ? at / lag : 0.0f;
      bool const one_note = _acquired && lag < float(_fade_max)
         && std::abs(periods - std::round(periods)) < 0.15f;
      return one_note ? lag : at;
   }

   // The jump from 8 ms to `most` that mismatches the window behind the
   // read the least, or 0 if none mismatches it by `bar` or less. The
   // candidates are the lags at which the tap's zero crossings line up;
   // each splice's refine then looks about the one chosen.
   inline float bacf_pitch_shifter::best_jump(
      std::size_t from, std::size_t most, float ratio, float quietest
    , float bar)
   {
      struct history
      {
         float operator[](std::size_t i) const { return tap[from + i]; }

         varispeed_tap const& tap;
         std::size_t          from;
      };

      auto const n = _match / _step;
      auto const now = std::span<float const>{_past}.first(n);
      auto const then = std::span<float>{_past}.subspan(n, n);
      float aa = 0;
      for (auto s : now)
         aa += s * s;

      auto best = bar;
      auto at = 0.0f;
      for (std::size_t l : crossing_lags{
         history{_tap, from}, _match, _fade_max, most, _step})
      {
         float bb = 0, ab = 0;
         for (std::size_t i = 0; i != n; ++i)
         {
            then[i] = _tap[from + l + i * _step];
            bb += then[i] * then[i];
            ab += now[i] * then[i];
         }

         // Of two alike, the longer: fewer splices. A jump mismatches by
         // its roughness at least, sqrt(1 - ab / sqrt(aa * bb)) weighted,
         // which rules most out at half the work. Squared, to take no roots.
         auto const bias = 0.2f * float(_lag_max) / float(l);
         auto const room = (1.001f * best - bias) / roughness;
         auto const least = 1.0f - room * room;
         if (room < 0 || (least > 0
            && (ab <= 0 || ab * ab < (least * aa) * (least * bb))))
         {
            continue;
         }

         auto const m = bias + mismatch(
            now, then, aa, bb, float(_step), float(l), ratio, quietest);
         if (m <= best)
         {
            best = m;
            at = float(l);
         }
      }
      return at;
   }

   // The mismatch of a jump by the lag, refined as its splice will be.
   inline float bacf_pitch_shifter::mismatch(
      float delay, float lag, float ratio)
   {
      auto const step = _step / 2;
      auto const n = (_match + step - 1) / step;
      auto const from = std::size_t(delay);
      auto const jump = refine(delay, delay + lag) - delay;
      auto const a = std::span<float>{_scratch}.first(n);
      auto const b = std::span<float>{_scratch}.subspan(n, n);
      float aa = 0, bb = 0;
      for (std::size_t i = 0; i != n; ++i)
      {
         a[i] = _tap[from + i * step];
         b[i] = _tap[float(from + i * step) + jump];
         aa += a[i] * a[i];
         bb += b[i] * b[i];
      }
      return mismatch(a, b, aa, bb, float(step), jump, ratio, 0.0f);
   }

   // What a jump back from `a` to `b` does to the sound, in cents. It shifts
   // each string in time by its phase error over its frequency, which over
   // the jump's length is a detune: the running sum of the difference holds
   // just that, all strings at once. The difference itself, the splice's
   // roughness, is added, weighted. `aa` and `bb` are the two's energies.
   inline float bacf_pitch_shifter::mismatch(
      std::span<float const> a, std::span<float const> b
    , float aa, float bb
    , float step, float jump, float ratio, float quietest)
   {
      if (aa <= 0 || bb <= 0)
         return no_match;
      auto const gain = std::sqrt(aa / bb);
      if (gain < quietest)
         return no_match;

      float sum = 0, s1 = 0, s2 = 0, dd = 0;
      for (std::size_t i = 0; i != a.size(); ++i)
      {
         auto const d = a[i] - gain * b[i];
         sum += step * d;
         s1 += sum;
         s2 += sum * sum;
         dd += d * d;
      }
      auto const slip = std::max(s2 - s1 * s1 / float(a.size()), 0.0f);
      constexpr auto cents = 1731.0f;           // 1200 / ln 2
      return cents * (ratio - 1.0f) / jump * std::sqrt(slip / aa)
         + roughness * std::sqrt(dd / (2 * aa));
   }

   // The splice target within 4 samples of `to` whose history best matches
   // the read's: the full band, over a fade's length behind each.
   inline float bacf_pitch_shifter::refine(float from, float to)
   {
      auto const n = _fade_max;
      auto const top = float(_tap.max_delay()) - float(n) - 8.0f;
      if (to + 4.0f > top || from + float(n) > top || to < 4.0f)
         return to;

      // The read's window and the 9 candidates' span, gathered once
      auto const f0 = std::size_t(from);
      auto const lo = std::size_t(to) - 4;
      auto* a = _scratch.data();
      auto* b = a + n;
      float bb = 0;
      for (std::size_t i = 0; i != n; ++i)
         a[i] = _tap[f0 + i];
      for (std::size_t i = 0; i != n + 8; ++i)
         b[i] = _tap[lo + i];
      for (std::size_t i = 0; i != n; ++i)
         bb += b[i] * b[i];

      // Each candidate's energy slides along from the one before. The
      // read's own is left out: it scales all the scores alike.
      float score[9];
      for (std::size_t k = 0; k != 9; ++k)
      {
         float ab = 0;
         for (std::size_t i = 0; i != n; ++i)
            ab += a[i] * b[k + i];
         score[k] = bb > 0 ? ab / std::sqrt(bb) : 0.0f;
         if (k != 8)
            bb += b[k + n] * b[k + n] - b[k] * b[k];
      }

      std::size_t best = 4;
      for (std::size_t k = 0; k != 9; ++k)
         if (score[k] > score[best])
            best = k;
      auto frac = 0.0f;
      if (best > 0 && best < 8)
      {
         auto const l = score[best - 1];
         auto const c = score[best];
         auto const r = score[best + 1];
         auto const d = l - 2 * c + r;
         if (d < 0)
            frac = 0.5f * (l - r) / d;
      }
      return float(lo + best) + frac + (from - float(f0));
   }

   // Going down, the read falls behind: forward by as many periods as fit
   // once a whole one does, toward the input. The fade-in reads from near
   // the input and falls behind it at the ratio, so it never runs out.
   inline void bacf_pitch_shifter::down(float delay)
   {
      _jump = 0.0f;
      auto lag = lag_in_use();
      if (lag <= 0)
         lag = float(_lag_max);
      auto const margin = 4.0f;
      if (delay < lag + margin)
         return;
      auto const to = delay - std::floor((delay - margin) / lag) * lag;
      splice(refine(delay, to));
   }
}

#endif
