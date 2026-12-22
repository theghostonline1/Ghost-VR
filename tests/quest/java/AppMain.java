// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Stand-ins for what ghostvr_jitmap.dll's stall dump reads (quest/jitmap/stall.c): Venture's activity stack
// (com.venture.runtime.AppMain.activities, an ArrayDeque, top first) with an Unreal game's GameActivity under the
// downloader activity it starts when it finds no expansion file, and an Android main thread idle in its looper.
// ObbCheck asks for a file the way Java code does: java.io (java.dll) and NIO (nio.dll).
package com.venture.runtime;

public final class AppMain {
  private static final java.util.ArrayDeque<Object> activities = new java.util.ArrayDeque<>();

  public static void stall() throws InterruptedException {
    activities.push(new com.epicgames.ue4.GameActivity());
    activities.push(new com.epicgames.ue4.DownloaderActivity());
    Thread main = new Thread(android.os.Looper::loop, "main");
    main.setDaemon(true);
    main.start();
    while (main.getState() != Thread.State.WAITING) Thread.sleep(5);
  }
}
