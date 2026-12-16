// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Fills the gaps in Venture's Android framework (venture-framework.jar), at build time.
//
//   java -cp <asm.jar>:<classes> FillAndroid IN.jar OUT.jar CLASSES-API.txt MEMBERS-API.txt [--absent DIR]
//
// Venture writes its own android.* classes, the ones its tested games use: 767 of Android 12L's 3,629 at 0.2.5.1.
// A game that touches any other one stops with NoClassDefFoundError, which a Quest never does (The Thrill of the
// Fight 2, Discord 12-16: android/hardware/camera2/CameraManager$AvailabilityCallback, on every start). Worse,
// HotSpot refuses a method that only mentions a missing class, so Venture's converter turns the whole method into
// that throw (tools/dex/rewriter/Hierarchy.java stubbed), whether or not the game would have reached the call.
//
// So every public class Android has and Venture lacks is added here, from Android's own API signature files (AOSP
// prebuilts/sdk <level>/public/api/android.txt): its real ancestry, constants, enums, constructors and methods.
// They do nothing, and answer what a device without that feature would: false, 0, null where Android says
// @Nullable, and an empty object, text or list where it says @NonNull. Where it says neither (most of its older
// API), lists, maps and arrays are empty, since code loops over them unchecked (UsbManager.getDeviceList), and the
// rest is null. A builder's setters return the builder.
// The first call of each is written to Venture's log ("Android call with no implementation: ..."), so a player's
// log names what a game wanted.
//
// Classes Venture does have keep its behaviour and gain the members Android 12L has and they lack, the version it
// tells games it is: methods answer the same way (and say so in the log), constructors start the object as Venture's
// own with no arguments does, constants have Android's values. Left out: static fields whose value Android's files
// don't give (android.system.OsConstants), since reading a wrong one says nothing in the log, and constructors of a
// class that can't start with no arguments. Those still fail as they did.
//
// Context.getSystemService gets the managers of the added classes (Absent.java has the list): Android always hands
// one over, so games use it without checking for null.
import java.io.*;
import java.nio.file.*;
import java.util.*;
import java.util.zip.*;
import org.objectweb.asm.*;

public final class FillAndroid implements Opcodes {
    static final String ABSENT = "com/ghostvr/android/Absent", MARKER = "(L" + ABSENT + ";)V";
    static final long EPOCH = 315532800000L;  // 1980-01-01, so the same input gives the same jar

    record Member(int access, String name, String desc, Object value, boolean nullable, boolean nonNull, boolean field,
                  boolean enumConstant, List<String> thrown) {}
    static final class Type {
        String name, parent;
        int access;
        List<String> interfaces = new ArrayList<>();
        List<Member> members = new ArrayList<>();
        boolean filled, innerInstance;  // innerInstance: a non-static nested class (its constructors take the outer object)
        boolean isInterface() { return (access & ACC_INTERFACE) != 0; }
        boolean isAbstract() { return (access & ACC_ABSTRACT) != 0; }
        Member find(String name, String desc) {
            for (Member m : members) if (m.name.equals(name) && m.desc.equals(desc)) return m;
            return null;
        }
    }

    final Map<String, Type> types = new TreeMap<>();       // Venture's classes, then the ones added
    final Map<String, Type> platform = new HashMap<>();    // the JDK's, read on demand
    final Map<String, Type> api = new LinkedHashMap<>();
    final List<String> notes = new ArrayList<>();
    final Set<String> opened = new TreeSet<>();            // Venture's, final there and not in Android (GLES20, under GLES30)
    int services;
    static final String CONTEXT = "android/content/Context";

    public static void main(String[] args) throws Exception {
        if (args.length < 4) { System.err.println("usage: FillAndroid IN.jar OUT.jar CLASSES-API.txt MEMBERS-API.txt [--absent DIR]"); System.exit(2); }
        new FillAndroid().run(Path.of(args[0]), Path.of(args[1]), Path.of(args[2]), Path.of(args[3]),
            args.length > 5 && args[4].equals("--absent") ? Path.of(args[5]) : null);
    }

