/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#include "waveguide_live_presenter.hpp"
#include <elements.hpp>

waveguide_live_presenter::waveguide_live_presenter(
   waveguide_live_controller& ctl)
 : q_plug::presenter(ctl)
 , _ctl(ctl)
{}

using namespace cycfi::elements;

namespace
{
   auto constexpr bkd_color = rgba(35, 35, 37, 255);

   // As Q's Anna examples: one slider per knob, four major divisions, a
   // label at each, bottom to top.
   template <typename... Labels>
   auto make_slider(Labels&&... labels)
   {
      static_assert(sizeof...(Labels) == 5, "one label per major tick");
      return share(
         slider(
            basic_rect_thumb<24, 14>()
          , slider_labels<20>(
               slider_marks_lin<28, 4, 5>(basic_track<6, true>())
             , 0.7, std::forward<Labels>(labels)...)
         )
      );
   }

   template <typename Subject>
   auto captioned(Subject&& subject, char const* text)
   {
      return align_center(
         caption(
            vmargin({8, 8}, std::forward<Subject>(subject))
          , text, 0.9));
   }
}

void waveguide_live_presenter::on_attach(elements::view& view_)
{
   using ctl = waveguide_live_controller;
   auto const& params = _ctl.parameters();

   auto pluck = make_slider(".1", ".2", ".3", ".4", ".5");
   auto width = make_slider("0", ".25", ".5", ".75", "1");
   auto apex = make_slider("0", ".25", ".5", ".75", "1");
   auto ring = make_slider("500", "1k", "2k", "4k", "8k");
   auto ring_q = make_slider(".5", "1", "2", "4", "8");
   auto loss = make_slider("0", ".1", ".2", ".3", ".4");
   auto body = make_slider("0", "25", "50", "75", "100");
   auto bridge = make_slider("0", "25", "50", "75", "100");
   auto volume = make_slider("-30", "-20", "-10", "0", "10");

   auto link = [&](int id, auto control)
   {
      bind(id, control, params[id]);
   };

   link(ctl::pluck_id, pluck);
   link(ctl::width_id, width);
   link(ctl::apex_id, apex);
   link(ctl::ring_id, ring);
   link(ctl::ring_q_id, ring_q);
   link(ctl::loss_id, loss);
   link(ctl::body_id, body);
   link(ctl::bridge_id, bridge);
   link(ctl::volume_id, volume);

   view_.content(
      fixed_size({860, 346},
         margin({10, 10, 10, 10},
            htile(
               margin({6, 6, 6, 6}, group("Pick",
                  margin({14, 42, 14, 14},
                     vmin_size(200,
                        htile(
                           captioned(hold(pluck), "Pluck"),
                           captioned(hold(width), "Width"),
                           captioned(hold(apex), "Apex"),
                           captioned(hold(ring), "Ring"),
                           captioned(hold(ring_q), "Ring Q")
                        )
                     )
                  )
                , 1.0, false)),
               margin({6, 6, 6, 6}, group("String and Body",
                  margin({14, 42, 14, 14},
                     vmin_size(200,
                        htile(
                           captioned(hold(loss), "Loss"),
                           captioned(hold(body), "Body"),
                           captioned(hold(bridge), "Bridge"),
                           captioned(hold(volume), "Volume")
                        )
                     )
                  )
                , 1.0, false))
            )
         )
      ),
      box(bkd_color)
   );
}
