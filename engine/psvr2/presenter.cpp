// SPDX-License-Identifier: GPL-3.0-or-later
// Native counterpart of Ghostlight app_presenter.cpp. The same Director
// runs in the title and in the host session test. PS5 React owns the TV.
#include "presenter.h"
#include "ghostlight/presentation.h"

static presentation::Director director;

void gv_presenter_reset() { director = presentation::Director{}; }

gv_handoff gv_presenter_tick(uint64_t now, int worn, bool active, bool stereo,
                             bool system, bool automatic) {
    presentation::Sample sample;
    sample.now = double(now) / 1000000.0;
    sample.supported = true;
    sample.preference = automatic ? presentation::Preference::Automatic : presentation::Preference::Tv;
    sample.worn = worn;
    sample.session = active;
    sample.stereo = stereo;
    sample.system = system;
    const auto decision = director.step(sample);
    return {decision.start, decision.stop, decision.owner == presentation::Owner::Headset};
}

void gv_presenter_started(uint64_t now, bool ok) { director.started(double(now) / 1000000.0, ok); }
void gv_presenter_stopped() { director.stopped(); }