    void run(Path in, Path out, Path classesApi, Path membersApi, Path absentDir) throws Exception {
        Map<String, byte[]> entries = new LinkedHashMap<>();
        try (ZipFile zip = new ZipFile(in.toFile())) {
            for (var e = zip.entries(); e.hasMoreElements(); ) {
                ZipEntry entry = e.nextElement();
                if (entry.isDirectory()) continue;
                byte[] bytes = zip.getInputStream(entry).readAllBytes();
                entries.put(entry.getName(), bytes);
                if (entry.getName().endsWith(".class") && !entry.getName().startsWith("META-INF/")) {
                    Type t = read(bytes);
                    types.put(t.name, t);
                }
            }
        }
        int before = types.size();
        // 1. the classes Venture lacks, from the newest API: AndroidX and Unity name Android 13-16 classes in code
        //    that checks the version first, and the converter throws the whole method away without them
        for (Type t : Api.parse(classesApi)) {
            if (types.containsKey(t.name) || jdk(t.name) != null) continue;
            t.filled = true;
            api.put(t.name, t);
        }
        types.putAll(api);
        Map<String, Type> android = new HashMap<>();
        for (Type t : Api.parse(classesApi)) android.put(t.name, t);
        for (Type t : api.values()) {
            Type p = types.get(t.parent), real = android.get(t.parent);
            if (p == null || p.filled || real == null || (p.access & ACC_FINAL) == 0 || (real.access & ACC_FINAL) != 0) continue;
            p.access &= ~ACC_FINAL;
            p.members.replaceAll(m -> m.name.equals("<init>") && real.find(m.name, m.desc) != null ? new Member(ACC_PUBLIC, m.name, m.desc, null, false, false, false, false, List.of()) : m);
            opened.add(p.name);
        }
        // what 12L had and newer Android dropped, on the added classes
        Map<String, Type> told = new LinkedHashMap<>();
        for (Type t : Api.parse(membersApi)) told.put(t.name, t);
        for (Type t : told.values()) {
            Type ours = api.get(t.name);
            if (ours != null && ours.isInterface() == t.isInterface() && (ours.access & (ACC_ENUM | ACC_ANNOTATION)) == 0)
                for (Member m : t.members) if (ours.find(m.name, m.desc) == null) ours.members.add(ours.isInterface() && (m.access & ACC_ABSTRACT) != 0
                    ? new Member(m.access & ~ACC_ABSTRACT, m.name, m.desc, m.value, m.nullable, m.nonNull, m.field, false, m.thrown) : m);
        }
        Map<String, byte[]> made = new TreeMap<>();
        for (Type t : api.values()) complete(t);
        for (Type t : api.values()) {
            String why = blocked(t);
            if (why != null) { notes.add("left out " + t.name + ": " + why); continue; }
            made.put(t.name + ".class", write(t));
        }
        // 2. members of Venture's own classes, from the API level it reports (Build.VERSION.SDK_INT = 32)
        // Each class's own first, then what Android's hierarchy would have given it, parents before what extends them.
        int members = 0, grown = 0, kept = 0;
        List<Type> venture = new ArrayList<>();
        for (Type t : told.values()) {
            Type ours = types.get(t.name);
            if (ours != null && !ours.filled && (ours.access & (ACC_ENUM | ACC_ANNOTATION)) == 0) venture.add(ours);
        }
        venture.sort(Comparator.comparingInt(this::depth).thenComparing(t -> t.name));
        Map<String, List<Member>> added = new HashMap<>();
        for (boolean inherited : new boolean[] {false, true}) for (Type ours : venture) {
            Type t = told.get(ours.name);
            List<Member> add = added.computeIfAbsent(ours.name, n -> new ArrayList<>());
            for (Member m : inherited ? withInherited(t, told) : t.members) {
                if (resolves(ours, m, new HashSet<>())) continue;
                if (addable(ours, m)) { add.add(m); ours.members.add(m); }
                else if (!inherited) { kept++; notes.add("still missing " + t.name + "." + m.name + m.desc); }
            }
        }
        for (Type ours : venture) {
            List<Member> add = added.get(ours.name);
            if (add.isEmpty() && !opened.contains(ours.name) && !ours.name.equals(CONTEXT)) continue;
            String file = ours.name + ".class";
            entries.put(file, grow(entries.get(file), ours, add));
            members += add.size();
            grown++;
        }
        for (var e : made.entrySet()) if (entries.putIfAbsent(e.getKey(), e.getValue()) != null) throw new IllegalStateException("twice: " + e.getKey());
        if (services != 2) throw new IllegalStateException("Context.getSystemService isn't as expected: " + services + " of 2 methods found");
        if (absentDir != null) {
            Path c = absentDir.resolve(ABSENT + ".class");
            entries.put(ABSENT + ".class", Files.readAllBytes(c));
        }
        try (ZipOutputStream zip = new ZipOutputStream(new BufferedOutputStream(Files.newOutputStream(out)))) {
            zip.setLevel(9);
            for (var e : entries.entrySet()) {
                ZipEntry entry = new ZipEntry(e.getKey());
                entry.setTime(EPOCH);
                zip.putNextEntry(entry);
                zip.write(e.getValue());
                zip.closeEntry();
            }
        }
        for (String n : notes) if (n.startsWith("left out")) System.out.println(n);
        System.out.printf("Android classes: Venture's %d, %d added; %d members added to %d of Venture's, %d left missing%n",
            before, made.size(), members, grown, kept);
        if (System.getProperty("notes") != null) Files.write(Path.of(System.getProperty("notes")), notes);
    }

    /** A class's members and those it inherits in Android's own hierarchy: Venture's class can extend something else. */
    static List<Member> withInherited(Type t, Map<String, Type> told) {
        List<Member> all = new ArrayList<>(t.members);
        Set<String> seen = new HashSet<>(Set.of(t.name));
        Deque<String> pending = new ArrayDeque<>(t.interfaces);
        pending.add(t.parent);
        while (!pending.isEmpty()) {
            Type p = told.get(pending.poll());
            if (p == null || !seen.add(p.name)) continue;
            for (Member m : p.members) if (!m.name.equals("<init>") && !(t.isInterface() && !p.isInterface()) && !((m.access & ACC_STATIC) != 0 && !m.field && p.isInterface())) all.add(m);
            pending.addAll(p.interfaces);
            pending.add(p.parent);
        }
        return all;
    }

    /** A missing member of a class Venture implements that can be added. */
    static boolean addable(Type owner, Member m) {
        if (m.field) return m.value != null || (m.access & ACC_STATIC) == 0 && !owner.isInterface();
        if (m.name.equals("<init>")) return !owner.isAbstract() && owner.find("<init>", "()V") != null;
        return true;
    }

    // --- what exists -----------------------------------------------------------------------------

    static Type read(byte[] bytes) {
        Type t = new Type();
        new ClassReader(bytes).accept(new ClassVisitor(ASM9) {
            @Override public void visit(int version, int access, String name, String sig, String parent, String[] interfaces) {
                t.name = name; t.access = access; t.parent = parent; t.interfaces.addAll(Arrays.asList(interfaces));
            }
            @Override public FieldVisitor visitField(int access, String name, String desc, String sig, Object value) {
                t.members.add(new Member(access, name, desc, value, false, false, true, false, List.of())); return null;
            }
            @Override public MethodVisitor visitMethod(int access, String name, String desc, String sig, String[] thrown) {
                t.members.add(new Member(access, name, desc, null, false, false, false, false, List.of())); return null;
            }
        }, ClassReader.SKIP_CODE | ClassReader.SKIP_DEBUG | ClassReader.SKIP_FRAMES);
        return t;
    }

