// SPDX-License-Identifier: GPL-3.0-or-later
import assert from 'node:assert/strict';
import {WIDTH, HEIGHT, PER_UNIT, fromHD} from '../../app/ghost-vr/src/ui/resolution.js';
import {readFileSync} from 'node:fs';
import {resolve} from 'node:path';
import {senseNavigation, pointerTarget} from '../../app/ghost-vr/src/ui/sensepointer.js';

const focus = resolve(process.env.PS5_REACT, 'runtime/js/focus');
const {FocusManager} = await import(resolve(focus, 'manager.js'));
const {shownIn} = await import(resolve(focus, 'frames.js'));
const manager = new FocusManager();
const clicks = [];
function add(name, scope, x, frame = null) {
  const node = manager.createNode(scope, frame, {focusKey: name, onPress: () => clicks.push(name)});
  manager.register(node);
  manager.setRect(node, {x, y: 0, width: 100, height: 100});
  return node;
}
const a = add('Home', manager.root, 0), b = add('Library', manager.root, 100);
manager.focus(a);
const point = senseNavigation(manager, shownIn, 200, 100);
const hit = {u: .75, v: .5, hand: 1};
point(hit, 40);
assert.equal(manager.focused, a);
point(hit, 40);
point(hit, 40);
assert.equal(manager.focused, b);
manager.focus(a);
point(hit, 30);
assert.equal(manager.focused, a, 'stationary ray respects pad focus');
point({...hit, press: true}, 16);
assert.deepEqual(clicks, ['Library']);
const dialog = manager.createScope(manager.root, {trap: true});
const close = add('Close', dialog, 0);
manager.focus(close);
point({...hit, press: true}, 16);
assert.equal(manager.focused, close);
assert.deepEqual(clicks, ['Library']);
dialog.props.inert = true;
manager.focus(a);
const frame = {x: 100, y: 0, viewport: {x: 100, y: 0, width: 70, height: 100}};
const scrolled = add('Card', manager.root, 200, frame);
assert.equal(pointerTarget(manager, shownIn, hit, 200, 100), scrolled);
assert.equal(pointerTarget(manager, shownIn, {...hit, u: .9}, 200, 100), b);
assert.equal(pointerTarget(manager, shownIn, {...hit, u: 1}, 200, 100), null);
console.log('Loft pointer follows the active, visible React controls');

// The app draws at the TV's size, and 1.5 times that only on a start for the loft (engine/build_app.py, loft_tv).
const manifest = JSON.parse(readFileSync(new URL('../../app/ghost-vr/app.json', import.meta.url)));
assert.deepEqual(manifest.render, {width: 1920, height: 1080});
assert.deepEqual({width: WIDTH, height: HEIGHT}, manifest.render);
assert.equal(fromHD(1920), WIDTH);
assert.equal(fromHD(1080), HEIGHT);
assert.equal(PER_UNIT * 1280, WIDTH);
