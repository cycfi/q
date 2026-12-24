/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#if !defined(CYCFI_Q_BEST_LAG_HPP_JUNE_11_2026)
#define CYCFI_Q_BEST_LAG_HPP_JUNE_11_2026

#include <q/utility/interpolation_primitives.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace cycfi::q
{
   class crossing_lags;

   namespace detail
   {
      // A zero crossing: its age in samples, and the height of the half
      // cycle on its newer side.
      struct crossing
      {
         float             pos;
         float             peak;
      };

      // The crossings of one direction in the anchors' zone, newest first,
      // and the strongest of them: the anchors, by index.
      struct crossing_zone
      {
         static constexpr std::size_t capacity = 32;
         static constexpr std::size_t max_anchors = 2;

         using crossings = std::array<crossing, capacity>;
         using indices = std::array<std::size_t, max_anchors>;

         void              push(crossing c);

         crossings         held;
         std::size_t       size = 0;
         indices           anchor;
         std::size_t       anchors = 0;
      };

      // A lag and the similarity there.
      struct scored_lag
      {
         std::size_t       lag;
         double            similarity;
      };

      // A peak of the correlation: its lag and similarity, and the
      // similarity a lag before and a lag after.
      struct lag_peak
      {
         std::size_t       lag;
         double            similarity;
         double            before;
         double            after;
      };

      using best_lags = std::array<scored_lag, 3>;

      bool                 alike(crossing a, crossing b);

                           template <typename Buffer, typename F>
      void                 for_each_crossing(
                              Buffer const& buf, std::size_t span
                            , std::size_t step, float hysteresis, F&& f
                           );

                           template <typename Buffer>
      double               energy(
                              Buffer const& buf, std::size_t window
                            , std::size_t step
                           );

                           template <typename Buffer>
      double               similarity(
                              Buffer const& buf, std::size_t window
                            , std::size_t lag, double energy
                            , std::size_t step
                           );

                           template <typename Buffer>
      std::size_t          sparse_best(
                              Buffer const& buf, std::size_t window
                            , std::size_t min_lag, std::size_t max_lag
                           );

                           template <typename F>
      best_lags            best_three(
                              crossing_lags const& lags, F&& ncc
                            , scored_lag first
                           );

                           template <typename F>
      lag_peak             climb(
                              F&& ncc, scored_lag from, std::size_t reach
                           );

      float                refined(lag_peak const& p);
   }

   ////////////////////////////////////////////////////////////////////////////
   // crossing_lags: the lags, within [min_lag, max_lag], at which the most
   // recent `window` samples of a (newest-first) buffer may repeat. They
   // are what a search scores, in place of every lag in the range.
   //
   // Where a signal repeats, its zero crossings line up. So the strongest
   // crossings in the newest of the window, two rising and two falling,
   // are the anchors, and the lags are each one's distances to the earlier
   // crossings of its direction whose half cycle is as high as its own,
   // within a half: sorted, the shortest first, none within a sample of
   // another. A crossing counts between excursions past a quarter of the
   // RMS either side of zero, so ripple about zero gives none, and a
   // signal that never crosses gives no lags.
   //
   // A chord's best lag may be some samples off any one crossing's, more
   // so with the full band than low-passed, and a note that changes in
   // the window may give none of its lags. So a search looks about the
   // lags it is given, and has an answer for when none is good.
   //
   // `step` reads every step-th sample, for a signal low-passed enough to
   // take it. Reads `window + max_lag` samples at most, holds `capacity`
   // lags (the shortest) and allocates nothing.
   ////////////////////////////////////////////////////////////////////////////
   class crossing_lags
   {
   public:

      static constexpr std::size_t  capacity = 96;
      static constexpr float        hysteresis = 0.25f;   // of the RMS

      using lag_list = std::array<std::uint32_t, capacity>;
      using const_iterator = lag_list::const_iterator;

                           template <typename Buffer>
                           crossing_lags(
                              Buffer const& buf
                            , std::size_t window
                            , std::size_t min_lag
                            , std::size_t max_lag
                            , std::size_t step = 1
                           );

      std::size_t          size() const         { return _size; }
      bool                 empty() const        { return _size == 0; }
      const_iterator       begin() const        { return _lags.begin(); }
      const_iterator       end() const          { return begin() + _size; }

   private:

      using zone = detail::crossing_zone;

      void                 anchor(zone& z);
      void                 add(float distance);

      std::size_t          _min_lag;
      std::size_t          _max_lag;
      lag_list             _lags;
      std::size_t          _size = 0;
   };

   ////////////////////////////////////////////////////////////////////////////
   // best_lag: the lag, within [min_lag, max_lag], at which the most recent
   // `window` samples of a (newest-first) buffer best match themselves
   // `lag` samples ago, by normalized cross-correlation.
   //
   // Returns the lag with sub-sample precision (a parabola through the
   // correlation's peak and its neighbors) and the similarity at the peak:
   // 1 = perfect match, 0 = uncorrelated.
   //
   // The search assumes no fundamental: on polyphonic material it finds
   // the best common quasi-period in the range. That suits loop and splice
   // points on arbitrary material (sustain and freeze effects, WSOLA time
   // stretching) and grain re-anchoring (PSOLA).
   //
   // It correlates at the crossing_lags and climbs from the best of them
   // to the correlation's peak. A peak under 0.95 is not taken on trust:
   // every other lag in the range is correlated too, over a sparse window,
   // and the best of those climbed from. A steady note costs a few dozen
   // correlations; the rest, about a 16th of correlating at every lag. For
   // occasional, event-driven use (a grain, a splice), not per sample.
   //
   // The buffer needs `window + max_lag` samples of history (plus the
   // interpolation margin if it interpolates fractional indices).
   ////////////////////////////////////////////////////////////////////////////
   struct lag_result
   {
      float    lag;
      float    similarity;
   };

                           template <typename Buffer>
   lag_result              best_lag(
                              Buffer const& buf
                            , std::size_t window
                            , std::size_t min_lag
                            , std::size_t max_lag
                           );

   ////////////////////////////////////////////////////////////////////////////
   // Inlines
   ////////////////////////////////////////////////////////////////////////////
   namespace detail
   {
      inline void crossing_zone::push(crossing c)
      {
         if (size != capacity)
            held[size++] = c;
      }

      // Half cycles of one waveform: neither over 1.5 times the other
      inline bool alike(crossing a, crossing b)
      {
         return a.peak < 1.5f * b.peak && b.peak < 1.5f * a.peak;
      }

      // Calls f(rising, crossing) for each zero crossing in buf[0 .. span),
      // read every `step`, newest first. One counts between an excursion
      // past the hysteresis on one side of zero and the next past it on
      // the other: the zero nearest the newer of the two. `rising` is as
      // time runs.
      template <typename Buffer, typename F>
      inline void for_each_crossing(
         Buffer const& buf, std::size_t span, std::size_t step
       , float hysteresis, F&& f)
      {
         float side = 0, peak = 0, prev = 0, pos = 0;
         bool crossed = false;
         for (std::size_t i = 0; i < span; i += step)
         {
            // The signal as the half cycle being read has it: up
            auto const s = side * buf[i];
            if (side == 0)
            {
               if (std::abs(buf[i]) > hysteresis)
               {
                  side = buf[i] > 0 ? 1.0f : -1.0f;
                  peak = std::abs(buf[i]);
               }
            }
            else if (s > hysteresis)
            {
               peak = std::max(peak, s);
               crossed = false;
            }
            else if (s <= 0 && !crossed)
            {
               auto const before = side * prev;
               pos = float(i - step) + float(step) * before / (before - s);
               crossed = true;
            }

            if (s < -hysteresis)
            {
               f(side > 0, crossing{pos, peak});
               side = -side;
               peak = -s;
               crossed = false;
            }
            prev = buf[i];
         }
      }

      // The energy of every step-th of the latest `window` samples.
      template <typename Buffer>
      inline double energy(
         Buffer const& buf, std::size_t window, std::size_t step)
      {
         double sum = 0;
         for (std::size_t i = 0; i < window; i += step)
         {
            double a = buf[i];
            sum += a * a;
         }
         return sum;
      }

      // The normalized cross-correlation of every step-th of the latest
      // `window` samples, their energy `energy`, with those `lag` earlier.
      template <typename Buffer>
      inline double similarity(
         Buffer const& buf, std::size_t window, std::size_t lag
       , double energy, std::size_t step)
      {
         double num = 0, e2 = 0;
         for (std::size_t i = 0; i < window; i += step)
         {
            double a = buf[i];
            double b = buf[i + lag];
            num += a * b;
            e2 += b * b;
         }
         auto den = std::sqrt(energy * e2);
         return den > 0.0 ? num / den : 0.0;
      }

      // The lag, of every other one in the range, at which a sparse window
      // (256 or so of its samples, evenly spaced) correlates the most.
      template <typename Buffer>
      inline std::size_t sparse_best(
         Buffer const& buf, std::size_t window
       , std::size_t min_lag, std::size_t max_lag)
      {
         auto const step = std::max<std::size_t>(window / 256, 1);
         auto const e = energy(buf, window, step);
         auto best = -2.0;
         auto at = min_lag;
         for (auto lag = min_lag; lag <= max_lag; lag += 2)
         {
            auto const v = similarity(buf, window, lag, e, step);
            if (v > best)
            {
               best = v;
               at = lag;
            }
         }
         return at;
      }

      // The three most similar of `lags`, the best first, `first` among
      // them. `ncc` is a lag's similarity.
      template <typename F>
      inline best_lags best_three(
         crossing_lags const& lags, F&& ncc, scored_lag first)
      {
         best_lags top;
         top.fill({first.lag, -2.0});
         top[0] = first;
         for (std::size_t lag : lags)
         {
            scored_lag s{lag, ncc(lag)};
            for (auto& held : top)
            {
               if (s.similarity > held.similarity)
                  std::swap(s, held);
            }
         }
         return top;
      }

      // From a lag up the correlation to its peak, `reach` lags away at
      // most. `ncc` is a lag's similarity: under any, out of range.
      template <typename F>
      inline lag_peak climb(F&& ncc, scored_lag from, std::size_t reach)
      {
         lag_peak p{
            from.lag, from.similarity, ncc(from.lag - 1), ncc(from.lag + 1)};
         for (; reach != 0; --reach)
         {
            if (std::max(p.before, p.after) <= p.similarity)
               break;

            if (p.before > p.after)
               p = {p.lag - 1, p.before, ncc(p.lag - 2), p.similarity};
            else
               p = {p.lag + 1, p.after, p.similarity, ncc(p.lag + 2)};
         }
         return p;
      }

      // The peak's lag to a fraction of a sample: a parabola through the
      // peak and its neighbors (an interior peak only).
      inline float refined(lag_peak const& p)
      {
         auto lag = float(p.lag);
         bool const interior = p.before > -2.0 && p.after > -2.0;
         if (interior && std::max(p.before, p.after) <= p.similarity)
            lag += float(peak_offset(p.before, p.similarity, p.after));
         return lag;
      }
   }

   template <typename Buffer>
   inline crossing_lags::crossing_lags(
      Buffer const& buf, std::size_t window
    , std::size_t min_lag, std::size_t max_lag, std::size_t step)
    : _min_lag{min_lag}
    , _max_lag{max_lag}
   {
      // The anchors' zone: the newest of the window, a lag's worth at most
      auto const span = std::min(window, max_lag);
      if (span == 0)
         return;

      float power = 0;
      for (std::size_t i = 0; i < span; i += step)
         power += buf[i] * buf[i];
      auto const level =
         hysteresis * std::sqrt(power * float(step) / float(span));

      // Falling and rising. The anchors are chosen once a crossing past
      // the zone shows that the zone's own are all in.
      zone zones[2];
      bool anchored = false;
      detail::for_each_crossing(buf, span + max_lag, step, level
       , [&](bool rising, detail::crossing c)
         {
            if (c.pos < float(span))
            {
               zones[rising].push(c);
               return;
            }
            if (!anchored)
            {
               anchor(zones[0]);
               anchor(zones[1]);
               anchored = true;
            }
            auto const& z = zones[rising];
            for (std::size_t i = 0; i != z.anchors; ++i)
            {
               auto const& a = z.held[z.anchor[i]];
               if (detail::alike(a, c))
                  add(c.pos - a.pos);
            }
         }
      );

      if (!anchored)
      {
         anchor(zones[0]);
         anchor(zones[1]);
      }
   }

   // Makes the zone's strongest crossings its anchors, and adds each one's
   // distances to the zone's crossings before it.
   inline void crossing_lags::anchor(zone& z)
   {
      for (; z.anchors != zone::max_anchors; ++z.anchors)
      {
         auto const taken = z.anchor.begin() + z.anchors;
         auto best = z.size;
         for (std::size_t i = 0; i != z.size; ++i)
         {
            bool const stronger =
               best == z.size || z.held[i].peak > z.held[best].peak;
            if (stronger && std::find(z.anchor.begin(), taken, i) == taken)
               best = i;
         }
         if (best == z.size)
            break;

         z.anchor[z.anchors] = best;
         for (auto i = best + 1; i != z.size; ++i)
         {
            if (detail::alike(z.held[best], z.held[i]))
               add(z.held[i].pos - z.held[best].pos);
         }
      }
   }

   // Holds a lag in range, in order, unless one within a sample of it is
   // held already. Full, the longest gives way.
   inline void crossing_lags::add(float distance)
   {
      auto const lag = std::uint32_t(distance + 0.5f);
      if (lag < _min_lag || lag > _max_lag)
         return;

      // Its place, sought from the end: the lags come nearly in order
      auto at = _size;
      while (at != 0 && _lags[at - 1] > lag + 1)
         --at;
      bool const held = at != 0 && _lags[at - 1] + 1 >= lag;
      if (held || (_size == capacity && at == _size))
         return;

      if (_size != capacity)
         ++_size;
      for (auto i = _size - 1; i != at; --i)
         _lags[i] = _lags[i - 1];
      _lags[at] = lag;
   }

   template <typename Buffer>
   inline lag_result best_lag(
      Buffer const& buf
    , std::size_t window
    , std::size_t min_lag
    , std::size_t max_lag
   )
   {
      // A peak this similar is taken on the crossings' word, and a lag
      // this close to the best of them is climbed from as well
      constexpr auto sure = 0.95;
      constexpr auto close = 0.1;
      auto const energy = detail::energy(buf, window, 1);
      auto const reach = std::max<std::size_t>(min_lag / 4, 4);

      // Out of range, a lag loses to any in it
      auto ncc = [&](std::size_t lag) -> double
      {
         return lag >= min_lag && lag <= max_lag
            ? detail::similarity(buf, window, lag, energy, 1) : -2.0;
      };

      // The crossings' three best, the best first; min_lag if they give
      // none
      auto const top = detail::best_three(
         crossing_lags{buf, window, min_lag, max_lag}, ncc
       , {min_lag, ncc(min_lag)});

      // The vicinity of each: the peak it is on
      auto peak = detail::climb(ncc, top[0], reach);
      auto contend = [&](detail::scored_lag from)
      {
         auto const other = detail::climb(ncc, from, reach);
         if (other.similarity > peak.similarity)
            peak = other;
      };

      for (std::size_t i = 1; i != top.size(); ++i)
      {
         if (top[i].similarity > top[0].similarity - close)
            contend(top[i]);
      }
      if (peak.similarity < sure)
      {
         auto const lag = detail::sparse_best(buf, window, min_lag, max_lag);
         contend({lag, ncc(lag)});
      }
      return {detail::refined(peak), float(peak.similarity)};
   }
}

#endif