    Type jdk(String name) {
        return platform.computeIfAbsent(name, n -> {
            try (InputStream in = ClassLoader.getPlatformClassLoader().getResourceAsStream(n + ".class")) {
                return in == null ? null : read(in.readAllBytes());
            } catch (IOException e) { throw new UncheckedIOException(e); }
        });
    }
    Type type(String name) { Type t = name == null ? null : types.get(name); return t != null ? t : name == null ? null : jdk(name); }

    boolean resolves(Type t, Member m, Set<String> seen) {
        if (t == null || !seen.add(t.name)) return false;
        for (Member o : t.members) if (o.field == m.field && o.name.equals(m.name) && o.desc.equals(m.desc)) return true;
        if (m.name.equals("<init>")) return false;
        if (resolves(type(t.parent), m, seen)) return true;
        for (String i : t.interfaces) if (resolves(type(i), m, seen)) return true;
        return false;
    }

    /** Abstract methods a concrete class inherits and Android's file leaves unsaid (it lists an override only when it
     * says something new): they get an answer too, or calling one is an AbstractMethodError. */
    void complete(Type t) {
        if (t.isAbstract() || t.isInterface() || (t.access & ACC_ENUM) != 0) return;
        Map<String, Member> open = new LinkedHashMap<>();
        Set<String> seen = new HashSet<>();
        Deque<String> pending = new ArrayDeque<>();
        for (Type c = t; c != null; c = type(c.parent)) { if (c != t) pending.add(c.name); pending.addAll(c.interfaces); }
        while (!pending.isEmpty()) {
            Type s = type(pending.poll());
            if (s == null || !seen.add(s.name)) continue;
            for (Member m : s.members) if (!m.field && (m.access & ACC_ABSTRACT) != 0) open.putIfAbsent(m.name + m.desc, m);
            pending.addAll(s.interfaces);
        }
        for (Member m : open.values()) {
            boolean done = false;
            for (Type c = t; c != null && !done; c = type(c.parent)) { Member o = c.find(m.name, m.desc); done = o != null && (o.access & ACC_ABSTRACT) == 0; }
            for (String s : seen) { if (done) break; Type i = type(s); if (i == null || !i.isInterface()) continue;
                Member o = i.find(m.name, m.desc); done = o != null && (o.access & (ACC_ABSTRACT | ACC_STATIC)) == 0; }
            if (!done) t.members.add(new Member(ACC_PUBLIC, m.name, m.desc, null, m.nullable, m.nonNull, false, false, List.of()));
        }
    }

    int depth(Type t) {
        int most = 0;
        if (t.parent != null && type(t.parent) != null) most = 1 + depth(type(t.parent));
        for (String i : t.interfaces) if (type(i) != null) most = Math.max(most, 1 + depth(type(i)));
        return most;
    }

    /** Why a class can't be added, or null: its ancestors have to be there and open to it. */
    String blocked(Type t) {
        if (!t.isInterface()) {
            Type p = type(t.parent);
            if (p == null) return "no " + t.parent;
            if ((p.access & ACC_FINAL) != 0) return t.parent + " is final in Venture";
            if (p.isInterface()) return t.parent + " is an interface in Venture";
            if (!p.filled && (t.access & ACC_ENUM) == 0 && superCtor(t, null) == null) return t.parent + " has no constructor to call";
            if (p.filled && blocked(p) != null) return blocked(p);
        }
        for (String i : t.interfaces) {
            Type it = type(i);
            if (it == null) return "no " + i;
            if (!it.isInterface()) return i + " is not an interface in Venture";
            if (it.filled && blocked(it) != null) return blocked(it);
        }
        return null;
    }

    // --- writing ---------------------------------------------------------------------------------

    static int slots(char c) { return c == 'J' || c == 'D' ? 2 : 1; }
    static String packageOf(String name) { int i = name.lastIndexOf('/'); return i < 0 ? "" : name.substring(0, i); }

    /** The superclass constructor a filled constructor calls: the same one when it has it, else the one with no
     * arguments, else its shortest. */
    Member superCtor(Type t, String desc) {
        Type p = type(t.parent);
        Member best = null;
        for (Member m : p.members) {
            if (m.field || !m.name.equals("<init>")) continue;
            if ((m.access & (ACC_PUBLIC | ACC_PROTECTED)) == 0 && ((m.access & ACC_PRIVATE) != 0 || !packageOf(p.name).equals(packageOf(t.name)))) continue;
            if (m.desc.equals(desc)) return m;
            if (best == null || org.objectweb.asm.Type.getArgumentTypes(m.desc).length < org.objectweb.asm.Type.getArgumentTypes(best.desc).length) best = m;
        }
        return best;
    }

