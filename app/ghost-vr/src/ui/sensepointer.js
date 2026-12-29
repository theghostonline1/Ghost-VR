// SPDX-License-Identifier: GPL-3.0-or-later
// Point at the actual React controls. The nearest active focus trap owns
// the whole pointer, including the empty parts of a dialog.
export function pointerTarget(manager, shownIn, hit, width, height) {
  if (!hit || !(hit.u >= 0 && hit.u < 1 && hit.v >= 0 && hit.v < 1) || !manager.focused) return null;
  let trap = manager.focused.scope;
  while (trap && !trap.props.trap) trap = trap.parent;
  const point = {x: Math.floor(hit.u * width), y: Math.floor(hit.v * height), width: 1, height: 1};
  let best = null;
  for (const node of manager.nodes) {
    if (node.dead || node.props.disabled || !node.rect || node.rect.width <= 3 || node.rect.height <= 3 || (!node.props.onPress && !node.props.onFocus)) continue;
    let allowed = !trap;
    for (let scope = node.scope; scope; scope = scope.parent) {
      if (scope.dead || scope.props.inert) { allowed = false; break; }
      if (scope === trap) allowed = true;
    }
    if (!allowed || !shownIn(node.rect, node.frame, point)) continue;
    if (!best || node.order > best.order) best = node;
  }
  return best;
}

// Hover only after deliberate movement. A parked pointer must not fight
// thumbstick navigation. Pulls go to the hit control, never to old focus.
export function senseNavigation(manager, shownIn, width, height) {
  let prior = null, over = null, dwell = 0, moving = false;
  return (hit, elapsed) => {
    if (!hit) {
      prior = over = null;
      dwell = 0;
      moving = false;
      return;
    }
    if (!prior || prior.hand !== hit.hand || Math.abs(hit.u - prior.u) + Math.abs(hit.v - prior.v) > .009) {
      prior = hit;
      moving = true;
    }
    if (!moving && !hit.press) return;
    const node = pointerTarget(manager, shownIn, hit, width, height);
    if (node !== over) { over = node; dwell = 0; }
    if (!node) return;
    dwell += Math.min(elapsed, 40);
    if (!hit.press && dwell < 110) return;
    moving = false;
    if (!manager.focus(node) || manager.focused !== node || node.dead) return;
    if (hit.press && node.props.onPress) manager.press();
  };
}
