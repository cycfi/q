/*=============================================================================
   Copyright (c) 2019-2026 Joel de Guzman

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#if !defined(Q_PLUG_PLUGIN_HPP_SEPTEMBER_6_2026)
#define Q_PLUG_PLUGIN_HPP_SEPTEMBER_6_2026

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <optional>
#include <q_plug/base_plugin.hpp>
#include <q_plug/processor.hpp>
#include <q_plug/controller.hpp>
#include <q_plug/presenter.hpp>

namespace cycfi::q_plug
{
   ////////////////////////////////////////////////////////////////////////////
   // Client supplied. The controller is made first; it is the hub the other
   // two are given. Neither the processor nor the presenter sees the other.
   ////////////////////////////////////////////////////////////////////////////
   controller_ptr    make_controller();
   processor_ptr     make_processor(controller& ctl);
   presenter_ptr     make_presenter(controller& ctl);

   ////////////////////////////////////////////////////////////////////////////
   // The plugin
   //
   // The one concrete base_plugin. It composes a processor, a controller and
   // a presenter, and forwards each host callback to the one that owns it.
   // A headless plugin returns nullptr from make_presenter: no view, and
   // the host is told so.
   ////////////////////////////////////////////////////////////////////////////
   class plugin : public base_plugin, edit_sink, view_sink, midi_sink
   {
   public:
                              plugin();

   protected:

      bool                    init() override;
      bool                    activate(std::uint32_t sps
                               , std::uint32_t min_frames
                               , std::uint32_t max_frames) override;
      void                    deactivate() override;
      void                    on_main_thread() override;
      void                    reset() override;
      void                    process(in_channels const& in
                               , out_channels const& out) override;
      std::uint32_t           tail() const override;
      bool                    can_sleep() const override;

      bool                    has_midi_input() const override;
      bool                    has_midi_output() const override;
      void                    midi(q::midi_1_0::raw_message msg
                               , std::size_t time) override;
      void                    midi(q::midi_2_0::packet const& p
                               , std::size_t time) override;

      channel_config          channels() const override;
      bool                    accepts(channel_config config) const override;
      void                    channels(channel_config config) override;

      parameter_list          parameters() const override;
      double                  get_parameter(int id) const override;
      void                    set_parameter(int id, double value) override;

      bool                    save_state(byte_ostream& out) const override;
      bool                    load_state(byte_istream& in) override;

      bool                    has_view() const override;
      bool                    create_view() override;
      elements::extent        view_size() const override;
      elements::view_limits   view_limits() const override;
      bool                    resize_view(elements::extent size) override;
      float                   view_aspect_ratio() const override;
      bool                    attach_view(void* parent) override;
      void                    detach_view() override;
      void                    show_view(bool show) override;
      bool                    scale_view(double scale) override;
      float                   view_pixel_scale() const override;

      // edit_sink: the controller's GUI edits, on to the host
      void                    begin_edit(int id) override;
      void                    edit_parameter(int id, double value) override;
      void                    end_edit(int id) override;
      void                    request_callback() override;

      // view_sink: the presenter's requests, on to the host
      bool                    request_resize(elements::extent size) override;

      // midi_sink: what the processor sends, on to the host
      void                    send_midi(q::midi_2_0::packet const& p
                               , std::size_t time) override;

   private:

      // Under this, -120 dB, a sample is silence. Hosts differ in what
      // they send for it: some send 1e-10, not zero.
      static constexpr float  silence = 1e-6f;

      static bool             is_silent(auto const& channels);
      void                    process_or_sleep(
                                 in_channels const& in
                               , out_channels const& out);
      void                    stay_awake();
      void                    advance_clock(std::size_t frames);

      controller_ptr          _controller;
      processor_ptr           _processor;
      presenter_ptr           _presenter;
      std::optional<channel_config> _channels;  // once the host asks for one
      std::uint32_t           _changes = 0;     // the count last seen
      std::int64_t            _called_for = -1; // the due time asked for
      std::uint64_t           _quiet = 0;       // frames of silence so far
      std::atomic<bool>       _asleep = false;
      std::atomic<bool>       _touched = false; // since the last block
   };

   ////////////////////////////////////////////////////////////////////////////
   // Inline implementation
   ////////////////////////////////////////////////////////////////////////////
   inline plugin::plugin()
    : _controller(make_controller())
    , _processor(make_processor(*_controller))
    , _presenter(make_presenter(*_controller))
   {
      _controller->init(static_cast<edit_sink&>(*this));
      if (_presenter)
         _presenter->sink(static_cast<view_sink&>(*this));
      _processor->_midi_out = static_cast<midi_sink*>(this);
   }

   inline bool plugin::init()
   {
      _controller->load_first_preset();
      return true;
   }

   inline bool plugin::activate(std::uint32_t sps
    , std::uint32_t, std::uint32_t max_frames)
   {
      _processor->_sps = sps;
      _processor->_max_frames = max_frames;
      _controller->_clock.sps(sps);
      _changes = _controller->changes();
      _processor->activate();
      _processor->reset();
      stay_awake();
      return true;
   }

   inline void plugin::deactivate()
   {
      _processor->deactivate();
   }

   // What the controller was posted runs first, so the models take up
   // any edits it makes.
   inline void plugin::on_main_thread()
   {
      _controller->_posted.poll();
      _controller->update_models();
   }

   inline void plugin::reset()
   {
      _processor->reset();
      stay_awake();
   }

   // Each piece of a block between events: if a parameter changed since
   // the last, the processor hears it first, once.
   inline void plugin::process(in_channels const& in, out_channels const& out)
   {
      if (auto const n = _controller->changes(); n != _changes)
      {
         _changes = n;
         stay_awake();
         _processor->parameters_changed();
      }
      process_or_sleep(in, out);
      advance_clock(out.frames.size());
   }

   // The search stops at the first sample that is not silence: while there
   // is sound, almost at once.
   inline bool plugin::is_silent(auto const& channels)
   {
      for (std::size_t ch = 0; ch != channels.size(); ++ch)
      {
         auto const x = channels[ch];
         auto const quiet = [](float s) { return std::abs(s) < silence; };
         if (!std::all_of(x.begin(), x.end(), quiet))
            return false;
      }
      return true;
   }

   // A block is processed whole or not at all, so a note that starts
   // within one loses nothing. The input is looked at first: the host may
   // give one buffer for both.
   inline void plugin::process_or_sleep(
      in_channels const& in, out_channels const& out)
   {
      if (_touched.exchange(false))
         _quiet = 0;

      auto const tail = _processor->tail();
      bool const quiet = tail < infinite_tail && is_silent(in);
      if (quiet && _quiet > tail)
      {
         for (std::size_t ch = 0; ch != out.size(); ++ch)
            std::fill(out[ch].begin(), out[ch].end(), 0.0f);
         return;
      }

      _processor->process(in, out);
      _quiet = quiet && is_silent(out) ? _quiet + out.frames.size() : 0;
      _asleep = _quiet > tail;
   }

   // Something reached the processor: count its silence afresh.
   inline void plugin::stay_awake()
   {
      _touched = true;
   }

   inline std::uint32_t plugin::tail() const
   {
      return _processor->tail();
   }

   // Not while a task the processor posted waits: it is due in audio time,
   // which stands still if the host stops calling.
   inline bool plugin::can_sleep() const
   {
      constexpr auto none = std::numeric_limits<std::int64_t>::max();
      return _asleep && !_touched && _controller->_posted.next_due() == none;
   }

   // The audio clock moves with the frames processed. When the earliest
   // task the processor posted with a delay comes due, the host is asked,
   // once, to call on_main_thread, which runs it.
   inline void plugin::advance_clock(std::size_t frames)
   {
      auto& clock = _controller->_clock;
      clock.advance(frames);
      auto const due = _controller->_posted.next_due();
      if (clock.now() >= due && due != _called_for)
      {
         _called_for = due;
         base_plugin::request_callback();
      }
   }

   inline bool plugin::has_midi_input() const
   {
      return _processor->has_midi_input();
   }

   inline void plugin::midi(q::midi_1_0::raw_message msg, std::size_t time)
   {
      stay_awake();
      _processor->midi(msg, time);
   }

   inline void plugin::midi(q::midi_2_0::packet const& p, std::size_t time)
   {
      stay_awake();
      _processor->midi(p, time);
   }

   inline bool plugin::has_midi_output() const
   {
      return _processor->has_midi_output();
   }

   // A processor that sends is not silent, whatever its audio.
   inline void plugin::send_midi(
      q::midi_2_0::packet const& p, std::size_t time)
   {
      stay_awake();
      base_plugin::send_midi(p, time);
   }

   inline channel_config plugin::channels() const
   {
      return _channels ? *_channels : _processor->channels();
   }

   inline bool plugin::accepts(channel_config config) const
   {
      return _processor->accepts(config);
   }

   inline void plugin::channels(channel_config config)
   {
      _channels = config;
   }

   inline plugin::parameter_list plugin::parameters() const
   {
      return _controller->parameters();
   }

   inline double plugin::get_parameter(int id) const
   {
      return _controller->get_parameter(id);
   }

   inline void plugin::set_parameter(int id, double value)
   {
      _controller->set_parameter(id, value);
      stay_awake();
   }

   inline bool plugin::save_state(byte_ostream& out) const
   {
      // An open editor whose content fits it holds the zoom in its scale
      if (_presenter && _presenter->view())
         _controller->view_scale(_presenter->zoom());
      return _controller->save_state(out);
   }

   inline bool plugin::load_state(byte_istream& in)
   {
      auto const ok = _controller->load_state(in);
      stay_awake();
      return ok;
   }

   inline bool plugin::has_view() const
   {
      return bool(_presenter);
   }

   inline bool plugin::create_view()
   {
      return _presenter && _presenter->create(info().view_size);
   }

   // The live view's size once it exists, the opening size before that.
   // Where the view is built only once the host's window arrives, as on
   // Windows and X11, a host asks for the size before there is one. The
   // answer then is what the view will open at: the declared size at the
   // saved zoom, and fixed, since the content's limits are not known yet.
   inline elements::extent plugin::view_size() const
   {
      auto s = _presenter ? _presenter->size() : elements::extent{0, 0};
      if (s.x > 0 && s.y > 0)
         return s;
      auto const zoom = _presenter ? _presenter->zoom() : 1.0f;
      return {std::round(info().view_size.x * zoom)
       , std::round(info().view_size.y * zoom)};
   }

   inline elements::view_limits plugin::view_limits() const
   {
      if (_presenter && _presenter->view())
         return _presenter->limits();
      auto const s = view_size();
      return {s, s};
   }

   inline bool plugin::resize_view(elements::extent size)
   {
      return _presenter && _presenter->resize(size);
   }

   inline float plugin::view_aspect_ratio() const
   {
      if (_presenter && _presenter->view())
         return _presenter->view()->aspect_ratio();
      return 0;
   }

   inline bool plugin::attach_view(void* parent)
   {
      return _presenter && _presenter->attach(parent, info().view_size);
   }

   inline void plugin::detach_view()
   {
      if (_presenter)
         _presenter->detach();
   }

   inline void plugin::show_view(bool show)
   {
      if (_presenter)
         _presenter->show(show);
   }

   // The plugin works its scale out from the OS, as CLAP allows and as
   // Elements does, so a host's own figure is declined: see pixel_scale.
   inline bool plugin::scale_view(double scale)
   {
      return scale == 1.0;
   }

   inline float plugin::view_pixel_scale() const
   {
      if (_presenter)
         return _presenter->pixel_scale();
      return detail::pixel_scale(nullptr);
   }

   inline void plugin::begin_edit(int id)
   {
      base_plugin::begin_edit(id);
   }

   inline void plugin::edit_parameter(int id, double value)
   {
      stay_awake();
      base_plugin::edit_parameter(id, value);
   }

   inline void plugin::end_edit(int id)
   {
      base_plugin::end_edit(id);
   }

   inline void plugin::request_callback()
   {
      base_plugin::request_callback();
   }

   inline bool plugin::request_resize(elements::extent size)
   {
      return request_view_resize(size);
   }
}

#endif