    byte[] write(Type t) {
        ClassWriter w = new ClassWriter(ClassWriter.COMPUTE_MAXS);
        boolean isEnum = (t.access & ACC_ENUM) != 0;
        w.visit(V1_8, t.isInterface() ? t.access & ~ACC_STATIC : (t.access & ~ACC_STATIC) | ACC_SUPER, t.name, null, t.parent, t.interfaces.toArray(new String[0]));
        nested(w, t);
        List<Member> objects = new ArrayList<>();   // static fields Android promises are there
        for (Member m : t.members) {
            if (!m.field) continue;
            w.visitField(m.access | (m.enumConstant ? ACC_ENUM : 0), m.name, m.desc, null, m.value).visitEnd();
            if (!m.enumConstant && m.value == null && (m.access & ACC_STATIC) != 0 && m.nonNull) objects.add(m);
        }
        if (isEnum) { writeEnum(w, t); w.visitEnd(); return w.toByteArray(); }
        if (!t.isInterface()) {
            // made by another filled class: no arguments, says nothing
            MethodVisitor mv = w.visitMethod(ACC_PUBLIC | ACC_SYNTHETIC, "<init>", MARKER, null, null);
            mv.visitCode();
            mv.visitVarInsn(ALOAD, 0);
            if (type(t.parent).filled) { mv.visitInsn(ACONST_NULL); mv.visitMethodInsn(INVOKESPECIAL, t.parent, "<init>", MARKER, false); }
            else callSuper(mv, t, null);
            mv.visitInsn(RETURN);
            mv.visitMaxs(0, 0);
            mv.visitEnd();
        }
        for (Member m : t.members) if (!m.field) method(w, t, m);
        if (!objects.isEmpty()) {
            MethodVisitor mv = w.visitMethod(ACC_STATIC, "<clinit>", "()V", null, null);
            mv.visitCode();
            for (Member m : objects) {
                object(mv, m.desc);
                mv.visitFieldInsn(PUTSTATIC, t.name, m.name, m.desc);
            }
            mv.visitInsn(RETURN);
            mv.visitMaxs(0, 0);
            mv.visitEnd();
        }
        w.visitEnd();
        return w.toByteArray();
    }

    void nested(ClassVisitor w, Type t) {
        // InnerClasses: this class and what holds it, then what it holds (getSimpleName, getDeclaringClass)
        for (String n = t.name; n.lastIndexOf('$') > n.lastIndexOf('/'); n = n.substring(0, n.lastIndexOf('$'))) {
            Type it = types.get(n);
            if (it == null) break;
            w.visitInnerClass(n, n.substring(0, n.lastIndexOf('$')), n.substring(n.lastIndexOf('$') + 1), it.access & ~ACC_SUPER);
        }
        for (Type it : api.values())
            if (it.name.startsWith(t.name + "$") && it.name.indexOf('$', t.name.length() + 1) < 0)
                w.visitInnerClass(it.name, t.name, it.name.substring(t.name.length() + 1), it.access & ~ACC_SUPER);
    }

    void writeEnum(ClassWriter w, Type t) {
        String self = "L" + t.name + ";", array = "[" + self;
        w.visitField(ACC_PRIVATE | ACC_STATIC | ACC_FINAL | ACC_SYNTHETIC, "$VALUES", array, null, null).visitEnd();
        MethodVisitor mv = w.visitMethod(ACC_PRIVATE, "<init>", "(Ljava/lang/String;I)V", null, null);
        mv.visitCode(); mv.visitVarInsn(ALOAD, 0); mv.visitVarInsn(ALOAD, 1); mv.visitVarInsn(ILOAD, 2);
        mv.visitMethodInsn(INVOKESPECIAL, "java/lang/Enum", "<init>", "(Ljava/lang/String;I)V", false);
        mv.visitInsn(RETURN); mv.visitMaxs(0, 0); mv.visitEnd();
        List<Member> constants = t.members.stream().filter(Member::enumConstant).toList();
        mv = w.visitMethod(ACC_STATIC, "<clinit>", "()V", null, null);
        mv.visitCode();
        for (int i = 0; i < constants.size(); i++) {
            mv.visitTypeInsn(NEW, t.name); mv.visitInsn(DUP); mv.visitLdcInsn(constants.get(i).name); mv.visitLdcInsn(i);
            mv.visitMethodInsn(INVOKESPECIAL, t.name, "<init>", "(Ljava/lang/String;I)V", false);
            mv.visitFieldInsn(PUTSTATIC, t.name, constants.get(i).name, self);
        }
        mv.visitLdcInsn(constants.size()); mv.visitTypeInsn(ANEWARRAY, t.name);
        for (int i = 0; i < constants.size(); i++) {
            mv.visitInsn(DUP); mv.visitLdcInsn(i); mv.visitFieldInsn(GETSTATIC, t.name, constants.get(i).name, self); mv.visitInsn(AASTORE);
        }
        mv.visitFieldInsn(PUTSTATIC, t.name, "$VALUES", array);
        mv.visitInsn(RETURN); mv.visitMaxs(0, 0); mv.visitEnd();
        mv = w.visitMethod(ACC_PUBLIC | ACC_STATIC, "values", "()" + array, null, null);
        mv.visitCode(); mv.visitFieldInsn(GETSTATIC, t.name, "$VALUES", array);
        mv.visitMethodInsn(INVOKEVIRTUAL, array, "clone", "()Ljava/lang/Object;", false); mv.visitTypeInsn(CHECKCAST, array);
        mv.visitInsn(ARETURN); mv.visitMaxs(0, 0); mv.visitEnd();
        mv = w.visitMethod(ACC_PUBLIC | ACC_STATIC, "valueOf", "(Ljava/lang/String;)" + self, null, null);
        mv.visitCode(); mv.visitLdcInsn(org.objectweb.asm.Type.getObjectType(t.name)); mv.visitVarInsn(ALOAD, 0);
        mv.visitMethodInsn(INVOKESTATIC, "java/lang/Enum", "valueOf", "(Ljava/lang/Class;Ljava/lang/String;)Ljava/lang/Enum;", false);
        mv.visitTypeInsn(CHECKCAST, t.name); mv.visitInsn(ARETURN); mv.visitMaxs(0, 0); mv.visitEnd();
        for (Member m : t.members)
            if (!m.field && !m.name.equals("<init>") && !(m.name.equals("values") && m.desc.startsWith("()")) && !(m.name.equals("valueOf") && m.desc.startsWith("(Ljava/lang/String;)")))
                method(w, t, new Member(m.access & ~ACC_ABSTRACT, m.name, m.desc, null, m.nullable, m.nonNull, false, false, m.thrown));
    }

