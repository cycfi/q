/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#if !defined(CYCFI_Q_EXP_MOVING_AVERAGE_DECEMBER_7_2018)
#define CYCFI_Q_EXP_MOVING_AVERAGE_DECEMBER_7_2018

#include <q/support/base.hpp>
#include <q/fx/moving_sum.hpp>
#include <concepts>
#include <cstddef>

namespace cycfi::q
{
   namespace detail
   {
      // A sum over n, as a multiplication for floating point. Integers
      // divide.
      template <typename T>
      struct mean_of
      {
         mean_of(std::size_t) {}
         T operator()(T sum, std::size_t n) const { return sum / n; }
      };

      template <std::floating_point T>
      struct mean_of<T>
      {
         mean_of(std::size_t n) : _scale{T(1) / T(n)} {}
         T operator()(T sum, std::size_t) const { return sum * _scale; }

         T _scale;
      };
   }

   ////////////////////////////////////////////////////////////////////////////
   // The moving_average is the simplest and most efficient FIR filter. It is
   // also the most common filter in DSP primarily due to its simplicity. But
   // while it is technically a low pass FIR filter, it performs poorly in
   // the frequency domain with very slow roll-off and dreadful stopband
   // attenuation. On the other hand, it performs admirably in the time
   // domain. The moving average filter is optimal in reducing random noise
   // while retaining a sharp step response.
   //
   // Averaging N samples (the moving average window size) increases the SNR
   // by the square root of N. For example, N=16 improves SNR by 4 (12dB).
   // The filter delay is exactly (N−1)/2.
   //
   // The data type, T, is a template parameter, allowing both floating point
   // as well as integer computations. Integers are typically faster than
   // floating point and are not prone to round-off errors.
   //
   // moving_average is a subclass of the moving_sum.
   ////////////////////////////////////////////////////////////////////////////
   template <typename T, typename Accumulator = decltype(promote(T()))>
   struct basic_moving_average : basic_moving_sum<T, Accumulator>
   {
      using base_type = basic_moving_sum<T, Accumulator>;
      using base_type::base_type;
      using value_type = T;

      T operator()(T s)
      {
         base_type::operator()(s);
         return (*this)();
      }

      T operator()() const
      {
         return _mean(this->sum(), this->size());
      }

      template <typename... Args>
      void resize(Args const&... args)
      {
         base_type::resize(args...);
         _mean = {this->size()};
      }

   private:

      detail::mean_of<T> _mean{this->size()};
   };

   using moving_average = basic_moving_average<float>;

   ////////////////////////////////////////////////////////////////////////////
   // basic_moving_average_ref is the moving average over a history the
   // CALLER owns. It is to basic_moving_average what basic_moving_sum_ref
   // is to basic_moving_sum: same arithmetic, no storage of its own.
   //
   // The caller owns the history and pushes it exactly once per sample,
   // AFTER every view has read -- see basic_moving_sum_ref for the
   // contract in full.
   //
   // basic_moving_average_ref is a subclass of the basic_moving_sum_ref.
   ////////////////////////////////////////////////////////////////////////////
   template <typename T, typename Accumulator = decltype(promote(T()))>
   struct basic_moving_average_ref : basic_moving_sum_ref<T, Accumulator>
   {
      using base_type = basic_moving_sum_ref<T, Accumulator>;
      using base_type::base_type;
      using value_type = T;

      T operator()(value_type s, value_type departing)
      {
         base_type::operator()(s, departing);
         return (*this)();
      }

      template <concepts::IndexableContainer History>
      T operator()(value_type s, History const& hist)
      {
         base_type::operator()(s, hist);
         return (*this)();
      }

      T operator()() const
      {
         return _mean(this->sum(), this->size());
      }

      template <typename... Args>
      void resize(Args const&... args)
      {
         base_type::resize(args...);
         _mean = {this->size()};
      }

   private:

      detail::mean_of<T> _mean{this->size()};
   };

   using moving_average_ref = basic_moving_average_ref<float>;

   ////////////////////////////////////////////////////////////////////////////
   // Exponential moving average approximates an arithmetic moving average by
   // multiplying the last result by some factor, and adding it to the next
   // sample multiplied by some other factor.
   //
   // If b = 2/(n+1), where n is the number of samples you would have used in
   // an arithmetic average, the exponential moving average will approximate
   // the arithmetic average pretty well.
   //
   //    n: the number of samples.
   //    y: current value.
   //
   // See: https://www.dsprelated.com/showthread/comp.dsp/47981-1.php
   //
   // NB: n is the SMA-equivalent span, NOT the 1/e time constant (which is
   // ~n/2). This is the same span convention the envelope followers use
   // (ar_/peak_envelope_follower, via exp(-2/(sps*dur))).
   //
   // The exp_moving_average<n> template computes b at compile-time, where n
   // is supplied as a compile-time parameter.
   ////////////////////////////////////////////////////////////////////////////
   template <std::size_t n>
   struct exp_moving_average
   {
      static constexpr float b = 2.0f / (n + 1);
      static constexpr float b_ = 1.0f - b;

      exp_moving_average(float y_ = 0.0f)
       : y(y_)
      {}

      float operator()(float s)
      {
         return y = b * s + b_ * y;
      }

      float operator()() const
      {
         return y;
      }

      exp_moving_average& operator=(float y_)
      {
         y = y_;
         return *this;
      }

      float y = 0.0f;
   };

   ////////////////////////////////////////////////////////////////////////////
   // The rt_exp_moving_average class computes b at run time, where n is
   // supplied as a runtime parameter.
   ////////////////////////////////////////////////////////////////////////////
   struct rt_exp_moving_average
   {
      using self_type = rt_exp_moving_average;

      rt_exp_moving_average(float n, float y_ = 0.0f)
       : y(y_)
       , b(2.0f / (n + 1))
       , b_(1.0f - b)
      {}

      rt_exp_moving_average(duration d, float sps, float y_ = 0.0f)
       : rt_exp_moving_average(std::size_t(sps * as_float(d)), y_)
      {}

      float operator()(float s)
      {
         return y = b * s + b_ * y;
      }

      float operator()() const
      {
         return y;
      }

      self_type& operator=(float y_)
      {
         y = y_;
         return *this;
      }

      void width(float n)
      {
         b = 2.0f / (n + 1);
         b_ = 1.0f - b;
      }

      float y = 0.0f;
      float b, b_;
   };

   ////////////////////////////////////////////////////////////////////////////
   // Simple 2-point average filter
   ////////////////////////////////////////////////////////////////////////////
   struct moving_average2
   {
      float operator()(float s)
      {
         y = (s + _prev) / 2.0f;
         _prev = s;
         return y;
      }

      float operator()() const
      {
         return y;
      }

      float y = 0.0f;
      float _prev= 0.0f;
   };
}

#endif
