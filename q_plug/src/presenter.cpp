/*=============================================================================
   Copyright (c) 2019-2026 Joel de Guzman

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#include <q_plug/presenter.hpp>
#include <q_plug/log.hpp>
#include <q_plug/host_view.hpp>
#include <algorithm>
#include <cmath>
#include <chrono>

namespace cycfi::q_plug
{
   namespace
   {
      // Opening an editor should feel instant. These say where the time
      // goes when it does not.
      struct stopwatch
      {
         double ms() const
         {
            // Qualified: cycfi::q::duration is a type name in scope here.
            return std::chrono::duration<double, std::milli>(
               std::chrono::steady_clock::now() - _start).count();
         }

         std::chrono::steady_clock::time_point _start =
            std::chrono::steady_clock::now();
      };

      void destroy_view(detail::plugin_view* v)
      {
         delete v;
      }
   }

   presenter::presenter(controller& ctl)
    : _ctl(ctl)
    , _view(nullptr, &destroy_view)
   {}

   presenter::~presenter()
   {
      detach();
   }

   bool presenter::create(elements::extent size_)
   {
      if (_view || !detail::unparented_view_ok)
         return true;
      return build(nullptr, size_);
   }

   bool presenter::build(void* parent, elements::extent size_)
   {
      stopwatch total;

      // The size given is the one the plugin declares, at a scale of one.
      // The editor opens at the scale it was left at, so the view is born
      // at that size and the host is told it from the start. Asked for
      // after the fact, a host that has already read the declared size
      // may push it back, and then its window and the view disagree.
      auto const scale = zoom();
      _declared = size_;
      size_ = {std::round(size_.x * scale), std::round(size_.y * scale)};
      Q_PLUG_LOG(window, "view opens at {}x{}, scale {}", size_.x, size_.y
       , scale);

      // The first view in the process also registers the fonts.
      stopwatch making;
      _view.reset(detail::make_view(parent, size_));
      Q_PLUG_LOG(window, "view made in {:.1f} ms", making.ms());

      // One dispatcher for every bound control's gestures: the view has a
      // single on_tracking, so each binding cannot have its own.
      _view->on_tracking =
         [this](elements::element& e, elements::element::tracking state)
         {
            for (auto const& g : _gestures)
            {
               auto el = g.element.lock();
               if (el.get() != &e)
                  continue;
               if (state == elements::element::begin_tracking)
                  _ctl.begin_edit(g.index);
               else if (state == elements::element::end_tracking)
                  _ctl.end_edit(g.index);
            }
         };

      // Zoom, the same in every plugin: the action key, Command on macOS
      // and Control elsewhere, with plus or minus, a tenth at a time, and
      // zero for the size the plugin declares.
      // Scaling the content changes its limits, and the view asks the
      // host for a window to match on its next draw.
      _view->on_key =
         [this](elements::key_info const& k)
         {
            using elements::key_code;
            using elements::key_action;

            if (k.action == key_action::release
             || !(k.modifiers & elements::mod_action))
               return false;

            // A zoom key is taken whether or not the scale moves. At a
            // stop the editor stays where it is, and the key still belongs
            // to the editor rather than falling through to the host.
            if (k.key == key_code::equal || k.key == key_code::kp_add)
               zoom_in();
            else if (k.key == key_code::minus || k.key == key_code::kp_subtract)
               zoom_out();
            else if (k.key == key_code::_0 || k.key == key_code::kp_0)
               actual_size();
            else
               return false;
            return true;
         };

      // The scale goes on before the content, since setting the content
      // is what first works out its limits, and those must already be
      // the scaled ones: resize below keeps the view inside them.
      _view->scale(scale);

      stopwatch content;
      on_attach(*_view);
      Q_PLUG_LOG(window, "content built in {:.1f} ms", content.ms());

      // When the content's limits change, keep the host's window inside
      // them. Hosts deal in whole pixels and a scaled limit is rarely
      // whole, so what is asked for is rounded, and resize below accepts
      // what the host gives back. A host that grants the size need not
      // call set_size (clap.gui), and through a VST3 wrapper a view of
      // fixed size never gets one, so the view takes the size itself.
      _view->on_change_limits =
         [this](elements::view_limits l)
         {
            auto s = _view->size();
            auto w = std::round(std::clamp(s.x, l.min.x, l.max.x));
            auto h = std::round(std::clamp(s.y, l.min.y, l.max.y));
            if (w != s.x || h != s.y)
            {
               Q_PLUG_LOG(window, "limits {}x{} to {}x{}: asking for {}x{}"
                , l.min.x, l.min.y, l.max.x, l.max.y, w, h);
               if (request_resize({w, h}))
                  resize({w, h});
            }
         };

      stopwatch sizing;
      resize(size_);
      Q_PLUG_LOG(window, "sized in {:.1f} ms, create: {:.1f} ms"
       , sizing.ms(), total.ms());
      return true;
   }

   bool presenter::attach(void* parent, elements::extent size_)
   {
      if (!parent)
         return false;
      if (!_view && !build(parent, size_))
         return false;

      stopwatch attaching;
      detail::add_subview(parent, _view->host());
      _view->refresh();
      Q_PLUG_LOG(window, "attach: {:.1f} ms", attaching.ms());
      return true;
   }

   void presenter::detach()
   {
      if (_view)
      {
         // The zoom rides in the state: keep what the fit left it at
         if (fits())
            _ctl.view_scale(_view->scale());
         on_detach();
         _gestures.clear();
         _proxies.clear();
         _view.reset();
      }
   }

   void presenter::show(bool show)
   {
      if (_view && show)
         _view->refresh();
   }

   // Steps are counted off the grid, never added to the scale: a step of
   // 0.1 added three times leaves 0.70000005, and each step carries the
   // error into the next. They are counted in whole percent: in float,
   // 0.75 / 0.1 rounds to 7.5, which lround takes to 8, and a step up from
   // 75% landed on 90%. A step goes to the next stop, a multiple of 10%,
   // up or down. A state file written by an older build, or by hand, can
   // hold any scale, so the count is taken from wherever it is.
   void presenter::zoom_by(int steps)
   {
      auto pct = std::lround(zoom() * 100);
      for (; steps > 0; --steps)
         pct = (pct / 10 + 1) * 10;
      for (; steps < 0; ++steps)
         pct = ((pct + 9) / 10 - 1) * 10;
      zoom(pct / 100.0f);
   }

   void presenter::zoom(float scale_)
   {
      // On the same grid, so a scale arriving from anywhere else lands on
      // a stop rather than between two of them. The ends are stops too.
      auto const lo = std::lround(zoom_min * 100);
      auto const hi = std::lround(zoom_max * 100);
      auto pct = std::clamp(std::lround(scale_ * 100), lo, hi);
      if (pct != lo)
         pct = std::lround(pct / 10.0) * 10;
      scale_ = std::clamp(pct, lo, hi) / 100.0f;
      if (scale_ == zoom())
         return;
      Q_PLUG_LOG(window, "zoom {}", scale_);
      _ctl.view_scale(scale_);
      if (!_view)
         return;

      // Content that fits the view scales with its size: the window is
      // resized to the declared size at the scale, and the fit sets the
      // scale from it
      if (fits())
      {
         auto const s = elements::extent{
            std::round(_declared.x * scale_), std::round(_declared.y * scale_)};
         if (request_resize(s))
            resize(s);
      }
      else
      {
         _view->scale(scale_);
      }
   }

   // Content that fits the view sets the scale itself, from the view's
   // size, however the window got that size: the scale is the zoom.
   float presenter::zoom() const
   {
      return fits() ? _view->scale() : _ctl.view_scale();
   }

   bool presenter::fits() const
   {
      return _view && _view->aspect_ratio() > 0;
   }

   elements::extent presenter::size() const
   {
      return _view ? _view->size() : elements::extent{0, 0};
   }

   elements::view_limits presenter::limits() const
   {
      return _view ? _view->limits() : elements::view_limits{};
   }

   bool presenter::request_resize(elements::extent size_)
   {
      return _sink && _sink->request_resize(size_);
   }

   // The host is told whether the size it asked for is the size it got.
   // A view with fixed limits refuses anything else, which is what the
   // clap.gui contract asks for: a host that wants a size it can have
   // calls adjust_size first. The limits are widened to whole pixels
   // first, since that is all a host can ask for.
   bool presenter::resize(elements::extent size_)
   {
      if (!_view)
         return false;
      auto l = limits();
      auto w = std::clamp(size_.x, std::floor(l.min.x), std::ceil(l.max.x));
      auto h = std::clamp(size_.y, std::floor(l.min.y), std::ceil(l.max.y));
      _view->size(elements::extent{w, h});

      // Content that fits the view takes its scale from the size, and the
      // zoom, which rides in the state, follows it: a reopened editor
      // comes back at this size
      if (fits() && _declared.x > 0 && _declared.y > 0)
         _ctl.view_scale(std::min(w / _declared.x, h / _declared.y));
      return w == size_.x && h == size_.y;
   }
}