    void callSuper(MethodVisitor mv, Type t, String desc) {
        Member s = superCtor(t, desc);
        if (s.desc.equals(desc)) {
            int at = 1;
            for (var a : org.objectweb.asm.Type.getArgumentTypes(desc)) { mv.visitVarInsn(a.getOpcode(ILOAD), at); at += a.getSize(); }
        } else for (var a : org.objectweb.asm.Type.getArgumentTypes(s.desc)) zero(mv, a.getDescriptor());
        mv.visitMethodInsn(INVOKESPECIAL, t.parent, "<init>", s.desc, false);
    }

    static void zero(MethodVisitor mv, String desc) {
        switch (desc.charAt(0)) {
            case 'J' -> mv.visitInsn(LCONST_0);
            case 'F' -> mv.visitInsn(FCONST_0);
            case 'D' -> mv.visitInsn(DCONST_0);
            case 'L', '[' -> mv.visitInsn(ACONST_NULL);
            default -> mv.visitInsn(ICONST_0);
        }
    }

    static final Map<String, String> EMPTY = Map.ofEntries(
        Map.entry("java/util/List", "java/util/ArrayList"), Map.entry("java/util/Collection", "java/util/ArrayList"),
        Map.entry("java/lang/Iterable", "java/util/ArrayList"), Map.entry("java/util/ArrayList", "java/util/ArrayList"),
        Map.entry("java/util/Set", "java/util/HashSet"), Map.entry("java/util/Map", "java/util/HashMap"),
        Map.entry("java/util/HashMap", "java/util/HashMap"), Map.entry("java/util/HashSet", "java/util/HashSet"),
        Map.entry("android/os/Bundle", "android/os/Bundle"));

    /** What Android promises is there (@NonNull), as empty as it can be; null when it can't be made. */
    void object(MethodVisitor mv, String desc) {
        if (desc.startsWith("[")) {
            mv.visitInsn(ICONST_0);
            String of = desc.substring(1);
            if (of.length() == 1) mv.visitIntInsn(NEWARRAY, switch (of) { case "Z" -> T_BOOLEAN; case "B" -> T_BYTE; case "C" -> T_CHAR;
                case "S" -> T_SHORT; case "I" -> T_INT; case "J" -> T_LONG; case "F" -> T_FLOAT; default -> T_DOUBLE; });
            else mv.visitTypeInsn(ANEWARRAY, of.startsWith("[") ? of : of.substring(1, of.length() - 1));
            return;
        }
        if (desc.length() == 1) { zero(mv, desc); return; }
        String name = desc.substring(1, desc.length() - 1);
        if (name.equals("java/lang/String") || name.equals("java/lang/CharSequence")) { mv.visitLdcInsn(""); return; }
        String empty = EMPTY.get(name);
        if (empty != null) {
            mv.visitTypeInsn(NEW, empty); mv.visitInsn(DUP); mv.visitMethodInsn(INVOKESPECIAL, empty, "<init>", "()V", false); return;
        }
        Type t = types.get(name);
        if (t != null && t.filled && !t.isAbstract() && !t.isInterface() && blocked(t) == null && makeable(t)) {
            if ((t.access & ACC_ENUM) != 0) {
                for (Member m : t.members) if (m.enumConstant) { mv.visitFieldInsn(GETSTATIC, name, m.name, desc); return; }
            } else {
                mv.visitTypeInsn(NEW, name); mv.visitInsn(DUP); mv.visitInsn(ACONST_NULL);
                mv.visitMethodInsn(INVOKESPECIAL, name, "<init>", MARKER, false);
                return;
            }
        }
        if (t != null && !t.filled && !t.isAbstract() && !t.isInterface()) {   // one of Venture's, when anyone can make one (Intent, Rect)
            Member none = t.find("<init>", "()V");
            if (none != null && (none.access & ACC_PUBLIC) != 0 && (t.access & ACC_PUBLIC) != 0) {
                mv.visitTypeInsn(NEW, name); mv.visitInsn(DUP); mv.visitMethodInsn(INVOKESPECIAL, name, "<init>", "()V", false); return;
            }
        }
        mv.visitInsn(ACONST_NULL);
    }

    /** Whether an added class can be made from nothing: what it extends of Venture's or Java's has to start with no arguments. */
    boolean makeable(Type t) {
        if ((t.access & ACC_ENUM) != 0) return true;
        while (type(t.parent).filled) t = type(t.parent);
        return superCtor(t, null).desc.equals("()V");
    }

    void method(ClassVisitor w, Type t, Member m) {
        String[] thrown = m.thrown.isEmpty() ? null : m.thrown.toArray(new String[0]);
        if ((m.access & ACC_ABSTRACT) != 0) { w.visitMethod(m.access, m.name, m.desc, null, thrown).visitEnd(); return; }
        MethodVisitor mv = w.visitMethod(m.access & ~(ACC_SYNCHRONIZED | ACC_NATIVE), m.name, m.desc, null, thrown);
        mv.visitCode();
        boolean ctor = m.name.equals("<init>");
        if (ctor) {
            mv.visitVarInsn(ALOAD, 0);
            Type p = type(t.parent);
            Member same = superCtor(t, m.desc);
            if (p.filled && (same == null || !same.desc.equals(m.desc))) { mv.visitInsn(ACONST_NULL); mv.visitMethodInsn(INVOKESPECIAL, t.parent, "<init>", MARKER, false); }
            else callSuper(mv, t, m.desc);
        }
        // a game's own subclass calling up (super.onCameraAvailable) says nothing; everything else is named once
        mv.visitLdcInsn(t.name.replace('/', '.') + (ctor ? "()" : "." + m.name));
        mv.visitMethodInsn(INVOKESTATIC, ABSENT, "call", "(Ljava/lang/String;)V", false);
        answer(mv, t, m);
        mv.visitMaxs(0, 0);
        mv.visitEnd();
    }

