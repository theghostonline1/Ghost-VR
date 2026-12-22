// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
package ghostvr.test;

import java.io.File;
import java.nio.file.Files;
import java.nio.file.Path;

public final class ObbCheck {
  // Google's downloader library (Helpers.doesFileExist): exists() and length() of the file under Android/obb
  public static long fileLength(String path) {
    File file = new File(path);
    return file.exists() ? file.length() : -1;
  }
  public static long nioSize(String path) {
    try { return Files.size(Path.of(path)); } catch (Exception e) { return -1; }
  }
  public static boolean listed(String folder, String name) {
    String[] names = new File(folder).list();
    if (names != null) for (String n : names) if (n.equals(name)) return true;
    return false;
  }
}
