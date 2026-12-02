/*=============================================================================
   Copyright (c) 2014-2026 Joel de Guzman. All rights reserved.

   Distributed under the MIT License [ https://opensource.org/licenses/MIT ]
=============================================================================*/
#if !defined(Q_EXPERIMENTS_WAVEGUIDE_LIVE_PRESENTER_HPP)
#define Q_EXPERIMENTS_WAVEGUIDE_LIVE_PRESENTER_HPP

#include <q_plug/presenter.hpp>
#include "waveguide_live_controller.hpp"

namespace elements = cycfi::elements;

class waveguide_live_presenter : public q_plug::presenter
{
public:
                        waveguide_live_presenter(
                           waveguide_live_controller& ctl);

protected:

   void                 on_attach(elements::view& view_) override;

private:

   waveguide_live_controller& _ctl;
};

#endif