    /** One of Venture's classes with members added after its own; its own code is copied as it is. */
    byte[] grow(byte[] bytes, Type ours, List<Member> add) {
        ClassReader reader = new ClassReader(bytes);
        ClassWriter w = new ClassWriter(reader, 0);
        reader.accept(new ClassVisitor(ASM9, w) {
            @Override public void visit(int version, int access, String name, String sig, String parent, String[] interfaces) {
                super.visit(version, opened.contains(name) ? access & ~ACC_FINAL : access, name, sig, parent, interfaces);
            }
            @Override public MethodVisitor visitMethod(int access, String name, String desc, String sig, String[] thrown) {
                Member m = name.equals("<init>") && opened.contains(ours.name) ? ours.find(name, desc) : null;
                MethodVisitor out = super.visitMethod(m != null ? m.access : access, name, desc, sig, thrown);
                if (!ours.name.equals(CONTEXT)) return out;
                // what Venture answers goes through Absent, which fills in the managers Venture has none of
                String by = (name + desc).equals("getSystemService(Ljava/lang/String;)Ljava/lang/Object;") ? "(Ljava/lang/Object;Ljava/lang/String;)Ljava/lang/Object;"
                    : (name + desc).equals("getSystemServiceName(Ljava/lang/Class;)Ljava/lang/String;") ? "(Ljava/lang/String;Ljava/lang/Class;)Ljava/lang/String;" : null;
                if (by == null) return out;
                services++;
                return new MethodVisitor(ASM9, out) {
                    @Override public void visitInsn(int op) {
                        if (op == ARETURN) { super.visitVarInsn(ALOAD, 1); super.visitMethodInsn(INVOKESTATIC, ABSENT, "service", by, false); }
                        super.visitInsn(op);
                    }
                    @Override public void visitMaxs(int stack, int locals) { super.visitMaxs(stack + 1, locals); }
                };
            }
            @Override public void visitEnd() {
                ClassVisitor out = this.cv;
                for (Member m : add) {
                    int access = m.access & ~(ACC_ABSTRACT | ACC_FINAL);   // an override in a class of Venture's stays allowed
                    if (m.field) { out.visitField(ours.isInterface() ? ACC_PUBLIC | ACC_STATIC | ACC_FINAL : m.value != null ? m.access : access, m.name, m.desc, null, m.value).visitEnd(); continue; }
                    plain(out, ours, new Member(access, m.name, m.desc, null, m.nullable, m.nonNull, false, false, m.thrown));
                }
                super.visitEnd();
            }
        }, 0);
        return w.toByteArray();
    }

    /** method() for a writer that doesn't compute sizes; a constructor starts as Venture's own with no arguments. */
    void plain(ClassVisitor w, Type t, Member m) {
        MethodVisitor mv = w.visitMethod(m.access & ~(ACC_SYNCHRONIZED | ACC_NATIVE), m.name, m.desc, null, m.thrown.isEmpty() ? null : m.thrown.toArray(new String[0]));
        mv.visitCode();
        boolean ctor = m.name.equals("<init>");
        if (ctor) { mv.visitVarInsn(ALOAD, 0); mv.visitMethodInsn(INVOKESPECIAL, t.name, "<init>", "()V", false); }
        mv.visitLdcInsn(t.name.replace('/', '.') + (ctor ? "()" : "." + m.name));
        mv.visitMethodInsn(INVOKESTATIC, ABSENT, "call", "(Ljava/lang/String;)V", false);
        answer(mv, t, m);
        int locals = (m.access & ACC_STATIC) != 0 ? 0 : 1;
        for (var a : org.objectweb.asm.Type.getArgumentTypes(m.desc)) locals += a.getSize();
        mv.visitMaxs(3, locals);   // object(): new, dup, null
        mv.visitEnd();
    }

    /** What a method with no implementation returns. */
    /** A method that hands out something new, which Android's older API doesn't mark @NonNull: DisplayManager's
     * createVirtualDisplay (Visual Pinball's VR menu) and the display that comes with it. */
    static boolean makes(Type t, Member m) {
        return m.name.matches("(create|obtain|new|build)([A-Z].*)?") || (t.name + "." + m.name).equals("android/hardware/display/VirtualDisplay.getDisplay");
    }

    void answer(MethodVisitor mv, Type t, Member m) {
        String ret = m.desc.substring(m.desc.indexOf(')') + 1);
        if (ret.equals("V")) { mv.visitInsn(RETURN); return; }
        boolean many = ret.startsWith("[") || ret.startsWith("L") && EMPTY.containsKey(ret.substring(1, ret.length() - 1)) && !ret.contains("Bundle");
        if ((m.access & ACC_STATIC) == 0 && ret.equals("L" + t.name + ";") && !m.nullable) mv.visitVarInsn(ALOAD, 0);
        else if (m.nonNull || !m.nullable && (many || makes(t, m))) object(mv, ret);
        else zero(mv, ret);
        mv.visitInsn(org.objectweb.asm.Type.getType(ret).getOpcode(IRETURN));
    }

    // --- Android's API signature files -----------------------------------------------------------

    /** metalava's signature format 2.0: `package a.b {`, a class line, then ctor/method/field/enum_constant lines. */
    static final class Api {
        static final Set<String> MODIFIERS = Set.of("public", "protected", "private", "static", "final", "abstract", "default",
            "synchronized", "native", "transient", "volatile", "strictfp", "sealed", "non-sealed");

