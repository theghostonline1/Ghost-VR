// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
package com.ghostvr.probe;

import android.app.Activity;

/** Only for newer Android than a Quest says it is (12L). */
final class Newer {
    static void use(Activity activity) { throw new IllegalStateException("version check ignored"); }
}
