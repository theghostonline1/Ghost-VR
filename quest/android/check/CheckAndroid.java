// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Checks the framework FillAndroid.java made, outside a game:
//
//   java -cp <asm.jar>:<classes>:<filled.jar> CheckAndroid VENTURE.jar FILLED.jar [android.jar]
//
// every class of it verifies and links, the added classes' methods run and give what their types say, Venture's own
// classes kept every member they had, and (with the SDK's android.jar) each added class and member is Android's own.
import java.io.*;
import java.lang.reflect.*;
import java.util.*;
import java.util.zip.*;
import org.objectweb.asm.*;

public final class CheckAndroid {
    record Shape(int access, String parent, Set<String> interfaces, Map<String, Integer> members, Map<String, Object> values) {}
    static Map<String, Shape> shapes(String jar) throws IOException {
        Map<String, Shape> all = new TreeMap<>();
        try (ZipFile zip = new ZipFile(jar)) {
            for (var e = zip.entries(); e.hasMoreElements(); ) {
                ZipEntry entry = e.nextElement();
                if (!entry.getName().endsWith(".class") || entry.getName().startsWith("META-INF/")) continue;
                shape(zip.getInputStream(entry).readAllBytes(), all);
            }
        }
        return all;
    }
    static void shape(byte[] bytes, Map<String, Shape> all) {
                Shape[] s = new Shape[1]; String[] n = new String[1];
                new ClassReader(bytes).accept(new ClassVisitor(Opcodes.ASM9) {
                    @Override public void visit(int v, int access, String name, String sig, String parent, String[] i) { n[0] = name; s[0] = new Shape(access, parent, new TreeSet<>(Arrays.asList(i)), new TreeMap<>(), new TreeMap<>()); }
                    @Override public FieldVisitor visitField(int a, String name, String desc, String sig, Object v) { s[0].members.put(name + " " + desc, a); if (v != null) s[0].values.put(name + " " + desc, v); return null; }
                    @Override public MethodVisitor visitMethod(int a, String name, String desc, String sig, String[] t) { s[0].members.put(name + desc, a); return null; }
                }, ClassReader.SKIP_CODE | ClassReader.SKIP_DEBUG | ClassReader.SKIP_FRAMES);
                all.put(n[0], s[0]);
    }
    /** The JDK's own class, read the same way. */
    static final Map<String, Shape> JDK = new HashMap<>();
    static Shape jdk(String name) {
        if (!JDK.containsKey(name)) {
            try (InputStream in = ClassLoader.getPlatformClassLoader().getResourceAsStream(name + ".class")) {
                if (in == null) JDK.put(name, null); else shape(in.readAllBytes(), JDK);
            } catch (IOException e) { throw new UncheckedIOException(e); }
        }
        return JDK.get(name);
    }

    /** In the SDK's android.jar as overrides of a system-only method, so not in Android's public API file. */
    static final Set<String> UNLISTED = Set.of("canBeSatisfiedBy(Landroid/net/NetworkSpecifier;)Z", "redact()Landroid/net/NetworkSpecifier;", "getApplicableRedactions()J");
    static int wrong;
    static void wrong(String what) { if (wrong++ < 60) System.out.println("WRONG " + what); }

