// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
package com.venture.dex;

import java.io.File;
import java.io.FileOutputStream;
import java.io.PrintStream;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.net.URL;
import java.net.URLClassLoader;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;

/** One converter step ("java [-X...] -cp CP Main args...") in this JVM.
 *
 * Each step gets its own class loader over its class path (parent: the platform loader, so the
 * game's class path is never searched), its own stdout/stderr (the step's log, which ApkCache reads
 * back), and that loader as the thread's context loader. Verify is the one step that can only end
 * by System.exit when it finds failures and it loads every class to check them, so it is not run:
 * HotSpot verifies each class of the game's as it loads anyway, and ApkCache treats a missing
 * verification list as no failures. */
final class InProcess {
    private InProcess() {}

    static int run(List<String> command, Path log) {
        int i = 1;  // command[0] is the java executable
        String classPath = null;
        while (i < command.size() && command.get(i).startsWith("-")) {
            if (command.get(i).equals("-cp") || command.get(i).equals("-classpath")) classPath = command.get(++i);
            i++;  // -Xmx2g, -Xverify:all: this JVM's own settings stay
        }
        if (classPath == null || i >= command.size()) return 2;
        String main = command.get(i);
        String[] args = command.subList(i + 1, command.size()).toArray(new String[0]);
        PrintStream out = System.out, err = System.err;
        Thread thread = Thread.currentThread();
        ClassLoader context = thread.getContextClassLoader();
        try (PrintStream to = new PrintStream(new FileOutputStream(log.toFile()), true, "UTF-8")) {
            if (main.equals("com.venture.dex.Verify")) {
                to.println("ghostvr: verification is left to HotSpot as each class loads (in-process conversion)");
                return 0;
            }
            try (URLClassLoader loader = new URLClassLoader(urls(classPath), ClassLoader.getPlatformClassLoader())) {
                System.setOut(to);
                System.setErr(to);
                thread.setContextClassLoader(loader);
                Method entry = Class.forName(main, true, loader).getMethod("main", String[].class);
                entry.invoke(null, (Object) args);
                return 0;
            } catch (InvocationTargetException e) {
                e.getCause().printStackTrace(to);
                return 1;
            } catch (Exception e) {
                e.printStackTrace(to);
                return 1;
            } finally {
                System.setOut(out);
                System.setErr(err);
                thread.setContextClassLoader(context);
            }
        } catch (Exception e) {
            e.printStackTrace(err);
            return 1;
        }
    }

    /** A java -cp value: entries split on the path separator, "dir/*" as every jar in dir. */
    static URL[] urls(String classPath) throws Exception {
        List<URL> urls = new ArrayList<>();
        for (String entry : classPath.split(File.pathSeparator)) {
            if (entry.isEmpty()) continue;
            if (entry.endsWith(File.separator + "*") || entry.endsWith("/*")) {
                Path dir = Path.of(entry.substring(0, entry.length() - 2));
                try (var list = Files.list(dir)) {
                    for (Path jar : list.sorted().toList())
                        if (jar.getFileName().toString().endsWith(".jar")) urls.add(jar.toUri().toURL());
                }
            } else {
                urls.add(Path.of(entry).toUri().toURL());
            }
        }
        return urls.toArray(new URL[0]);
    }
}
