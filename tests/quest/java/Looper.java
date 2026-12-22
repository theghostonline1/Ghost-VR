// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
package android.os;

public final class Looper {
  private static final Object queue = new Object();

  public static void loop() {
    synchronized (queue) {
      try { queue.wait(); } catch (InterruptedException e) { Thread.currentThread().interrupt(); }
    }
  }
}