    public static void main(String[] args) throws Exception {
        Map<String, Shape> before = shapes(args[0]), after = shapes(args[1]);
        for (var e : before.entrySet()) {
            Shape now = after.get(e.getKey());
            if (now == null) { wrong("gone: " + e.getKey()); continue; }
            for (String m : e.getValue().members.keySet()) if (!now.members.containsKey(m)) wrong("gone: " + e.getKey() + "." + m);
        }
        if (args.length > 2) {   // Android's own, at the level of android.jar; newer classes and members aren't in it
            Map<String, Shape> sdk = shapes(args[2]);
            int classes = 0, members = 0, newer = 0;
            for (var e : after.entrySet()) {
                boolean added = !before.containsKey(e.getKey());
                Shape mine = e.getValue(), real = sdk.get(e.getKey());
                if (real == null) { if (added) newer++; continue; }
                if (added) {
                    classes++;
                    if (!mine.parent.equals(real.parent)) wrong(e.getKey() + " extends " + mine.parent + ", Android " + real.parent);
                    if (!mine.interfaces.containsAll(real.interfaces)) wrong(e.getKey() + " implements " + mine.interfaces + ", Android " + real.interfaces);
                    if (((mine.access ^ real.access) & (Opcodes.ACC_INTERFACE | Opcodes.ACC_ENUM | Opcodes.ACC_ANNOTATION)) != 0) wrong(e.getKey() + " is another kind");
                    for (var m : real.members.entrySet()) {
                        if (m.getKey().startsWith("<clinit>") || (m.getValue() & (Opcodes.ACC_PUBLIC | Opcodes.ACC_PROTECTED)) == 0 || (m.getValue() & Opcodes.ACC_SYNTHETIC) != 0) continue;
                        Integer has = mine.members.get(m.getKey());
                        if (has == null) { if (!inherited(after, e.getKey(), m.getKey()) && !UNLISTED.contains(m.getKey())) wrong("missing " + e.getKey() + "." + m.getKey()); }
                        else if (((has ^ m.getValue()) & Opcodes.ACC_STATIC) != 0) wrong("static differs: " + e.getKey() + "." + m.getKey());
                        else members++;
                    }
                }
                for (var v : mine.values.entrySet()) if (real.values.containsKey(v.getKey()) && !real.values.get(v.getKey()).equals(v.getValue()) && added)
                    wrong(e.getKey() + "." + v.getKey() + " = " + v.getValue() + ", Android " + real.values.get(v.getKey()));
            }
            System.out.printf("against Android: %d added classes and %d of their members are its own; %d classes are newer than that android.jar%n", classes, members, newer);
        }
        // Venture's own classes: every public member of that Android is there now, or is one that was left out
        if (args.length > 2) {
            int fields = 0, constructors = 0;
            for (var e : shapes(args[2]).entrySet()) {
                Shape mine = after.get(e.getKey());
                if (mine == null || !before.containsKey(e.getKey()) || (mine.access & (Opcodes.ACC_ENUM | Opcodes.ACC_ANNOTATION)) != 0) continue;
                for (var m : e.getValue().members.entrySet()) {
                    if ((m.getValue() & (Opcodes.ACC_PUBLIC | Opcodes.ACC_PROTECTED)) == 0 || (m.getValue() & Opcodes.ACC_SYNTHETIC) != 0 || m.getKey().startsWith("<clinit>") || inherited(after, e.getKey(), m.getKey())) continue;
                    if (m.getKey().startsWith("<init>")) constructors++;
                    else if (m.getKey().indexOf('(') < 0) fields++;
                    else if (!UNLISTED.contains(m.getKey())) wrong("missing " + e.getKey() + "." + m.getKey());
                }
            }
            System.out.printf("Venture's own classes: no method of that Android is missing; left out: %d fields, %d constructors%n", fields, constructors);
        }
        ClassLoader loader = CheckAndroid.class.getClassLoader();
        int linked = 0, called = 0, made = 0;
        for (String name : after.keySet()) {
            Class<?> c;
            try { c = Class.forName(name.replace('/', '.'), false, loader); for (Method m : c.getDeclaredMethods()) m.getReturnType(); }
            catch (Throwable t) { if (!before.containsKey(name)) wrong("load " + name + ": " + t); continue; }
            if (before.containsKey(name)) continue;
            linked++;
            try { Class.forName(name.replace('/', '.'), true, loader); } catch (Throwable t) { wrong("start " + name + ": " + t); continue; }
            Object it = null;
            if (name.startsWith("com/ghostvr/")) continue;
            if (!c.isInterface() && !Modifier.isAbstract(c.getModifiers()) && !c.isEnum() && fromNothing(c)) {
                try { Constructor<?> k = c.getDeclaredConstructor(com.ghostvr.android.Absent.class); k.setAccessible(true); it = k.newInstance((Object) null); made++; }
                catch (Throwable t) { Throwable w = t.getCause() == null ? t : t.getCause(); if (!platform(w)) wrong("make " + name + ": " + w); }
            }
            if (c.isEnum()) { if (c.getEnumConstants() == null) wrong("enum " + name); continue; }
            for (Method m : c.getDeclaredMethods()) {
                if (Modifier.isAbstract(m.getModifiers()) || it == null && !Modifier.isStatic(m.getModifiers())) continue;
                if (m.getName().equals("finalize")) continue;
                Object[] a = new Object[m.getParameterCount()];
                for (int i = 0; i < a.length; i++) if (m.getParameterTypes()[i].isPrimitive()) a[i] = Array.get(Array.newInstance(m.getParameterTypes()[i], 1), 0);
                try { m.setAccessible(true); m.invoke(it, a); called++; } catch (Throwable t) { Throwable w = t.getCause() == null ? t : t.getCause(); if (!platform(w)) wrong("call " + name + "." + m.getName() + ": " + w); }
            }
        }
        System.out.printf("ran: %d added classes linked, %d made, %d methods called, %d wrong%n", linked, made, called, wrong);
        System.exit(wrong == 0 ? 0 : 1);
    }
    /** FillAndroid's makeable(): its first ancestor that isn't an added class starts with no arguments. */
    static boolean fromNothing(Class<?> c) {
        for (c = c.getSuperclass(); ; c = c.getSuperclass()) {
            try { c.getDeclaredConstructor(com.ghostvr.android.Absent.class); continue; } catch (NoSuchMethodException itsOwn) { }
            for (Constructor<?> k : c.getDeclaredConstructors()) if (k.getParameterCount() == 0 && !Modifier.isPrivate(k.getModifiers())) return true;
            return false;
        }
    }
    /** Venture's own classes need its native side and Android's threads, which aren't here. */
    static boolean platform(Throwable t) { return String.valueOf(t.getMessage()).equals("Handler needs a Looper") || t instanceof UnsatisfiedLinkError || t instanceof NoClassDefFoundError && String.valueOf(t.getMessage()).contains("Could not initialize"); }
    static boolean inherited(Map<String, Shape> all, String name, String member) {
        Shape s = all.get(name);
        if (s == null) s = jdk(name);
        if (s == null) return false;
        if (s.members.containsKey(member)) return true;
        if (s.parent != null && inherited(all, s.parent, member)) return true;
        for (String i : s.interfaces) if (inherited(all, i, member)) return true;
        return false;
    }
}