        static List<Type> parse(Path file) throws IOException {
            List<Type> all = new ArrayList<>();
            String pkg = null;
            Type t = null;
            Map<String, String> classVars = Map.of();
            Map<String, Map<String, String>> varsOf = new HashMap<>();
            for (String raw : Files.readAllLines(file)) {
                String line = raw.strip();
                if (line.isEmpty() || line.startsWith("//")) continue;
                if (line.startsWith("package ")) {   // may carry annotations before its name
                    List<String> words = split(line.substring(8, line.lastIndexOf('{')).strip(), ' ');
                    pkg = words.get(words.size() - 1); t = null; continue;
                }
                if (line.equals("}")) { t = null; continue; }
                if (t == null) {
                    t = new Type();
                    Map<String, String> vars = new HashMap<>();
                    classVars = header(t, pkg, line.substring(0, line.lastIndexOf('{')).strip(), vars, varsOf);
                    varsOf.put(t.name, classVars);
                    if (wanted(t.name)) all.add(t);
                    continue;
                }
                Member m = member(t, line.substring(0, line.lastIndexOf(';')), line, classVars);
                if (m != null && t.find(m.name, m.desc) == null) t.members.add(m);
            }
            return all;
        }
        static boolean wanted(String name) { return !name.startsWith("java/"); }

        /** Split at a character outside <>, (), {} and quotes. */
        static List<String> split(String s, char at) {
            List<String> out = new ArrayList<>();
            int depth = 0, from = 0;
            boolean quoted = false;
            for (int i = 0; i < s.length(); i++) {
                char c = s.charAt(i);
                if (quoted) { if (c == '\\') i++; else if (c == '"') quoted = false; continue; }
                if (c == '"') quoted = true;
                else if (c == '<' || c == '(' || c == '{') depth++;
                else if (c == '>' || c == ')' || c == '}') depth--;
                else if (c == at && depth == 0) { if (i > from) out.add(s.substring(from, i).strip()); from = i + 1; }
            }
            if (from < s.length()) out.add(s.substring(from).strip());
            out.removeIf(String::isEmpty);
            return out;
        }

        static int flag(String word) {
            return switch (word) { case "public" -> ACC_PUBLIC; case "protected" -> ACC_PROTECTED; case "static" -> ACC_STATIC; case "final" -> ACC_FINAL;
                case "abstract" -> ACC_ABSTRACT; case "volatile" -> ACC_VOLATILE; case "transient" -> ACC_TRANSIENT; default -> 0; };
        }

        static Map<String, String> header(Type t, String pkg, String line, Map<String, String> vars, Map<String, Map<String, String>> varsOf) {
            List<String> words = split(line, ' ');
            int i = 0;
            while (words.get(i).startsWith("@") && !words.get(i).equals("@interface")) i++;
            int access = 0;
            for (; MODIFIERS.contains(words.get(i)); i++) access |= flag(words.get(i));
            String kind = words.get(i++), name = words.get(i++);
            int generic = name.indexOf('<');
            String simple = generic < 0 ? name : name.substring(0, generic);
            t.name = pkg.replace('.', '/') + "/" + simple.replace('.', '$');
            // a nested class that isn't static sees its outer class's type variables
            int outer = t.name.lastIndexOf('$');
            if (outer > 0 && varsOf.containsKey(t.name.substring(0, outer))) vars.putAll(varsOf.get(t.name.substring(0, outer)));
            if (generic >= 0) variables(name.substring(generic), vars);
            boolean nested = outer > t.name.lastIndexOf('/');
            t.parent = "java/lang/Object";
            switch (kind) {
                case "interface" -> access |= ACC_INTERFACE | ACC_ABSTRACT;
                case "@interface" -> { access |= ACC_INTERFACE | ACC_ABSTRACT | ACC_ANNOTATION; t.interfaces.add("java/lang/annotation/Annotation"); }
                case "enum" -> { access |= ACC_ENUM | ACC_FINAL; t.parent = "java/lang/Enum"; }
                case "class" -> { if (nested && (access & ACC_STATIC) == 0) t.innerInstance = true; }
                default -> throw new IllegalStateException("kind " + kind + " in " + line);
            }
            if (nested && !kind.equals("class")) access |= ACC_STATIC;
            t.access = access;
            boolean extending = false;
            for (; i < words.size(); i++) {
                String w = words.get(i);
                if (w.equals("extends")) { extending = true; continue; }
                if (w.equals("implements")) { extending = false; continue; }
                if (w.startsWith("@")) continue;
                String of = internal(w, vars);
                if (extending && !t.isInterface()) t.parent = of; else t.interfaces.add(of);
            }
            return vars;
        }

        /** "<T extends A & B, U>" into the variables' erasures. */
        static void variables(String text, Map<String, String> vars) {
            List<String> list = split(text.substring(1, text.lastIndexOf('>')), ',');
            for (String one : list) vars.put(split(one, ' ').get(0), "java/lang/Object");
            for (String one : list) {
                List<String> words = split(one, ' ');
                int at = words.indexOf("extends");
                if (at >= 0) vars.put(words.get(0), internal(words.get(at + 1), vars));
            }
        }

        /** The internal name of a class as the file writes it (no java.lang., nested classes with dots). */
        static String internal(String type, Map<String, String> vars) {
            int generic = type.indexOf('<');
            StringBuilder plain = new StringBuilder();
            if (generic < 0) plain.append(type);
            else { int depth = 0; for (char c : type.toCharArray()) { if (c == '<') depth++; else if (c == '>') depth--; else if (depth == 0) plain.append(c); } }
            String name = plain.toString();
            if (vars.containsKey(name)) return vars.get(name);
            String[] parts = name.split("\\.");
            StringBuilder out = new StringBuilder();
            boolean inClass = false;
            for (int i = 0; i < parts.length; i++) {
                if (i > 0) out.append(inClass ? '$' : '/');
                out.append(parts[i]);
                if (Character.isUpperCase(parts[i].charAt(0))) inClass = true;
            }
            return Character.isUpperCase(name.charAt(0)) ? "java/lang/" + out : out.toString();
        }

