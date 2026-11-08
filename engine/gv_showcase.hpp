// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// The showcase upload in the app's process, on Playden's HTTP client (engine/playden): the parts of a
// clip go to theghostonline.dev, since PS5 React's own requests take only text. JavaScript starts it,
// follows it and stops it with globalThis.__ghostvr.call(name, jsonArgs):
//   showcase.upload.start   {path, titles, url, token, offset, bytes, chunk}, one at a time
//   showcase.upload.poll    {sent, total} or {done: true}, or {error}
//   showcase.upload.stop
//   eboot.upload.start      {path, url, token, offset, bytes, chunk}: a PS4 game's eboot.bin that TGOVR kept
//                           (/data/tgovr/eboot/<TITLEID>.bin) to the address a report's answer gave; it
//                           takes the same slot as a clip (one upload at a time), .poll and .stop as theirs
//   showcase.thumbs         {base}: where the clip thumbnails are served to the app's pictures, on
//                           127.0.0.1 (PS5 React draws pictures only from http URLs)
// The rest of the exchange (start, done, status, remove) is small JSON and stays in JavaScript
// (app/ghost-vr/src/data/showcase.js).
#pragma once
#include <string>

namespace gv_showcase {

// The CA bundle's real path, before the first call.
void configure(const std::string &ca_bundle);

std::string call(const std::string &name, const std::string &args);

}  // namespace gv_showcase
