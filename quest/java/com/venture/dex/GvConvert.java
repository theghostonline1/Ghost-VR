// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
package com.venture.dex;

import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;

/** Venture's APK conversion inside the game's own JVM (ghostvr_jitmap.dll calls this right after
 * Venture creates it). Venture would start the converter as child JVMs, which a PS5 title can't.
 *
 * args are the converter's own (apk, --package, --cache, --framework, --hierarchy; a
 * --result-file is dropped, Venture already has its answer). tools is Venture's java/dex/classes.
 * Returns the converted app.jar, from Venture's cache when nothing changed. */
public final class GvConvert {
    private GvConvert() {}

    public static String convert(String[] args, String tools) throws Exception {
        System.setProperty("venture.inprocess", "true");
        ApkCache.tools = Path.of(tools).toAbsolutePath().normalize();
        ApkCache.deps = ApkCache.tools.getParent().getParent();
        List<String> kept = new ArrayList<>();
        for (int i = 0; i < args.length; i++) {
            if (args[i].equals("--result-file")) { i++; continue; }
            if (args[i].startsWith("--result-file=")) continue;
            kept.add(args[i]);
        }
        Map<String, Object> result = ApkCache.result(kept.toArray(new String[0]));
        if (result == null || !(result.get("jar") instanceof String jar))
            throw new IllegalStateException("conversion gave no app.jar");
        return jar;
    }
}