        static String descriptor(String type, Map<String, String> vars) {
            int dims = 0;
            if (type.endsWith("...")) { dims++; type = type.substring(0, type.length() - 3); }
            while (type.endsWith("[]")) { dims++; type = type.substring(0, type.length() - 2); }
            String base = switch (type) { case "void" -> "V"; case "boolean" -> "Z"; case "byte" -> "B"; case "char" -> "C"; case "short" -> "S";
                case "int" -> "I"; case "long" -> "J"; case "float" -> "F"; case "double" -> "D"; default -> { String n = internal(type, vars); yield n.startsWith("[") ? n : "L" + n + ";"; } };
            return "[".repeat(dims) + base;
        }

        static Member member(Type t, String text, String line, Map<String, String> classVars) {
            String value = null;
            int kindEnd = text.indexOf(' ');
            String kind = text.substring(0, kindEnd);
            String rest = text.substring(kindEnd + 1);
            boolean field = kind.equals("field") || kind.equals("enum_constant");
            if (field) {
                int eq = rest.indexOf(" = ");
                if (eq >= 0) {   // the value may hold a ';' or a '"'
                    value = line.substring(line.indexOf(" = ") + 3);
                    int comment = value.lastIndexOf("; //");
                    value = comment >= 0 ? value.substring(0, comment) : value.substring(0, value.lastIndexOf(';'));
                    rest = rest.substring(0, eq);
                }
            }
            List<String> words = new ArrayList<>(split(rest, ' '));
            boolean nullable = false, nonNull = false, isDefault = false;
            int access = 0;
            Map<String, String> vars = new HashMap<>(classVars);
            List<String> left = new ArrayList<>();
            for (String w : words) {
                if (w.startsWith("@")) { nullable |= w.equals("@Nullable"); nonNull |= w.equals("@NonNull"); }
                else if (left.isEmpty() && MODIFIERS.contains(w)) { access |= flag(w); isDefault |= w.equals("default"); }
                else if (left.isEmpty() && w.startsWith("<")) variables(w, vars);
                else left.add(w);
            }
            if (field) {
                String desc = descriptor(left.get(0), vars);
                if (t.isInterface()) access |= ACC_PUBLIC | ACC_STATIC | ACC_FINAL;
                return new Member(access, left.get(1), desc, value == null ? null : constant(desc, value), nullable, nonNull, true, kind.equals("enum_constant"), List.of());
            }
            boolean ctor = kind.equals("ctor");
            int at = ctor ? 0 : 1;
            String call = left.get(at);
            int open = call.indexOf('(');
            StringBuilder desc = new StringBuilder("(");
            if (ctor && t.innerInstance) desc.append('L').append(t.name, 0, t.name.lastIndexOf('$')).append(';');
            for (String p : split(call.substring(open + 1, call.lastIndexOf(')')), ',')) {
                String type = null;
                for (String w : split(p, ' ')) if (!w.startsWith("@") && !MODIFIERS.contains(w)) { type = w; break; }
                desc.append(descriptor(type, vars));
            }
            desc.append(')').append(ctor ? "V" : descriptor(left.get(0), vars));
            List<String> thrown = new ArrayList<>();
            for (int i = at + 1; i < left.size(); i++) {
                if (left.get(i).equals("default")) break;   // an annotation member's default
                if (left.get(i).equals("throws")) continue;
                thrown.add(internal(left.get(i).replace(",", ""), vars));
            }
            if (t.isInterface() && !isDefault && (access & ACC_STATIC) == 0) access |= ACC_ABSTRACT;
            return new Member(access, ctor ? "<init>" : call.substring(0, open), desc.toString(), null, nullable, nonNull, false, false, thrown);
        }

        static Object constant(String desc, String v) {
            v = v.strip();
            try {
                return switch (desc) {
                    case "Z" -> v.equals("true") ? 1 : 0;
                    case "I", "S", "B", "C" -> v.startsWith("'") ? (int) unquote(v).charAt(0) : (int) (long) Long.decode(v.replaceAll("^\\((byte|short|char)\\)\\s*", ""));
                    case "J" -> Long.decode(v.replaceAll("[lL]$", ""));
                    case "F" -> (float) real(v);
                    case "D" -> real(v);
                    case "Ljava/lang/String;" -> unquote(v);
                    default -> null;
                };
            } catch (NumberFormatException e) { throw new IllegalStateException("constant " + desc + " " + v, e); }
        }
        static double real(String v) {
            v = v.replaceAll("[fF]$", "");
            if (!v.contains("/")) return Double.parseDouble(v);
            if (v.startsWith("-") || v.contains("(-")) return Double.NEGATIVE_INFINITY;
            return v.matches("\\(?0\\.0f? ?/ ?0\\.0f?\\)?") ? Double.NaN : Double.POSITIVE_INFINITY;
        }
        static String unquote(String v) {
            StringBuilder out = new StringBuilder();
            for (int i = 1; i < v.length() - 1; i++) {
                char c = v.charAt(i);
                if (c != '\\') { out.append(c); continue; }
                c = v.charAt(++i);
                if (c == 'u') { out.append((char) Integer.parseInt(v.substring(i + 1, i + 5), 16)); i += 4; }
                else out.append(switch (c) { case 'n' -> '\n'; case 't' -> '\t'; case 'r' -> '\r'; case 'b' -> '\b'; case 'f' -> '\f'; case '0' -> '\0'; default -> c; });
            }
            return out.toString();
        }
    }
}
