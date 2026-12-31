/* SPDX-License-Identifier: GPL-3.0-or-later
 * Application-only handoff. The Ghostlight Director decides wear, removal
 * and retry timing. Flip counters below are diagnostics only.
 */
#pragma once
#include "presenter.h"

enum gh_display {
    GH_IDLE, GH_ENTERING, GH_SYSTEM, GH_BOUNDARY, GH_LOCATING, GH_LIBRARY,
    GH_RETURNING, GH_NO_OUTPUT, GH_TV
};
static inline const char *gh_display_name(int state)
{
    static const char *const names[]={
        "auto","starting","system","boundary","locating","library",
        "returning","display","tv"
    };
    return state>=0 && state<=GH_TV?names[state]:"tv";
}

typedef struct {
    uint64_t polled,progress,flips,marker,first_picture;
    unsigned polls,failures;
    int flip_rc;
    bool seen,shown;
} gh_presentation;

/* PS5VR trace_system_screen: sample completed VideoOut flips as well as
 * successful submissions. A black or occluded pair never earns ownership. */
static inline void gh_flipped(gh_presentation *s,uint64_t now,uint64_t frame,
                              int rc,uint64_t flips,uint64_t marker)
{
    s->polled=now;
    s->polls++;
    s->flip_rc=rc;
    if(rc){s->failures++;return;}
    const bool advanced=s->seen && flips>s->flips;
    if(!s->seen || advanced || flips<s->flips)s->progress=now;
    s->seen=true;
    s->flips=flips;
    s->marker=marker<=frame?marker:0;
    if(s->first_picture && advanced && (!s->marker || s->marker>=s->first_picture))
        s->shown=true;
}

static inline void gh_image(gh_presentation *s,uint64_t now,uint64_t frame,bool picture)
{
    if(!picture){
        s->first_picture=0;
        s->shown=false;
    }else if(!s->first_picture){
        s->first_picture=frame;
        s->progress=now;
    }
}
