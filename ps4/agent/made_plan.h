/* Which picture goes to the headset at which refresh when made pictures are on (made.c makes them, made_out.h sends
 * them).
 *
 * The game gives a frame every n refreshes (120 Hz: n = 2 at 60 a second, 4 at 30). Each gets a refresh of its own, n
 * after the one before: frames that come a little early or late don't show as uneven steps. Between: the made picture
 * takes that refresh and the frame itself the one n/2 later, so what moves in the game is shown that much later; the
 * head's turn isn't (Hmd2 turns every picture to where the head is). Ahead: the frame takes it, and n - n/2 later comes
 * a picture of how it goes on: nothing is later, what moves a little less right.
 *
 * Refreshes are counted as Hmd2 takes a picture for them (gen1_taken).
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline */
#pragma once

#define MADE_EARLY 40 /* frames in a row that could have come a refresh sooner, before they do */

typedef struct {
  int on;
  unsigned next;  /* the refresh the game's next frame is for */
  unsigned early; /* frames in a row that were ready a whole refresh before theirs */
} made_plan;

/* the refreshes a frame of the game's lasts; 0: it keeps up with the headset (or nearly), nothing to make */
static inline unsigned made_refreshes(unsigned hz, unsigned fps) {
  if (!fps || fps * 7 > hz * 4) /* under 1.75 refreshes a frame */
    return 0;
  const unsigned n = (hz + fps / 2) / fps;
  return n < 2 ? 2 : n > 4 ? 0 /* too far apart to say what is between */ : n;
}

/* The refresh of the frame that came in now. count: refreshes so far; left: what is still to do before it can go, in
 * refreshes, the part of this one that passed included. *skip: no made picture this time, from here on everything comes
 * a refresh sooner. */
static inline unsigned made_slot(made_plan *p, unsigned n, unsigned count, float left, int *skip) {
  const int spare = (int)(p->next - count);
  *skip = 0;
  if (!p->on || spare < 1 || spare > (int)n + 1) /* the first, one that is too late, or a whole frame to spare */
    p->on = 1, p->next = count + 1, p->early = 0;
  else if ((float)spare - left < 1)
    p->early = 0;
  else if (++p->early >= MADE_EARLY)
    p->early = 0, *skip = 1;
  const unsigned at = p->next;
  p->next = at + n - (unsigned)*skip;
  return at;
}
/* it, or the picture before it, came d refreshes later than it was for */
static inline void made_late(made_plan *p, unsigned d) { p->next += d, p->early = 0; }
