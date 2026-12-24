/* TGOVR: puts the agent into any PS4 PS VR game as it starts and stays resident as its
 * controller, so the game runs on PS VR2.
 *
 * 1. Builds, on the first run, the PS VR2 libraries and the GCN reprojection shader from this
 *    console's own firmware (prepare.c).
 * 2. Waits for the game, then maps the agent (agent/build/agent.elf, embedded) into it with
 *    ptrace, applies its R_X86_64_RELATIVE relocations and resolves its imports by NID in the
 *    game's own modules.
 * 3. Reads the eboot's import relocations from the kernel's dynlib object (dynsec +0x28 symtab,
 *    +0x38 strtab, +0x48 jmprel) and points the GOT slot of every hooked NID at the agent,
 *    saving the old value in the hook's orig.
 * 4. Detaches, then relays the agent's log to klog and /data/tgovr/agent.log, serves the
 *    agent's requests, and re-points GOT slots that a module load re-bound.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <elf.h>
#include <stdarg.h>
#include <stddef.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/uio.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <dirent.h>
#include <strings.h>
#include <time.h>
#include <math.h>
#include <machine/reg.h>
#include <errno.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#include <poll.h>
#include <pthread.h>

#include <ps5/kernel.h>

#include "pt.h"
#include "../../core/engine_scan.h"
#include "../../core/engine_rate.h"
#include "../../core/unity_learn.h"
#include "../../core/unity_calls.h"
#include "../../core/dmem_learn.h"
#include "../../core/rumble.h"

#define OUT_DIR "/data/tgovr"
#include "prepare.h"
#include "eboot_keep.h"
#include "kernel_end.h"
#include "crash_look.h"
#include "tile_ends.h"

static const struct fw_profile *g_fw; /* this console's firmware profile (core/fw/firmware.h) */
static struct gcn_file g_gcn;
static unsigned g_gcn_code[GCN_MAX_DWORDS];
#define PAGE 0x4000
#define LOG_SIZE (256 * 1024)
#define AGENT_MAGIC 0x313052564F475400ull /* "\0TGOVR01" */
#define EBOOT_BASE 0x400000

extern const uint8_t agent_elf[];
extern const uint8_t agent_elf_end[];
__asm__(".section .rodata\n.global agent_elf\n.global agent_elf_end\n.balign 16\n"
        "agent_elf:\n.incbin \"../agent/build/agent.elf\"\nagent_elf_end:\n.previous\n");

/* Layouts as in agent/agent.h, with game pointers as u64. */
struct a_import {
  uint64_t module, nid, slot;
};
struct a_hook {
  uint64_t nid, hook, orig, slot;
};
struct a_header {
  uint64_t magic;
  uint64_t imports;
  uint32_t nimports, pad0;
  uint64_t hooks;
  uint32_t nhooks, pad1;
  uint64_t shared;
  uint64_t boot;
  uint64_t vr_state; /* AGENT_MAGIC (2) and later */
  uint32_t vr_persist, pad2;
  uint64_t unbound_stub;
  uint64_t gcn; /* struct agent_gcn: the GCN reprojection shader goes here */
  uint32_t ipd_um; /* the eye distance kept from an earlier session (title dir/ipd) */
  uint32_t profile;
  char title_id[16];
  uint32_t firmware;
  uint32_t ue4_pct;         /* the agent keeps a UE4 game's r.ScreenPercentage at least here */
  uint64_t ue4_value[4];    /* the statics holding the address of its value (engine_patch) */
  uint32_t unused, render_pct; /* (the resolution view's switch: now g_perf_in), the render scale set (%) */
  uint32_t hands;           /* hand tracking on (OUT_DIR/hands, the app's setting) */
  uint32_t mods;            /* this title's mod files are mounted at /tgovr_mods (mount_mods) */
  uint32_t rumble;          /* the Sense rumble strength chosen: 1 + percent (core/rumble.h), 0 = full */
  uint32_t sisr;            /* the game's launch read in the kernel log: 1 its SISR start, 2 none said, 0 unread */
  uint64_t sisr_base;       /* the kernel's `SISR DMEM starts from` offset (kernel_sisr_say) */
  uint32_t hand_work;       /* libSceVrHand's work memory for this firmware (core/fw hand_work), 0 = 60 MB */
};
_Static_assert(offsetof(struct a_header, ue4_value) == 120, "agent header");
_Static_assert(offsetof(struct a_header, unused) == 152, "agent header");
_Static_assert(offsetof(struct a_header, hands) == 160, "agent header");
_Static_assert(offsetof(struct a_header, rumble) == 168, "agent header");
_Static_assert(offsetof(struct a_header, hand_work) == 184, "agent header");
_Static_assert(offsetof(struct a_header, mods) == 164, "agent header");
_Static_assert(offsetof(struct a_header, sisr_base) == 176, "agent header");
struct a_shared_head {
  uint64_t log_wpos;
  uint32_t log_lock, boot_done, cmd, cmd_seq;
  uint64_t cmd_arg[4];
  uint32_t cmd_ack, repatch;
};

static uint64_t g_base;    /* agent base in the game */
static uint8_t *g_mirror;  /* local copy of the agent image */
static size_t g_size;
static FILE *g_logf;
static uint64_t g_hdroff;

#define G2M(a) (g_mirror + ((uint64_t)(a) - g_base))

/* agent.log's lines start with the console's time (UTC, to the millisecond): a run's events can be
 * timed, and set beside the kernel's crash report, whose coredump is named by its time. Squadrons'
 * log (report 33) couldn't say how long the game was silent before it crashed. */
static int g_log_bol = 1;
static pthread_mutex_t g_log_mu = PTHREAD_MUTEX_INITIALIZER; /* the watchdog says from its own thread */
static void log_write(const char *p, size_t n) {
  if (!g_logf)
    return;
  pthread_mutex_lock(&g_log_mu);
  while (n) {
    if (g_log_bol) {
      struct timespec ts;
      struct tm tm;
      clock_gettime(CLOCK_REALTIME, &ts);
      gmtime_r(&ts.tv_sec, &tm);
      fprintf(g_logf, "%02d:%02d:%02d.%03ld ", tm.tm_hour, tm.tm_min, tm.tm_sec, ts.tv_nsec / 1000000);
    }
    const char *nl = memchr(p, '\n', n);
    size_t k = nl ? (size_t)(nl - p) + 1 : n;
    fwrite(p, 1, k, g_logf);
    g_log_bol = nl != NULL;
    p += k, n -= k;
  }
  fflush(g_logf);
  fsync(fileno(g_logf)); /* a console that goes down keeps the log up to here */
  pthread_mutex_unlock(&g_log_mu);
}

void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void say(const char *fmt, ...) {
  char buf[512];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  printf("tgovr: %s\n", buf);
  char line[520];
  int n = snprintf(line, sizeof line, "tgovr: %s\n", buf);
  log_write(line, n < (int)sizeof line ? (size_t)n : sizeof line - 1);
}

/* A PS5 notification, so a problem shows on screen and not only in agent.log. */
typedef struct {
  char unused[45];
  char message[3075];
} notify_request_t;
int sceKernelSendNotificationRequest(int device, notify_request_t *req, size_t size, int blocking);

static void notify(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void notify(const char *fmt, ...) {
  static notify_request_t req;
  memset(&req, 0, sizeof req);
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(req.message, sizeof req.message, fmt, ap);
  va_end(ap);
  say("notify: %s", req.message);
  sceKernelSendNotificationRequest(0, &req, sizeof req, 0);
}

/* The agent loads the PS5 libraries from inside the game's sandbox (/tgovr/... there):
 * the game can't see /data, and giving it the real root let its level loader fail /app0 reads.
 * The sandbox's filesystem holds only about 1.5 MB, so the agent stages one library at a time
 * and deletes it after loading. */
static const char *const g_libs[] = {"libSceAgcDriver.sprx", "libSceAgc.sprx", "libSceHmd2.sprx",
                                     "libSceVrTracker2.sprx", "libSceVrHand.sprx"};
/* The game's sandbox is /mnt/sandbox/<TITLEID>_NNN, usually _000; the newest one is the
 * running game's. */
static char g_sandbox_libs[96];
static char g_title[16];      /* the running game's title id */
static char g_title_dir[64];  /* OUT_DIR/titles/<TITLEID> */

static void find_sandbox(void) {
  size_t tl = strlen(g_title);
  snprintf(g_sandbox_libs, sizeof g_sandbox_libs, "/mnt/sandbox/%s_000/tgovr", g_title);
  DIR *d = opendir("/mnt/sandbox");
  struct dirent *e;
  time_t best = 0;
  if (!d)
    return;
  while ((e = readdir(d)) != NULL) {
    char path[96];
    struct stat st;
    if (strncmp(e->d_name, g_title, tl) != 0 || e->d_name[tl] != '_' || strlen(e->d_name) != tl + 4)
      continue;
    snprintf(path, sizeof path, "/mnt/sandbox/%s", e->d_name);
    if (stat(path, &st) == 0 && st.st_mtime >= best) {
      best = st.st_mtime;
      snprintf(g_sandbox_libs, sizeof g_sandbox_libs, "%s/tgovr", path);
    }
  }
  closedir(d);
}
#define SANDBOX_LIBS g_sandbox_libs

/* The libraries reach the game through a read-only nullfs mount of OUT_DIR/libs at /tgovr in its
 * sandbox. Copying them into the sandbox (as AstroBotVR2 did) writes into the /mnt tmpfs that every
 * sandbox shares, which often has about 1 MB free: with the libraries loaded from there and deleted
 * after, the kernel panicked in tmpfs ("recursing on non recursive lockmgr tmpfs", 10-19). */
static int g_libs_mounted;

static int mount_libs(void) {
  if (g_libs_mounted)
    return 0;
  if (mkdir(SANDBOX_LIBS, 0755) != 0 && errno != EEXIST) {
    say("libs: mkdir %s: errno %d", SANDBOX_LIBS, errno);
    return -1;
  }
  const char *target = OUT_DIR "/libs";
  struct iovec iov[] = {
      {(void *)"fstype", 7},  {(void *)"nullfs", 7},
      {(void *)"fspath", 7},  {(void *)SANDBOX_LIBS, strlen(SANDBOX_LIBS) + 1},
      {(void *)"target", 7},  {(void *)target, strlen(target) + 1},
  };
  if (nmount(iov, 6, MNT_RDONLY) != 0) {
    say("libs: nullfs mount of %s on %s failed: errno %d", target, SANDBOX_LIBS, errno);
    return -1;
  }
  g_libs_mounted = 1;
  say("libs: %s mounted read-only on %s", target, SANDBOX_LIBS);
  return 0;
}

/* force: the game is gone (nothing maps the libraries any more) */
static void unmount_libs(int force) {
  if (!g_libs_mounted)
    return;
  if (unmount(SANDBOX_LIBS, force ? MNT_FORCE : 0) == 0) {
    g_libs_mounted = 0;
    rmdir(SANDBOX_LIBS);
    say("libs: unmounted from %s", SANDBOX_LIBS);
  } else {
    say("libs: unmount %s%s: errno %d (kept)", SANDBOX_LIBS, force ? " (forced)" : "", errno);
  }
}

/* A title's own mod files: OUT_DIR/mods/<TITLEID>/ holds files laid out as the game's own (data/...),
 * mounted read-only at /tgovr_mods in its sandbox for the whole run (the libraries' mount goes once
 * they are loaded). The agent opens a copy there in place of the game's file (agent/mods.c: file
 * opens and AvPlayer's sources). OUT_DIR/mods/<TITLEID>.off keeps the game's own files. */
static char g_mods_path[104];
static int g_mods_mounted;

static void mount_mods(void) {
  char src[96], off[100];
  struct stat st;
  g_mods_mounted = 0;
  snprintf(src, sizeof src, OUT_DIR "/mods/%s", g_title);
  snprintf(off, sizeof off, OUT_DIR "/mods/%s.off", g_title);
  if (stat(src, &st) != 0 || !S_ISDIR(st.st_mode))
    return;
  if (stat(off, &st) == 0) {
    say("mods: %s.off: the game's own files", g_title);
    return;
  }
  size_t n = strlen(SANDBOX_LIBS);
  if (n < 6 || n + 6 > sizeof g_mods_path)
    return;
  snprintf(g_mods_path, sizeof g_mods_path, "%.*s/tgovr_mods", (int)(n - 6), SANDBOX_LIBS);
  if (mkdir(g_mods_path, 0755) != 0 && errno != EEXIST) {
    say("mods: mkdir %s: errno %d", g_mods_path, errno);
    return;
  }
  struct iovec iov[] = {
      {(void *)"fstype", 7}, {(void *)"nullfs", 7},
      {(void *)"fspath", 7}, {(void *)g_mods_path, strlen(g_mods_path) + 1},
      {(void *)"target", 7}, {(void *)src, strlen(src) + 1},
  };
  if (nmount(iov, 6, MNT_RDONLY) != 0) {
    say("mods: nullfs mount of %s on %s failed: errno %d", src, g_mods_path, errno);
    rmdir(g_mods_path);
    return;
  }
  g_mods_mounted = 1;
  say("mods: %s mounted read-only on %s", src, g_mods_path);
}

static void unmount_mods(void) {
  if (!g_mods_mounted)
    return;
  if (unmount(g_mods_path, MNT_FORCE) == 0) {
    g_mods_mounted = 0;
    rmdir(g_mods_path);
    say("mods: unmounted from %s", g_mods_path);
  } else {
    say("mods: unmount %s: errno %d (kept)", g_mods_path, errno);
  }
}

/* the agent's CMD_STAGE: the library is there already through the mount (delete: nothing to do) */
static void stage_lib(uint64_t i, uint64_t del) {
  if (i >= sizeof g_libs / sizeof g_libs[0] || del)
    return;
  if (mount_libs() != 0)
    return;
  char path[160];
  struct stat st;
  snprintf(path, sizeof path, "%s/%s", SANDBOX_LIBS, g_libs[i]);
  if (stat(path, &st) == 0)
    say("stage: %s (%ld bytes, through the mount)", path, (long)st.st_size);
  else
    say("stage: %s not visible: errno %d", path, errno);
}

/* ---- hand tracking (libSceVrHand in the game) ---- */
/* CMD_MODEL: libSceVrHand's model id cmd_arg[0] (1 = handCenter_00, 2/6 = handPose_00/_02) read
 * from the system's own copy into the game's buffer (cmd_arg[1], cmd_arg[2] bytes); the game's
 * sandbox has no /system/priv. Answer in cmd_arg[3]: bytes, -1 = not read, -2 = buffer too small. */
static void serve_model(pid_t pid, uint64_t shared, const volatile uint64_t *arg) {
  uint64_t id = arg[0], buf = arg[1], size = arg[2];
  int64_t got = -1;
  char path[96] = "";
  if (id >= 1 && id <= 6 && ((0x46 >> id) & 1) && buf && size) {
    snprintf(path, sizeof path, "/system/priv/vr_hand_ro/%s_%02d.bin",
             (id & 1) ? "handCenter" : "handPose", (int)((id & 1) ? (id - 1) / 2 : (id - 2) / 2));
    int fd = open(path, O_RDONLY);
    static uint8_t chunk[1 << 20];
    if (fd >= 0) {
      got = 0;
      for (;;) {
        uint64_t left = size - (uint64_t)got, want = left < sizeof chunk ? left : sizeof chunk;
        ssize_t n = want ? read(fd, chunk, want) : 0;
        if (n <= 0)
          break;
        if (kernel_proc_copyin(pid, chunk, buf + (uint64_t)got, (size_t)n) != 0) {
          got = -1;
          break;
        }
        got += n;
      }
      uint8_t more;
      if (got == (int64_t)size && read(fd, &more, 1) == 1)
        got = -2;
      close(fd);
    }
  }
  say("hand model %lu <- %s: %ld (buffer %lu bytes)", (unsigned long)id, path, (long)got,
      (unsigned long)size);
  kernel_proc_copyin(pid, &got, shared + offsetof(struct a_shared_head, cmd_arg) + 24, 8);
}

/* CMD_CAMERA: libSceHmd2 opens the headset cameras (/dev/hmd2_image, /dev/hmd2_leddet) for
 * libSceVrHand, and an app's credentials are refused them (0x8a721003). The game gets this
 * payload's capabilities (its authid and attributes stay its own), as PS5VR's helper does for
 * PS5VR ("elevate <pid> 1"). Only asked for while hand tracking starts: cmd_arg[0] = 1 raises
 * them, 0 gives the game its own back (once the cameras are open). Answer in cmd_arg[0]. */
static uint8_t g_game_caps[16];
static pid_t g_game_caps_pid = -1;

static void open_cameras(pid_t pid, uint64_t shared, uint64_t raise) {
  uint8_t caps[16] = {0}, mine[16] = {0};
  int64_t rc = -1;
  if (!raise) {
    if (g_game_caps_pid == pid)
      rc = kernel_set_ucred_caps(pid, g_game_caps);
    if (rc == 0)
      g_game_caps_pid = -1;
    say("cameras: the game's own capabilities back (%ld)", (long)rc);
  } else if (kernel_get_ucred_caps(pid, caps) == 0 && kernel_get_ucred_caps(getpid(), mine) == 0) {
    if (g_game_caps_pid != pid) {
      memcpy(g_game_caps, caps, sizeof caps);
      g_game_caps_pid = pid;
    }
    rc = kernel_set_ucred_caps(pid, mine);
    say("cameras: game capabilities %016lx%016lx -> the payload's (%ld)",
        *(unsigned long *)(caps + 8), *(unsigned long *)caps, (long)rc);
  }
  kernel_proc_copyin(pid, &rc, shared + offsetof(struct a_shared_head, cmd_arg), 8);
}

/* ---- the game's import tables, from the kernel's dynlib objects ----
 * The eboot (handle 0) and every module the game brought (its path is under app0: engine plugins
 * and the like) are hooked; system modules are not. Each object: +0x00 next, +0x08 path,
 * +0x28 handle, +0x30 map base, +0x40 text size, +0x148 dynamic section (+0x28 symtab, +0x38
 * strtab, +0x48 jmprel). */
struct import_slot {
  char nid[16];
  uint64_t slot;
  uint32_t module;
};
static struct import_slot *g_slots;
static int g_nslots, g_cap;
static struct {
  uint64_t base, end;
  uint32_t handle;
} g_text[32];
static int g_ntext;

static uint64_t g_il2cpp_base; /* a Unity game's own scripts, compiled (unity_calls_tick) */

static int is_game_module(uint64_t handle, const char *path) {
  return handle == 0 || strstr(path, "app0") != NULL;
}

static int add_module_imports(uint64_t handle, uint64_t mapbase, uint64_t dynsec) {
  uint64_t s[0x60 / 8];
  if ((dynsec >> 48) != 0xffff || kernel_copyout(dynsec, s, sizeof s) != 0)
    return -1;
  uint64_t symtab = s[5], symsz = s[6], strtab = s[7], strsz = s[8], jmprel = s[9], jmpsz = s[10];
  if (!symsz || !strsz || !jmpsz || symsz > (16u << 20) || strsz > (16u << 20) ||
      jmpsz > (16u << 20))
    return -1;
  uint8_t *sym = malloc(symsz), *str = malloc(strsz + 1), *jr = malloc(jmpsz);
  int rc = -1;
  if (sym && str && jr && !kernel_copyout(symtab, sym, symsz) &&
      !kernel_copyout(strtab, str, strsz) && !kernel_copyout(jmprel, jr, jmpsz)) {
    str[strsz] = 0;
    int n = (int)(jmpsz / 24);
    if (g_nslots + n > g_cap) {
      g_cap = (g_nslots + n) * 2;
      g_slots = realloc(g_slots, (size_t)g_cap * sizeof *g_slots);
    }
    for (int k = 0; g_slots && k < n; k++) {
      Elf64_Rela *r = (Elf64_Rela *)(jr + k * 24);
      uint64_t si = ELF64_R_SYM(r->r_info);
      if ((si + 1) * 24 > symsz)
        continue;
      Elf64_Sym *sy = (Elf64_Sym *)(sym + si * 24);
      if (sy->st_name >= strsz)
        continue;
      const char *name = (const char *)str + sy->st_name;
      size_t len = strcspn(name, "#");
      if (len > 15)
        len = 15;
      struct import_slot *e = &g_slots[g_nslots++];
      memset(e->nid, 0, sizeof e->nid);
      memcpy(e->nid, name, len);
      e->slot = (handle == 0 ? EBOOT_BASE : mapbase) + r->r_offset;
      e->module = (uint32_t)handle;
    }
    rc = 0;
  }
  free(sym);
  free(str);
  free(jr);
  return rc;
}

/* Rebuilds the slot list from every game module now loaded. */
static uint64_t g_logged_proc;
static int read_game_imports(pid_t pid) {
  intptr_t proc = kernel_get_proc(pid);
  uint64_t obj = 0;
  if (!proc || kernel_copyout(proc + 0x3e8, &obj, 8) != 0)
    return -1;
  g_nslots = 0;
  g_ntext = 0;
  if (g_logged_proc != (uint64_t)proc)
    g_il2cpp_base = 0; /* another game */
  int found_eboot = 0, modules = 0;
  for (int i = 0; obj && i < 400; i++) {
    uint8_t o[0x180];
    if (kernel_copyout(obj, o, sizeof o) != 0)
      return -1;
    uint64_t next = *(uint64_t *)&o[0], pathp = *(uint64_t *)&o[8];
    uint64_t handle = *(uint64_t *)&o[0x28], mapbase = *(uint64_t *)&o[0x30];
    uint64_t textsize = *(uint64_t *)&o[0x40], dynsec = *(uint64_t *)&o[0x148];
    char path[256] = {0};
    if (pathp)
      kernel_copyout(pathp, path, sizeof path - 1);
    if (is_game_module(handle, path)) {
      if (strstr(path, "Il2CppUserAssemblies"))
        g_il2cpp_base = mapbase;
      if (add_module_imports(handle, mapbase, dynsec) == 0) {
        modules++;
        if (handle == 0)
          found_eboot = 1;
      }
      if (g_logged_proc != (uint64_t)proc)
        say("game module %lu %s: base 0x%lx text 0x%lx", (unsigned long)handle, path,
            (unsigned long)mapbase, (unsigned long)textsize);
      if (g_ntext < 32) {
        uint64_t b = handle == 0 ? EBOOT_BASE : mapbase;
        g_text[g_ntext].base = b, g_text[g_ntext].end = b + textsize;
        g_text[g_ntext].handle = (uint32_t)handle;
        g_ntext++;
      }
    }
    obj = next;
  }
  g_logged_proc = (uint64_t)proc;
  return found_eboot ? modules : -1;
}

/* A thread stopped in the eboot's own code (not a library's, not a system call): the register
 * work must happen there, where the kernel's restart path doesn't undo it. The eboot's code is
 * the executable map entry at 0x400000 (the module record's size field isn't usable). */
static uint64_t g_eboot_end;

static void find_eboot_text(pid_t pid) {
  uint64_t start = 0, end = 0;
  unsigned prot = 0;
  if (pt_vm_entry_at(pid, EBOOT_BASE, &start, &end, &prot) == 0 && end > EBOOT_BASE &&
      end - EBOOT_BASE < 0x20000000) {
    g_eboot_end = end;
    say("eboot code 0x%lx-0x%lx (prot 0x%x)", (unsigned long)start, (unsigned long)end, prot);
  } else {
    g_eboot_end = EBOOT_BASE + 0x4000000; /* 64 MB: far below the libraries at 0x800000000 */
    say("eboot code range not readable: assuming 0x%lx-0x%lx", (unsigned long)EBOOT_BASE,
        (unsigned long)g_eboot_end);
  }
}



/* the eboot's slot for a NID (the trap fallback arms these) */
static uint64_t slot_of(const char *nid) {
  for (int k = 0; k < g_nslots; k++)
    if (g_slots[k].module == 0 && strcmp(g_slots[k].nid, nid) == 0)
      return g_slots[k].slot;
  return 0;
}

/* Every hooked slot: which hook it takes. Kept for re-pointing after a module load. */
struct patched {
  uint64_t slot;
  uint32_t hook;
};
static struct patched *g_patched;
static int g_npatched, g_patched_cap;

static void note_patched(uint64_t slot, uint32_t hook) {
  for (int i = 0; i < g_npatched; i++)
    if (g_patched[i].slot == slot) {
      g_patched[i].hook = hook;
      return;
    }
  if (g_npatched == g_patched_cap) {
    g_patched_cap = g_patched_cap ? g_patched_cap * 2 : 512;
    g_patched = realloc(g_patched, (size_t)g_patched_cap * sizeof *g_patched);
  }
  g_patched[g_npatched].slot = slot, g_patched[g_npatched].hook = hook;
  g_npatched++;
}

/* ---- an agent already in the game (this payload was sent again) ----
 * /data/tgovr/agent_state: "<pid> <base> <header offset> <size>". The agent keeps running
 * and this payload takes over serving it, from a copy of its image. */
static int adopt_agent(pid_t pid) {
  FILE *f = fopen(OUT_DIR "/agent_state", "r");
  if (!f)
    return -1;
  int ppid = -1;
  unsigned long base = 0, hdroff = 0, size = 0;
  int n = fscanf(f, "%d %lx %lx %lx", &ppid, &base, &hdroff, &size);
  fclose(f);
  if (n < 4 || ppid != pid || !size || size > 64 << 20 || hdroff >= size)
    return -1;
  uint64_t magic = 0;
  if (kernel_proc_copyout(pid, base + hdroff, &magic, 8) != 0 || magic != AGENT_MAGIC)
    return -1;
  g_mirror = malloc(size);
  if (!g_mirror || kernel_proc_copyout(pid, base, g_mirror, size) != 0) {
    free(g_mirror);
    g_mirror = NULL;
    return -1;
  }
  g_base = base, g_size = size, g_hdroff = hdroff;
  /* the slots that hold its hooks, for re-pointing */
  struct a_header *hdr = (struct a_header *)(g_mirror + hdroff);
  struct a_hook *hk = (struct a_hook *)(g_mirror + (hdr->hooks - base));
  g_npatched = 0;
  if (read_game_imports(pid) >= 0)
    for (int k = 0; k < g_nslots; k++)
      for (int h = 0; hk[h].nid; h++)
        if (!strcmp(g_slots[k].nid, (const char *)(g_mirror + (hk[h].nid - base)))) {
          note_patched(g_slots[k].slot, (uint32_t)h);
          break;
        }
  say("the agent is already in the game (at 0x%lx): serving it, %d hooked slots", base, g_npatched);
  return 0;
}

/* Import slots the trap fallback (inject_by_trap, below) points at unmapped pages. */
#define TRAP_BASE 0x2a0000ull
static const char *const k_trap_nids[] = {
    "Ud7j3+RDIBg", /* sceHmdSetupDialogUpdateStatus */
    "6lVRHMV5LY0", /* sceHmdSetupDialogGetResult */
    "q1cHNfGycLI", /* scePadRead */
    "4J2sUJmuHZQ", /* sceKernelGetProcessTime */
    "1jfXLRVzisc", /* sceKernelUsleep */
    "s-J66ar9g50", /* sceHmdInitialize315 */
    "NB1Y2kA2jCY", /* sceHmdSetupDialogInitialize */
    "NNgiV4T+akU", /* sceHmdSetupDialogOpen */
    "d2g5Ij7EUzo", /* sceHmdOpen */
    "K4KnH0QkT2c", /* sceHmdInitialize */
    "thDt9upZlp8", /* sceHmdGetDeviceInformation */
    "YndgXqQVV7c", /* scePadReadState */
    /* the game sizes its memory pools early: in before that, the agent reserves its share */
    "pO96TwzOm5E", /* sceKernelGetDirectMemorySize */
    "C0f7TJcbfac", /* sceKernelAvailableDirectMemorySize */
    "rTXw65xmLIA", /* sceKernelAllocateDirectMemory */
    "L-Q3LEjIbgA", /* sceKernelMapDirectMemory */
};
#define NTRAPS (sizeof k_trap_nids / sizeof k_trap_nids[0])

/* see find_unresolved */
static uint64_t g_unresolved;

static int trap_index(uint64_t rip) {
  if (rip < TRAP_BASE || (rip - TRAP_BASE) % 0x1000 || (rip - TRAP_BASE) / 0x1000 >= NTRAPS)
    return -1;
  return (int)((rip - TRAP_BASE) / 0x1000);
}

/* Call fn(a0) on the stopped thread: a fresh stack 1 KiB below the red zone, returning to
 * address 0, where the fault stops it again; then the thread's registers are put back. */
static long call_in_game4(pid_t pid, uint64_t fn, uint64_t a0, uint64_t a1, uint64_t a2,
                          uint64_t a3);
static long call_in_game(pid_t pid, uint64_t fn, uint64_t a0) {
  return call_in_game4(pid, fn, a0, 0, 0, 0);
}

static long call_in_game4(pid_t pid, uint64_t fn, uint64_t a0, uint64_t a1, uint64_t a2,
                          uint64_t a3) {
  struct reg bak, r;
  if (pt_getregs(pid, &bak) != 0)
    return -1;
  r = bak;
  uint64_t sp = ((bak.r_rsp - 1024) & ~(uint64_t)0xf) - 8, zero = 0;
  if (pt_copyin(pid, &zero, sp, 8) != 0)
    return -1;
  r.r_rsp = sp;
  r.r_rip = fn;
  r.r_rdi = a0, r.r_rsi = a1, r.r_rdx = a2, r.r_rcx = a3;
  if (pt_setregs(pid, &r) != 0)
    return -1;
  long ret = -1;
  for (int i = 0; i < 50; i++) {
    if (pt_continue(pid, 0) != 0)
      break;
    int st = 0, waited = 0;
    for (; waited < 3000; waited++) {
      pid_t w = waitpid(pid, &st, WNOHANG);
      if (w == pid)
        break;
      usleep(1000);
    }
    if (waited >= 3000) {
      say("call_in_game: no return after 3 s");
      kill(pid, SIGSTOP);
      waitpid(pid, &st, 0);
      break;
    }
    if (!WIFSTOPPED(st))
      break;
    pt_getregs(pid, &r);
    if (r.r_rip == 0) {
      ret = r.r_rax;
      break;
    }
    say("call_in_game: stop with signal %d at 0x%lx, continuing", WSTOPSIG(st), (long)r.r_rip);
  }
  pt_setregs(pid, &bak);
  return ret;
}

/* ---- loading ---- */
/* Astro Bot's anisotropic filtering (astrobot.c), in the agent's g_filter_cfg. */
struct a_filter_cfg {
  uint32_t free0[2], aniso, free1;
  uint64_t aniso_back;
};
_Static_assert(sizeof(struct a_filter_cfg) == 24, "agent filter settings ABI");
_Static_assert(offsetof(struct a_filter_cfg, aniso) == 8, "agent filter settings ABI");
_Static_assert(offsetof(struct a_filter_cfg, aniso_back) == 16, "agent filter settings ABI");
static double title_setting(const char *tid, const char *name) {
  char path[128], line[32] = {0};
  snprintf(path, sizeof path, OUT_DIR "/titles/%s/%s", tid, name);
  FILE *f = fopen(path, "r");
  if (!f)
    return 0;
  if (!fgets(line, sizeof line, f))
    line[0] = 0;
  fclose(f);
  const char *s = line;
  if ((unsigned char)s[0] == 0xef && (unsigned char)s[1] == 0xbb && (unsigned char)s[2] == 0xbf)
    s += 3; /* a byte order mark */
  double v = strtod(s, NULL);
  return v == v ? v : 0;
}

#include "astrobot.c" /* Astro Bot 1.00's title module (AstroBotVR2's changes) */
#include "standin_srv.c" /* a console run's stand-in headset (core/standin.h) */

static void vr_settings(uint64_t lo);
static void move_settings(const char *tid, uint64_t lo);
static void perf_settings(uint64_t lo);
static void engine_settings(uint64_t lo);
static void vr_settings_open(pid_t pid, const char *tid);
static uint32_t profile_for(const char *tid);

/* what engine_patch found in this game (research/06 5b) */
static struct {
  uint32_t ue4_pct;
  int ue4_n;
  uint64_t ue4_value[4];
  uint32_t render_pct; /* the scale set, for the resolution view (0 = the game's own) */
  int unity_raised;    /* the Unity stub went in this run (core/unity_learn.h) */
  int unity, unity_eyes; /* Unity's SetRenderScale is in the game; how it draws its eyes (UL_EYES_*, 0: not seen yet) */
  struct engine_in in; /* for the agent (engine.c): the engine's frame rate and settings (core/engine_rate.h) */
} g_engine;
static int g_looked;        /* this game's crash has been looked at (crash_tick) */
static uint64_t g_quiet_ms; /* mono_ms() when the agent's log last grew */
static uint64_t g_vr_start_ms; /* mono_ms() when the agent's log said the first VR frame went out (0: not yet) */
#define VRF_SAY(...) say(__VA_ARGS__)
#include "../../core/vrset_file.h"
static vrset_file g_set;       /* this game's VR settings (vr_settings) */
static uint64_t g_set_ask_at;  /* g_vrset_ask in the game: what the player kept in the headset's menu (agent menu.c) */
static uint64_t g_set_at;      /* g_vrset in the game; 0 = an agent of another payload's: not touched */
static vrf_btn g_btn;          /* this game's button map, beside its settings (buttons.txt) */
static btn_live g_btn_out;
static uint64_t g_btn_at;      /* g_buttons in the game */
#include "sensors.h"
static prf_live g_perf;        /* for the performance view (agent perf.c): the sensors, and the app's switch */
static uint64_t g_perf_at, g_perf_want_at; /* g_perf_in and g_perf_want in the game; 0 = an agent without it */
static int g_dmem_marked;      /* the agent's log said the game's blocks fill its range (core/dmem_learn.h) */

static int load_agent(pid_t pid) {
  const Elf64_Ehdr *eh = (const Elf64_Ehdr *)agent_elf;
  const Elf64_Phdr *ph = (const Elf64_Phdr *)(agent_elf + eh->e_phoff);
  const Elf64_Shdr *sh = (const Elf64_Shdr *)(agent_elf + eh->e_shoff);
  uint64_t lo = ~0ull, hi = 0;
  for (int i = 0; i < eh->e_phnum; i++) {
    if (ph[i].p_type != PT_LOAD)
      continue;
    if (ph[i].p_vaddr < lo)
      lo = ph[i].p_vaddr;
    if (ph[i].p_vaddr + ph[i].p_memsz > hi)
      hi = ph[i].p_vaddr + ph[i].p_memsz;
  }
  lo &= ~(uint64_t)(PAGE - 1);
  g_size = (hi - lo + PAGE - 1) & ~(uint64_t)(PAGE - 1);
  g_mirror = calloc(1, g_size);
  if (!g_mirror)
    return -1;
  intptr_t base = pt_mmap(pid, 0, g_size, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
  if (base == -1 || base == 0) {
    pt_perror(pid, "pt_mmap");
    return -1;
  }
  g_base = base;
  say("agent: %zu bytes at 0x%lx in pid %d", g_size, (long)g_base, pid);
  for (int i = 0; i < eh->e_phnum; i++)
    if (ph[i].p_type == PT_LOAD && ph[i].p_filesz)
      memcpy(g_mirror + ph[i].p_vaddr - lo, agent_elf + ph[i].p_offset, ph[i].p_filesz);
  int nrel = 0;
  for (int i = 0; i < eh->e_shnum; i++) {
    if (sh[i].sh_type != SHT_RELA)
      continue;
    const Elf64_Rela *r = (const Elf64_Rela *)(agent_elf + sh[i].sh_offset);
    for (size_t j = 0; j < sh[i].sh_size / sizeof *r; j++) {
      if (ELF64_R_TYPE(r[j].r_info) != R_X86_64_RELATIVE) {
        say("agent: unsupported relocation type %lu", (unsigned long)ELF64_R_TYPE(r[j].r_info));
        return -1;
      }
      *(uint64_t *)(g_mirror + r[j].r_offset - lo) = g_base + r[j].r_addend;
      nrel++;
    }
  }
  /* tgovr_hdr from the symbol table */
  uint64_t hdr_va = 0;
  for (int i = 0; i < eh->e_shnum && !hdr_va; i++) {
    if (sh[i].sh_type != SHT_SYMTAB)
      continue;
    const Elf64_Sym *sy = (const Elf64_Sym *)(agent_elf + sh[i].sh_offset);
    const char *str = (const char *)(agent_elf + sh[sh[i].sh_link].sh_offset);
    for (size_t j = 0; j < sh[i].sh_size / sizeof *sy; j++)
      if (strcmp(str + sy[j].st_name, "tgovr_hdr") == 0)
        hdr_va = sy[j].st_value;
  }
  struct a_header *hdr = (struct a_header *)(g_mirror + hdr_va - lo);
  g_hdroff = hdr_va - lo;
  if (!hdr_va || hdr->magic != AGENT_MAGIC) {
    say("agent: no header");
    return -1;
  }
  say("agent: %d relocations, header at +0x%lx, %u imports", nrel, (long)hdr_va, hdr->nimports);
  FILE *ipd = fopen(OUT_DIR "/ipd", "r");
  if (ipd) {
    unsigned um = 0;
    if (fscanf(ipd, "%u", &um) == 1 && um >= 50000 && um <= 80000)
      hdr->ipd_um = um;
    fclose(ipd);
  }
  hdr->profile = profile_for(g_title);
  hdr->firmware = g_fw->version;
  hdr->ue4_pct = g_engine.ue4_n ? g_engine.ue4_pct : 0;
  {
    struct stat st;
    hdr->hands = stat(OUT_DIR "/hands", &st) == 0;
    hdr->hand_work = g_fw->hand_work;
    hdr->mods = g_mods_mounted;
    hdr->render_pct = g_engine.render_pct;
    char text[16] = {0};
    FILE *rf = fopen(RUMBLE_FILE, "r");
    if (rf) {
      if (!fgets(text, sizeof text, rf))
        text[0] = 0;
      fclose(rf);
    }
    hdr->rumble = rumble_hdr_value(rf ? rumble_pct_parse(text) : 100);
  }
  {
    unsigned long long sisr = 0;
    int found = kernel_sisr_say(pid, &sisr);
    hdr->sisr = found == 1 ? (sisr ? 1 : 2) : 0;
    hdr->sisr_base = sisr;
  }
  for (int i = 0; i < 4; i++)
    hdr->ue4_value[i] = i < g_engine.ue4_n ? g_engine.ue4_value[i] : 0;
  memset(hdr->title_id, 0, sizeof hdr->title_id);
  memcpy(hdr->title_id, g_title, strlen(g_title) < 15 ? strlen(g_title) : 15);
  vr_settings_open(pid, g_title);
  vr_settings(lo);
  move_settings(g_title, lo);
  perf_settings(lo);
  standin_settings(lo);
  engine_settings(lo);
  astro_settings(pid, g_title, lo);
  if (hdr->gcn && g_gcn.magic == GCN_MAGIC) {
    uint32_t *dst = (uint32_t *)G2M(hdr->gcn);
    dst[0] = g_gcn.magic, dst[1] = g_gcn.dwords, dst[2] = g_gcn.rsrc1_vgprs,
    dst[3] = g_gcn.rsrc1_sgprs;
    memcpy(dst + 4, g_gcn_code, g_gcn.dwords * 4);
  }

  /* imports */
  struct a_import *imp = (struct a_import *)G2M(hdr->imports);
  int bad = 0, late = 0;
  for (uint32_t i = 0; i < hdr->nimports; i++) {
    const char *mod = (const char *)G2M(imp[i].module);
    const char *nid = (const char *)G2M(imp[i].nid);
    uint32_t h;
    uint64_t addr = 0;
    if (kernel_dynlib_handle(pid, mod, &h) != 0) {
      late++; /* a PS5 library the agent loads later (CMD_RESOLVE) */
    } else if (!(addr = kernel_dynlib_resolve(pid, h, nid))) {
      say("agent: import %s %s not found", mod, nid);
      bad++;
    }
    *(uint64_t *)G2M(imp[i].slot) = addr;
  }

  /* hooks: every import slot of the game's modules whose NID the agent takes */
  int nmod = read_game_imports(pid);
  if (nmod < 0) {
    say("agent: can't read the game's imports");
    return -1;
  }
  struct a_hook *hk = (struct a_hook *)G2M(hdr->hooks);
  int nhooks = 0, nfound = 0, nslots = 0;
  g_npatched = 0;
  for (; hk[nhooks].nid; nhooks++) {
    const char *nid = (const char *)G2M(hk[nhooks].nid);
    hk[nhooks].slot = 0;
    for (int k = 0; k < g_nslots; k++) {
      if (strcmp(g_slots[k].nid, nid) != 0)
        continue;
      if (!hk[nhooks].slot) {
        uint64_t cur = 0;
        pt_copyout(pid, g_slots[k].slot, &cur, 8);
        *(uint64_t *)G2M(hk[nhooks].orig) = cur;
        hk[nhooks].slot = g_slots[k].slot;
        nfound++;
      }
      note_patched(g_slots[k].slot, (uint32_t)nhooks);
      nslots++;
    }
  }
  say("agent: %d of %d hooks in %d import slots of %d game modules (%d slots in all); "
      "%d imports missing, %d resolved later",
      nfound, nhooks, nslots, nmod, g_nslots, bad, late);

  /* copy in, protect, patch */
  if (pt_copyin(pid, g_mirror, g_base, g_size) != 0) {
    say("agent: copyin failed");
    return -1;
  }
  /* Same order as hbldr's elfldr: kernel_mprotect sets a whole VM map entry, so every
   * segment is (re)protected in turn, and pt_mprotect on the others splits the entry. */
  for (int i = 0; i < eh->e_phnum; i++) {
    if (ph[i].p_type != PT_LOAD || ph[i].p_memsz == 0)
      continue;
    uint64_t a = (g_base + ph[i].p_vaddr - lo) & ~(uint64_t)(PAGE - 1);
    uint64_t e = (g_base + ph[i].p_vaddr - lo + ph[i].p_memsz + PAGE - 1) & ~(uint64_t)(PAGE - 1);
    int prot = ((ph[i].p_flags & PF_R) ? PROT_READ : 0) | ((ph[i].p_flags & PF_W) ? PROT_WRITE : 0) |
               ((ph[i].p_flags & PF_X) ? PROT_EXEC : 0);
    int r = (ph[i].p_flags & PF_X) ? kernel_mprotect(pid, a, e - a, prot)
                                   : pt_mprotect(pid, a, e - a, prot);
    if (r != 0) {
      say("agent: protect 0x%lx-0x%lx 0x%x failed", (long)a, (long)e, prot);
      return -1;
    }
  }
  for (int i = 0; i < g_npatched; i++)
    if (pt_copyin(pid, &hk[g_patched[i].hook].hook, g_patched[i].slot, 8) != 0)
      say("agent: patching slot 0x%lx failed", (long)g_patched[i].slot);
  if (hdr->boot) {
    long r = call_in_game(pid, hdr->boot, 0);
    say("agent: boot() -> %ld", r);
  }
  return 0;
}

/* Resolve every import slot that is still zero (modules the agent loaded itself). */
static int resolve_missing(pid_t pid) {
  struct a_header *hdr = NULL;
  for (uint64_t off = 0; off + sizeof *hdr <= g_size; off += 8)
    if (*(uint64_t *)(g_mirror + off) == AGENT_MAGIC) {
      hdr = (struct a_header *)(g_mirror + off);
      break;
    }
  if (!hdr)
    return -1;
  struct a_import *imp = (struct a_import *)G2M(hdr->imports);
  int n = 0;
  for (uint32_t i = 0; i < hdr->nimports; i++) {
    uint64_t cur = 0;
    kernel_proc_copyout(pid, imp[i].slot, &cur, 8);
    if (cur)
      continue;
    const char *mod = (const char *)G2M(imp[i].module);
    const char *nid = (const char *)G2M(imp[i].nid);
    uint32_t h;
    uint64_t addr = 0;
    if (kernel_dynlib_handle(pid, mod, &h) == 0)
      addr = kernel_dynlib_resolve(pid, h, nid);
    if (!addr) {
      say("late import %s %s not found", mod, nid);
      continue;
    }
    kernel_proc_copyin(pid, &addr, imp[i].slot, 8);
    n++;
  }
  return n;
}

/* ---- imports of the modules the agent loaded ---- */
static int stub_unbound(pid_t pid, const uint64_t handles[4], uint64_t stub) {
  intptr_t proc = kernel_get_proc(pid);
  uint64_t obj = 0;
  int patched = 0;
  kernel_copyout(proc + 0x3e8, &obj, 8);
  for (int n = 0; obj && n < 400; n++) {
    uint8_t o[0x180];
    if (kernel_copyout(obj, o, sizeof o) != 0)
      break;
    uint64_t next = *(uint64_t *)&o[0], handle = *(uint64_t *)&o[0x28],
             mapbase = *(uint64_t *)&o[0x30], dynsec = *(uint64_t *)&o[0x148];
    int want = 0;
    for (int i = 0; i < 4; i++)
      want |= handles[i] && handles[i] == handle;
    uint64_t s[0x60 / 8];
    if (want && (dynsec >> 48) == 0xffff && kernel_copyout(dynsec, s, sizeof s) == 0) {
      uint64_t symsz = s[6], strsz = s[8], jmpsz = s[10];
      uint8_t *sym = malloc(symsz), *str = malloc(strsz + 1), *jr = malloc(jmpsz);
      if (sym && str && jr && !kernel_copyout(s[5], sym, symsz) &&
          !kernel_copyout(s[7], str, strsz) && !kernel_copyout(s[9], jr, jmpsz)) {
        str[strsz] = 0;
        for (uint64_t k = 0; k + 24 <= jmpsz; k += 24) {
          uint64_t off = *(uint64_t *)(jr + k), info = *(uint64_t *)(jr + k + 8), cur = 0;
          uint64_t slot = mapbase + off;
          if (kernel_proc_copyout(pid, slot, &cur, 8) != 0)
            continue;
          if (cur >= 0x10000 && (cur >> 47) == 0)
            continue;
          const char *name = (const char *)str + *(uint32_t *)(sym + (info >> 32) * 24);
          kernel_proc_copyin(pid, &stub, slot, 8);
          if (patched++ < 40)
            say("stub: module %lu import %s (was 0x%lx)", (unsigned long)handle, name,
                (unsigned long)cur);
        }
      }
      free(sym);
      free(str);
      free(jr);
    }
    obj = next;
  }
  return patched;
}

/* CMD_TRACE: module `handle`'s imports from libraries `letters` (their NID suffix, A = the first
 * library the module names) go to the agent's trampolines in its struct trace_table at `table`, each
 * NID's bound address kept there, so the agent can log the calls that module makes (VrHand's calls
 * into libSceHmd2 and VrTracker2 as it starts: four games took the console down inside its start,
 * agent.log ending at "credentials raised"). Returns the slots pointed. */
static int trace_imports(pid_t pid, uint64_t handle, const char *letters, uint64_t table) {
  struct {
    uint32_t n, pad;
    struct {
      char nid[16];
      uint64_t orig, tramp;
    } e[32];
  } t;
  if (kernel_proc_copyout(pid, table, &t, sizeof t) != 0)
    return -1;
  t.n = 0;
  intptr_t proc = kernel_get_proc(pid);
  uint64_t obj = 0;
  int patched = 0;
  kernel_copyout(proc + 0x3e8, &obj, 8);
  for (int n = 0; obj && n < 400; n++) {
    uint8_t o[0x180];
    if (kernel_copyout(obj, o, sizeof o) != 0)
      break;
    uint64_t next = *(uint64_t *)&o[0], dynsec = *(uint64_t *)&o[0x148];
    uint64_t s6[0x60 / 8];
    if (*(uint64_t *)&o[0x28] == handle && (dynsec >> 48) == 0xffff && kernel_copyout(dynsec, s6, sizeof s6) == 0) {
      uint64_t mapbase = *(uint64_t *)&o[0x30], symsz = s6[6], strsz = s6[8], jmpsz = s6[10];
      uint8_t *sym = malloc(symsz), *str = malloc(strsz + 1), *jr = malloc(jmpsz);
      if (sym && str && jr && !kernel_copyout(s6[5], sym, symsz) && !kernel_copyout(s6[7], str, strsz) &&
          !kernel_copyout(s6[9], jr, jmpsz)) {
        str[strsz] = 0;
        for (uint64_t k = 0; k + 24 <= jmpsz; k += 24) {
          uint64_t off = *(uint64_t *)(jr + k), info = *(uint64_t *)(jr + k + 8);
          const char *name = (const char *)str + *(uint32_t *)(sym + (info >> 32) * 24);
          const char *h = strchr(name, '#');
          if (!h || !h[1] || !strchr(letters, h[1]) || h - name > 15)
            continue;
          uint32_t i = 0;
          while (i < t.n && strncmp(t.e[i].nid, name, (size_t)(h - name)) != 0)
            i++;
          uint64_t bound = 0;
          if (kernel_proc_copyout(pid, mapbase + off, &bound, 8) != 0 || !bound)
            continue;
          if (i == t.n) {
            if (t.n == 32 || !t.e[i].tramp)
              continue;
            memset(t.e[i].nid, 0, 16);
            memcpy(t.e[i].nid, name, (size_t)(h - name));
            t.e[i].orig = bound;
            t.n++;
          }
          kernel_proc_copyin(pid, &t.e[i].tramp, mapbase + off, 8);
          patched++;
        }
      }
      free(sym);
      free(str);
      free(jr);
    }
    obj = next;
  }
  kernel_proc_copyin(pid, &t, table, sizeof t);
  say("trace: module %lu imports from %s: %u functions, %d slots", (unsigned long)handle, letters, t.n, patched);
  return patched;
}

/* Point module `handle`'s import slot(s) for `nid` at `value`. */
/* The module is the one with that handle or, with addr set, the one whose code holds addr
 * (AvPlayer in Astro Bot is in the kernel's list but not in the game's module calls, 10-31). */
static int override_import(pid_t pid, uint64_t handle, const char *nid, uint64_t value, uint64_t addr) {
  intptr_t proc = kernel_get_proc(pid);
  uint64_t obj = 0;
  int patched = 0;
  kernel_copyout(proc + 0x3e8, &obj, 8);
  for (int n = 0; obj && n < 400; n++) {
    uint8_t o[0x180];
    if (kernel_copyout(obj, o, sizeof o) != 0)
      break;
    uint64_t next = *(uint64_t *)&o[0], dynsec = *(uint64_t *)&o[0x148];
    uint64_t base = *(uint64_t *)&o[0x30], textsize = *(uint64_t *)&o[0x40];
    uint64_t s[0x60 / 8];
    int match = addr ? addr >= base && addr < base + textsize : *(uint64_t *)&o[0x28] == handle;
    if (match && addr)
      handle = *(uint64_t *)&o[0x28];
    if (match && (dynsec >> 48) == 0xffff &&
        kernel_copyout(dynsec, s, sizeof s) == 0) {
      uint64_t mapbase = *(uint64_t *)&o[0x30], symsz = s[6], strsz = s[8], jmpsz = s[10];
      uint8_t *sym = malloc(symsz), *str = malloc(strsz + 1), *jr = malloc(jmpsz);
      if (sym && str && jr && !kernel_copyout(s[5], sym, symsz) &&
          !kernel_copyout(s[7], str, strsz) && !kernel_copyout(s[9], jr, jmpsz)) {
        str[strsz] = 0;
        size_t nl = strlen(nid);
        for (uint64_t k = 0; k + 24 <= jmpsz; k += 24) {
          uint64_t off = *(uint64_t *)(jr + k), info = *(uint64_t *)(jr + k + 8);
          const char *name = (const char *)str + *(uint32_t *)(sym + (info >> 32) * 24);
          if (strncmp(name, nid, nl) != 0 || (name[nl] && name[nl] != '#'))
            continue;
          kernel_proc_copyin(pid, &value, mapbase + off, 8);
          patched++;
        }
      }
      free(sym);
      free(str);
      free(jr);
    }
    obj = next;
  }
  say("override: module %lu%s import %s -> 0x%lx (%d slots)", (unsigned long)handle,
      addr ? " (by address)" : "", nid, (unsigned long)value, patched);
  return patched;
}

static struct a_header *mirror_header(void) {
  for (uint64_t off = 0; off + sizeof(struct a_header) <= g_size; off += 8)
    if (*(uint64_t *)(g_mirror + off) == AGENT_MAGIC)
      return (struct a_header *)(g_mirror + off);
  return NULL;
}

/* Re-point slots that something re-bound (a module load). With rescan, the game's modules are read
 * again first, so a module it loaded since gets its imports hooked too. */
static void repatch(pid_t pid, int rescan) {
  struct a_header *hdr = mirror_header();
  if (!hdr)
    return;
  struct a_hook *hk = (struct a_hook *)G2M(hdr->hooks);
  if (rescan && read_game_imports(pid) >= 0) {
    int added = 0;
    for (int k = 0; k < g_nslots; k++) {
      int known = 0;
      for (int i = 0; i < g_npatched && !known; i++)
        known = g_patched[i].slot == g_slots[k].slot;
      if (known)
        continue;
      for (int h = 0; hk[h].nid; h++)
        if (strcmp(g_slots[k].nid, (const char *)G2M(hk[h].nid)) == 0) {
          uint64_t cur = 0;
          kernel_proc_copyout(pid, g_slots[k].slot, &cur, 8);
          if (!*(uint64_t *)G2M(hk[h].orig) && cur) {
            kernel_proc_copyin(pid, &cur, hk[h].orig, 8);
            *(uint64_t *)G2M(hk[h].orig) = cur;
          }
          /* Each slot of a module loaded since, with what it held and the original the hook calls: Virry
           * Safari (329) loaded its own libSceAvPlayerORBIS.prx, 10 slots were hooked, and 2.6 s later its
           * player thread called address 0 with nothing to say which import that was. */
          static int told;
          if (told++ < 48)
            say("rescan: slot 0x%lx %s held 0x%lx, original 0x%lx", (unsigned long)g_slots[k].slot,
                (const char *)G2M(hk[h].nid), (unsigned long)cur, (unsigned long)*(uint64_t *)G2M(hk[h].orig));
          note_patched(g_slots[k].slot, (uint32_t)h);
          added++;
          break;
        }
    }
    if (added)
      say("rescan: %d new import slots hooked", added);
  }
  for (int i = 0; i < g_npatched; i++) {
    struct a_hook *h = &hk[g_patched[i].hook];
    uint64_t cur = 0;
    if (kernel_proc_copyout(pid, g_patched[i].slot, &cur, 8) != 0 || cur == h->hook)
      continue;
    /* keep the newly bound function as the original (orig is a game address) */
    if (cur) {
      kernel_proc_copyin(pid, &cur, h->orig, 8);
      *(uint64_t *)G2M(h->orig) = cur;
    }
    kernel_proc_copyin(pid, &h->hook, g_patched[i].slot, 8);
    static int n;
    if (n++ < 64)
      say("repatched %s (was 0x%lx)", (const char *)G2M(h->nid), (long)cur);
  }
}

/* ---- one instance at a time: a newer injector asks the running one to leave ----
 * AstroBotVR2 is asked too. Both payloads in one Astro Bot hook each other: each takes the other's hook for the real
 * function, and the first call goes round until the stack ends (report 635, AstroBotVR2 1.1.12). It serves this port as
 * well, on every address, while this payload had it on the loopback address alone: the PS5 allows both at once, so
 * neither's bind failed and neither asked. So whoever answers is asked before the bind, and the port is held on every
 * address, where AstroBotVR2's own bind fails and it stands down. */
#define CTL_PORT 9087
#ifndef ASTROBOTVR2_LOG
#define ASTROBOTVR2_LOG "/data/astrobotvr2/agent.log"
#endif
static int g_ctl = -1;

static uint64_t mono_ms(void);

static struct sockaddr_in ctl_addr(uint32_t ip) {
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_port = htons(CTL_PORT);
  a.sin_addr.s_addr = htonl(ip);
  return a;
}

/* Ask whoever serves the port to leave: 0 nobody does, 1 asked (and waited until it hung up, up to wait_ms). */
static int ctl_ask(int wait_ms) {
  struct sockaddr_in a = ctl_addr(INADDR_LOOPBACK);
  int c = socket(AF_INET, SOCK_STREAM, 0);
  if (c < 0)
    return 0;
  if (connect(c, (struct sockaddr *)&a, sizeof a) != 0) {
    close(c);
    return 0;
  }
  write(c, "quit tgovr\n", 11); /* AstroBotVR2 reads the first word; a TGOVR before 1.4.2 leaves for any connection */
  struct pollfd pfd = {c, POLLIN, 0};
  poll(&pfd, 1, wait_ms);
  close(c);
  return 1;
}

static int ctl_open(void) {
  struct sockaddr_in a = ctl_addr(INADDR_ANY);
  const uint64_t until = mono_ms() + 10000;
  int asked = 0;
  while (mono_ms() < until) {
    if (ctl_ask((int)(until - mono_ms()))) {
      if (!asked++)
        say("another payload for PS VR games is running (AstroBotVR2, or an earlier TGOVR): asked it to leave");
    } else {
      int s = socket(AF_INET, SOCK_STREAM, 0), one = 1;
      setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
      if (bind(s, (struct sockaddr *)&a, sizeof a) == 0 && listen(s, 4) == 0) {
        fcntl(s, F_SETFL, O_NONBLOCK);
        return s;
      }
      close(s);
    }
    usleep(100000);
  }
  return -1;
}

/* A newer injector wants the console: only asked where leaving is safe (not ptrace-attached). One from the network is
 * not listened to, and neither is AstroBotVR2 as it starts (its log was just written): it then leaves by itself after
 * 10 s, and Astro Bot runs here like every other game. */
static int ctl_quit_requested(void) {
  if (g_ctl < 0)
    return 0;
  struct sockaddr_in peer;
  socklen_t plen = sizeof peer;
  memset(&peer, 0, sizeof peer);
  int c = accept(g_ctl, (struct sockaddr *)&peer, &plen);
  if (c < 0)
    return 0;
  if (peer.sin_addr.s_addr != htonl(INADDR_LOOPBACK)) {
    close(c);
    return 0;
  }
  char buf[16] = {0};
  struct pollfd pfd = {c, POLLIN, 0};
  if (poll(&pfd, 1, 300) > 0)
    recv(c, buf, sizeof buf - 1, 0);
  close(c);
  struct stat st;
  if (!strstr(buf, "tgovr") && stat(ASTROBOTVR2_LOG, &st) == 0 && time(NULL) - st.st_mtime < 60) {
    say("AstroBotVR2 started too: it leaves by itself, as Astro Bot runs with Ghost VR");
    notify("Ghost VR already runs Astro Bot, so AstroBotVR2 isn't needed and won't start. You can take it out of "
           "Payload Manager.");
    return 0;
  }
  return 1;
}

int sceKernelGetAppInfo(int pid, void *info);

/* A value from a param.sfo (string entries only). */
static int sfo_get(const uint8_t *sfo, size_t size, const char *key, char *out, size_t outsz) {
  if (size < 20 || memcmp(sfo, "\0PSF", 4) != 0)
    return -1;
  uint32_t keys = *(const uint32_t *)(sfo + 8), data = *(const uint32_t *)(sfo + 12);
  uint32_t n = *(const uint32_t *)(sfo + 16);
  for (uint32_t i = 0; i < n && 20 + i * 16 + 16 <= size; i++) {
    const uint8_t *e = sfo + 20 + i * 16;
    uint32_t koff = keys + *(const uint16_t *)e, len = *(const uint32_t *)(e + 4);
    uint32_t doff = data + *(const uint32_t *)(e + 12);
    if (koff >= size || doff + len > size || strncmp((const char *)sfo + koff, key, size - koff))
      continue;
    if (len >= outsz)
      len = outsz - 1;
    memcpy(out, sfo + doff, len);
    out[len] = 0;
    return 0;
  }
  return -1;
}

static void title_name(const char *tid, char *title, size_t n, char *ver, size_t vn) {
  char path[96];
  snprintf(path, sizeof path, "/system_data/priv/appmeta/%s/param.sfo", tid);
  static uint8_t sfo[16384];
  FILE *f = fopen(path, "rb");
  size_t len = f ? fread(sfo, 1, sizeof sfo, f) : 0;
  if (f)
    fclose(f);
  title[0] = 0, ver[0] = 0;
  sfo_get(sfo, len, "TITLE", title, n);
  sfo_get(sfo, len, "APP_VER", ver, vn);
}

/* Per-title behaviour (agent.h PROFILE_*): built in for the games it was tuned on, and
 * OUT_DIR/profiles/<TITLEID> (hex flags) for anything else. */
static const struct {
  const char *tid;
  uint32_t flags;
} k_profiles[] = {
    /* Astro Bot Rescue Mission, every region: L1 combos, first X, BGM */
    {"CUSA12392", 0x7}, {"CUSA12431", 0x7}, {"CUSA13610", 0x7}, {"CUSA14802", 0x7},
    {"CUSA12307", 0x7}, {"CUSA11436", 0x7}, {"CUSA12308", 0x7},
    /* Star Wars Squadrons, every region: reserve off its pre-allocated block */
    {"CUSA15089", 0x40}, {"CUSA15080", 0x40}, {"CUSA20093", 0x40},
};

/* What the payload found out about a title by itself (core/unity_learn.h), beside its profile: nearly every Unity game
 * has some, and a profile file would hide what a later release sets for that title in k_profiles. */
static uint32_t learnt_for(const char *tid) {
  char path[96];
  unsigned v = 0;
  snprintf(path, sizeof path, OUT_DIR "/learnt/%s", tid);
  FILE *f = fopen(path, "r");
  if (!f)
    return 0;
  if (fscanf(f, "%x", &v) != 1)
    v = 0;
  fclose(f);
  return v & (UL_PROFILE_OWN_SIZE | UL_PROFILE_PER_EYE);
}

static uint32_t profile_set_for(const char *tid);
static uint32_t profile_for(const char *tid) { return profile_set_for(tid) | learnt_for(tid); }

static uint32_t profile_set_for(const char *tid) {
  char path[96];
  snprintf(path, sizeof path, OUT_DIR "/profiles/%s", tid);
  FILE *f = fopen(path, "r");
  if (f) {
    unsigned v = 0;
    int ok = fscanf(f, "%x", &v) == 1;
    fclose(f);
    if (ok) {
      say("profile %s from %s: 0x%x", tid, path, v);
      return v;
    }
  }
  for (unsigned i = 0; i < sizeof k_profiles / sizeof k_profiles[0]; i++)
    if (!strcmp(k_profiles[i].tid, tid))
      return k_profiles[i].flags;
  char title[128], ver[16];
  title_name(tid, title, sizeof title, ver, sizeof ver);
  if (strcasestr(title, "astro bot")) /* any region or version */
    return 0x7;
  return 0;
}

/* A PS4 game (title id CUSA...) whose process loaded libSceHmd: a PS VR game. Checked from its
 * first moments on (a game that may run in 2D or VR looks for a headset as it starts), so the
 * agent is in before it asks. A PS4 game without libSceHmd 15 s after it appeared is not one. */
static struct {
  pid_t pid;
  time_t first, checked;
  int verdict; /* 0 unknown, 1 VR, -1 flat so far (looked at again each second), -2 a PS5 title */
} g_seen[8];
static unsigned g_seen_next;

/* A PS VR game imports these from its eboot, and the kernel holds the eboot's imports from the
 * moment it starts: the game is known before it has loaded its modules (libSceHmd is loaded
 * among the last), early enough to stop it at its entry point. */
static int eboot_imports_hmd(pid_t pid) {
  static const char *const k[] = {"K4KnH0QkT2c", "s-J66ar9g50", "d2g5Ij7EUzo", "thDt9upZlp8"};
  if (read_game_imports(pid) < 0)
    return 0;
  for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++)
    if (slot_of(k[i]))
      return 1;
  return 0;
}

static pid_t find_game(pid_t skip, char tid_out[16]) {
  int mib[4] = {1, 14, 8, 0};
  size_t size = 0;
  pid_t found = -1;
  if (sysctl(mib, 4, NULL, &size, NULL, 0) != 0)
    return -1;
  uint8_t *buf = malloc(size);
  if (!buf || sysctl(mib, 4, buf, &size, NULL, 0) != 0) {
    free(buf);
    return -1;
  }
  for (uint8_t *p = buf; p < buf + size && found < 0;) {
    int structsize = *(int *)p;
    pid_t pid = *(pid_t *)&p[72];
    const char *name = (const char *)&p[447];
    if (structsize <= 0)
      break;
    p += structsize;
    if (pid == skip || strcmp(name, "eboot.bin") != 0)
      continue;
    unsigned k;
    for (k = 0; k < 8 && g_seen[k].pid != pid; k++)
      ;
    if (k == 8) {
      k = g_seen_next++ % 8;
      g_seen[k].pid = pid, g_seen[k].first = time(NULL), g_seen[k].checked = 0, g_seen[k].verdict = 0;
    }
    if (g_seen[k].verdict == -2)
      continue;
    /* A game that enters VR from a menu loads libSceHmd then, long after its first 15 s (Minecraft's
     * "Enter VR" did nothing, 11-04): a flat one is looked at again once a second, and taken when it
     * does. The agent gets in by the traps, as for a game whose PS VR dialog is already up. */
    if (g_seen[k].verdict == -1) {
      uint32_t late = 0;
      time_t now = time(NULL);
      if (now == g_seen[k].checked)
        continue;
      g_seen[k].checked = now;
      if (kernel_dynlib_handle(pid, "libSceHmd.sprx", &late) != 0)
        continue;
      char lt[16] = {0}, title[128], ver[16];
      uint8_t li[0x80];
      memset(li, 0, sizeof li);
      if (sceKernelGetAppInfo(pid, li) != 0)
        continue;
      memcpy(lt, li + 0x10, 9);
      title_name(lt, title, sizeof title, ver, sizeof ver);
      say("PS VR game: %s (%s, version %s), pid %d: it loaded libSceHmd %ld s after it started", title[0] ? title : "?",
          lt, ver[0] ? ver : "?", pid, (long)(now - g_seen[k].first));
      g_seen[k].verdict = 1;
      memcpy(tid_out, lt, 16);
      found = pid;
      continue;
    }
    uint8_t info[0x80];
    memset(info, 0, sizeof info);
    if (sceKernelGetAppInfo(pid, info) != 0)
      continue;
    char tid[16] = {0};
    memcpy(tid, info + 0x10, 9);
    if (strncmp(tid, "CUSA", 4) != 0) {
      g_seen[k].verdict = -2; /* a PS5 title */
      continue;
    }
    uint32_t h = 0;
    if (g_seen[k].verdict > 0 || kernel_dynlib_handle(pid, "libSceHmd.sprx", &h) == 0 ||
        eboot_imports_hmd(pid)) {
      if (!g_seen[k].verdict) {
        char title[128], ver[16];
        title_name(tid, title, sizeof title, ver, sizeof ver);
        say("PS VR game: %s (%s, version %s), pid %d", title[0] ? title : "?", tid,
            ver[0] ? ver : "?", pid);
      }
      g_seen[k].verdict = 1;
      memcpy(tid_out, tid, 16);
      found = pid;
    } else if (time(NULL) - g_seen[k].first > 15) {
      /* named like a PS VR game's line, so a report of a game left alone carries this run: a PS VR
       * game in the catalog that TGOVR took for a flat one (Minecraft's Enter VR did nothing, 11-04,
       * and the app had no run to send) */
      char title[128], ver[16];
      title_name(tid, title, sizeof title, ver, sizeof ver);
      g_seen[k].verdict = -1;
      say("not a PS VR game: %s (%s, version %s), pid %d: no libSceHmd 15 s after it started, so it is left alone until it loads it",
          title[0] ? title : "?", tid, ver[0] ? ver : "?", pid);
    }
  }
  free(buf);
  return found;
}

/* The system's AV control service lets an app switch the output to VR only when its app info
 * carries attribute3 bit 0x400 (PS VR2), which a PS4 title never has. The kernel keeps the app
 * info in the process record (proc+0x460 on FW 13.60, the same on every profiled firmware): it is found by its contents and the bit
 * is set there, so the service sees a PS VR2 app. */
static void mark_vr2_app(pid_t pid) {
  uint8_t info[0x80];
  static uint8_t pr[0x1000];
  memset(info, 0, sizeof info);
  if (sceKernelGetAppInfo(pid, info) != 0) {
    say("appinfo: GetAppInfo failed");
    return;
  }
  intptr_t proc = kernel_get_proc(pid);
  if (!proc || kernel_copyout(proc, pr, sizeof pr) != 0)
    return;
  int at = -1, hits = 0;
  for (int off = 0x20; off + 0x30 <= (int)sizeof pr; off += 4)
    if (!memcmp(pr + off, info + 0x20, 0x30))
      at = off - 0x20, hits++;
  if (hits != 1) {
    say("appinfo: %d matches in the process record, not marked", hits);
    return;
  }
  uint32_t attr3 = *(uint32_t *)(pr + at + 0x4c), want = attr3 | 0x400;
  if (want != attr3)
    kernel_copyin(&want, proc + at + 0x4c, 4);
  memset(info, 0, sizeof info);
  sceKernelGetAppInfo(pid, info);
  say("appinfo: at proc+0x%x, attribute3 0x%x -> 0x%x", at, attr3, *(uint32_t *)(info + 0x4c));
}

static int game_alive(pid_t pid, intptr_t proc) {
  return kill(pid, 0) == 0 && kernel_get_proc(pid) == proc;
}

/* The AV control service (SceSysAvControl.elf, image at VA 0x400000) refuses the PS VR2 output for
 * a PS4 (BC) title in two places. Both are patched while the game runs and restored when the game
 * ends or this injector exits. The sites are the firmware profile's (core/fw/firmware.h); on 13.60:
 * 1. Its layout handler rejects the VR layout ("param.json does not have flags") by one branch,
 *    `je 0x41749e` at 0x41739b: replaced by a 6-byte NOP so it falls through to the accept path.
 * 2. checkVideoModeForChangeOutput (0x431e70) then refuses the VR video mode (res 0xe1ffffff,
 *    2040p 119.88 Hz) against the app's capability flags (AvManager:5387, 0x802a000e). After its
 *    "is this mode valid at all" check, `xor eax,eax; jmp 0x431f64` at 0x431ed8 returns 0. */
#define k_av_sites (g_fw->av)
#define AV_NSITES 2
static pid_t g_av_pid = -1;
static int g_av_patched;

/* PC games' tiles (FAKE titles, the prospero-win shell): while no PS4 game runs, the running tiles are listed
 * once a second, and when one goes, what the kernel said about its pid is kept in /data/ghostvr/ends/<TITLE>.txt
 * for the app's reports (tile_ends.c): a tile the player closes from the system menu can't write its own end. */
#define TILE_ENDS_DIR "/data/ghostvr/ends"
static int list_tiles(TileSeen *out, int max) {
  int mib[4] = {1, 14, 8, 0}, n = 0;
  size_t size = 0;
  if (sysctl(mib, 4, NULL, &size, NULL, 0) != 0)
    return 0;
  uint8_t *buf = malloc(size);
  if (!buf || sysctl(mib, 4, buf, &size, NULL, 0) != 0) {
    free(buf);
    return 0;
  }
  for (uint8_t *p = buf; p < buf + size && n < max;) {
    int structsize = *(int *)p;
    pid_t pid = *(pid_t *)&p[72];
    const char *name = (const char *)&p[447];
    if (structsize <= 0)
      break;
    p += structsize;
    if (strcmp(name, "eboot.bin") != 0)
      continue;
    uint8_t info[0x80];
    memset(info, 0, sizeof info);
    if (sceKernelGetAppInfo(pid, info) != 0 || memcmp(info + 0x10, "FAKE", 4) != 0)
      continue;
    out[n].pid = pid, out[n].since = time(NULL);
    memcpy(out[n].title, info + 0x10, 9);
    out[n].title[9] = 0;
    n++;
  }
  free(buf);
  return n;
}

static void tile_watch_tick(void) {
  static TileWatch watch;
  static time_t last;
  time_t now = time(NULL);
  if (now == last)
    return;
  last = now;
  TileSeen running[TILE_WATCH_MAX], gone[TILE_WATCH_MAX];
  int went = tile_watch_step(&watch, running, list_tiles(running, TILE_WATCH_MAX), gone, TILE_WATCH_MAX);
  if (!went)
    return;
  usleep(500000); /* SysCore's App Crash / Kill App lines come a moment after the process goes */
  size_t length = 0;
  char *text = NULL;
  if (sysctlbyname("kern.msgbuf", NULL, &length, NULL, 0) == 0 && length && (text = malloc(length + 1)) &&
      sysctlbyname("kern.msgbuf", text, &length, NULL, 0) == 0)
    text[length] = 0;
  else
    length = 0;
  mkdir(TILE_ENDS_DIR, 0777);
  for (int i = 0; i < went; i++) {
    char when[32], path[128], *block = malloc(24576), *copy = length ? malloc(length + 1) : NULL;
    struct tm tm;
    time_t t = time(NULL);
    gmtime_r(&t, &tm);
    strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%SZ", &tm);
    if (copy)
      memcpy(copy, text, length + 1);
    if (block) {
      size_t used = tile_end_block(copy, copy ? length : 0, gone[i].pid, gone[i].title, when, block, 24576);
      /* the tile's settings on trial, by how it ended: PS5XR went down with it and can't (tile_trial_settle) */
      char dir[64], said[200];
      snprintf(dir, sizeof dir, "/data/ghostvr/games/%s", gone[i].title);
      tile_trial_settle(dir, block, said, sizeof said);
      if (said[0] && used + strlen(said) + 2 < 24576)
        snprintf(block + used, 24576 - used, "%s\n", said);
      snprintf(path, sizeof path, TILE_ENDS_DIR "/%s.txt", gone[i].title);
      if (tile_end_append(path, block, 32768) == 0)
        chmod(path, 0666);
    }
    free(block);
    free(copy);
  }
  free(text);
}

static pid_t find_proc(const char *name) {
  int mib[4] = {1, 14, 8, 0};
  size_t size = 0;
  pid_t found = -1;
  if (sysctl(mib, 4, NULL, &size, NULL, 0) != 0)
    return -1;
  uint8_t *buf = malloc(size);
  if (!buf || sysctl(mib, 4, buf, &size, NULL, 0) != 0) {
    free(buf);
    return -1;
  }
  for (uint8_t *p = buf; p < buf + size;) {
    int structsize = *(int *)p;
    pid_t pid = *(pid_t *)&p[72];
    const char *n = (const char *)&p[447];
    if (structsize <= 0)
      break;
    p += structsize;
    if (strcmp(n, name) == 0)
      found = pid;
  }
  free(buf);
  return found;
}

static void patch_av_service(void) {
  if (g_av_patched)
    return;
  g_av_pid = find_proc("SceSysAvControl.elf");
  if (g_av_pid < 0) {
    say("avservice: not found");
    return;
  }
  /* all sites must hold the expected bytes (or our patch, after a crash) before any is written */
  for (unsigned i = 0; i < AV_NSITES; i++) {
    const struct av_site *t = &k_av_sites[i];
    uint8_t cur[8];
    if (kernel_proc_copyout(g_av_pid, t->va, cur, t->len) != 0) {
      say("avservice: read 0x%lx failed", (unsigned long)t->va);
      return;
    }
    if (memcmp(cur, t->orig, t->len) != 0 && memcmp(cur, t->patch, t->len) != 0) {
      say("avservice: 0x%lx holds unexpected bytes (%02x %02x %02x ...) - not patching",
          (unsigned long)t->va, cur[0], cur[1], cur[2]);
      return;
    }
  }
  for (unsigned i = 0; i < AV_NSITES; i++)
    kernel_proc_copyin(g_av_pid, k_av_sites[i].patch, k_av_sites[i].va, k_av_sites[i].len);
  g_av_patched = 1;
  say("avservice: pid %d VR layout and output-mode gates opened", g_av_pid);
}

/* FW 11.40/11.60 (av_record): the AV service builds its per-app record (pid, appid, flags; 12 bytes) once, at
 * launch, before attribute3 is marked above, so it sees a PS VR1 title (flag 0x200000, no 0x10)
 * and keeps the headset in the cinematic USB layout. Once the game runs, the record for its pid
 * is found in the service's writable memory and changed to a PS VR2 title: 0x200000 cleared,
 * 0x10 set (the two bits that differ from a native PS VR2 title's record, besides an unrelated
 * SDK-version bit). Only that one record is touched and it disappears with the app. The service
 * is not patched for this and nothing is persisted. Returns 1 once a record was changed. */
#define AVREC_VR1 0x200000u
#define AVREC_VR2 0x10u
static int g_avrec_done;

#define AVREC_MAX 2 /* the service keeps two copies of the record (its data and its heap) */

static int av_mark_vr2_record(pid_t game) {
  /* On FW 13.60 marking attribute3 is enough, so its record is left alone. */
  if (g_avrec_done || g_av_pid < 0 || !g_fw->av_record)
    return g_avrec_done;
  struct {
    uint64_t va;
    uint32_t appid, flags;
  } cand[AVREC_MAX + 1];
  int mib[4] = {1, 14, 32, g_av_pid}; /* KERN_PROC_VMMAP */
  size_t size = 0;
  if (sysctl(mib, 4, NULL, &size, NULL, 0) != 0 || !size) {
    say("avrecord: vmmap query failed (errno %d)", errno);
    return 0;
  }
  size += size / 4;
  uint8_t *map = malloc(size);
  static uint8_t chunk[0x100000 + 16];
  if (!map || sysctl(mib, 4, map, &size, NULL, 0) != 0) {
    free(map);
    say("avrecord: vmmap read failed (errno %d)", errno);
    return 0;
  }
  int hits = 0;
  unsigned long scanned = 0;
  for (uint8_t *e = map; e + 64 <= map + size;) {
    int es = *(int *)e;
    if (es <= 0)
      break;
    uint64_t start = *(uint64_t *)(e + 8), end = *(uint64_t *)(e + 16);
    int prot = *(int *)(e + 56);
    e += es;
    if ((prot & 3) != 3 || end <= start || end - start > 0x10000000 || scanned > 0x20000000)
      continue;
    for (uint64_t a = start; a < end; a += 0x100000) {
      size_t n = end - a > 0x100000 ? 0x100000 : (size_t)(end - a);
      size_t rd = n + 16 < end - a ? n + 16 : (size_t)(end - a);
      if (kernel_proc_copyout(g_av_pid, a, chunk, rd) != 0)
        continue;
      scanned += n;
      for (size_t o = 0; o + 12 <= rd && o < n; o += 4) {
        uint32_t pid = *(uint32_t *)(chunk + o), fl = *(uint32_t *)(chunk + o + 8);
        if (pid != (uint32_t)game || (fl & 0x2e0000) != 0x2e0000 || !(fl & AVREC_VR1) ||
            (fl & AVREC_VR2))
          continue;
        if (hits <= AVREC_MAX)
          cand[hits].va = a + o + 8, cand[hits].appid = *(uint32_t *)(chunk + o + 4),
          cand[hits].flags = fl;
        hits++;
      }
    }
  }
  free(map);
  if (!hits) {
    say("avrecord: no record for pid %d in %lu bytes", game, scanned);
    return 0;
  }
  /* Nothing is written unless every match is the same app's record: a stray match elsewhere in
   * the service would otherwise be corrupted. */
  int same = hits <= AVREC_MAX;
  for (int i = 1; same && i < hits; i++)
    same = cand[i].appid == cand[0].appid && cand[i].flags == cand[0].flags;
  if (!same) {
    say("avrecord: %d candidate records for pid %d disagree or are too many, not changed", hits,
        game);
    g_avrec_done = 1; /* don't rescan: the result would be the same */
    return 0;
  }
  for (int i = 0; i < hits; i++) {
    uint32_t want = (cand[i].flags & ~AVREC_VR1) | AVREC_VR2, back = 0;
    kernel_proc_copyin(g_av_pid, &want, cand[i].va, 4);
    kernel_proc_copyout(g_av_pid, cand[i].va, &back, 4);
    say("avrecord: pid %d record at 0x%lx (appid 0x%x): flags 0x%x -> 0x%x", game,
        (unsigned long)(cand[i].va - 8), cand[i].appid, cand[i].flags, back);
  }
  g_avrec_done = 1;
  return 1;
}

static void restore_av_service(void) {
  g_avrec_done = 0;
  if (!g_av_patched || g_av_pid < 0)
    return;
  if (kill(g_av_pid, 0) != 0) {
    g_av_patched = 0;
    return;
  }
  for (unsigned i = 0; i < AV_NSITES; i++)
    kernel_proc_copyin(g_av_pid, k_av_sites[i].orig, k_av_sites[i].va, k_av_sites[i].len);
  say("avservice: gates restored");
  g_av_patched = 0;
}

static void reset_game_state(void) {
  g_set_at = g_set_ask_at = g_perf_at = g_perf_want_at = 0;
  standin_reset();
  g_vr_start_ms = 0;
  g_dmem_marked = 0;
  g_looked = 0;
  g_quiet_ms = 0;
  free(g_mirror);
  g_mirror = NULL;
  free(g_slots);
  g_slots = NULL;
  g_nslots = g_cap = 0;
  g_npatched = 0;
  g_ntext = 0;
  g_eboot_end = 0;
  g_base = g_size = g_hdroff = 0;
  pt_tid = 0;
}

/* ---- when no thread is in game code: traps ----
 * Once the game has opened the PS VR setup dialog (if the agent wasn't in yet), its threads wait
 * in system calls and an attach doesn't catch one in game code. The eboot's import slots of
 * functions the game calls every frame, and of its first PS VR calls, are then pointed at
 * unmapped addresses and the game runs on: the first such call faults on its trap, which stops
 * that thread in user mode at a call boundary in game code, as the agent's mapping and boot
 * call need. Then every slot is put back, and each thread at a trap goes on to what its slot
 * now holds (the agent's hook, or the original function). */
/* Each thread at a trap goes on to what its slot holds now: the agent's hook once the agent is in
 * (so a game's first PS VR call, which may be the one that fired, is answered by the agent), the
 * original function before. */
static void move_off_traps(pid_t pid, const uint64_t *slot, const uint64_t *orig) {
  lwpid_t lwps[512];
  int n = pt_lwps(pid, lwps, 512);
  pid_t keep = pt_tid;
  for (int i = 0; i < n; i++) {
    struct reg r;
    int k;
    pt_tid = lwps[i];
    if (pt_getregs(pid, &r) == 0 && (k = trap_index(r.r_rip)) >= 0 && slot[k]) {
      uint64_t now = 0;
      if (pt_copyout(pid, slot[k], &now, 8) != 0 || trap_index(now) >= 0 || !now)
        now = orig[k];
      r.r_rip = now;
      pt_setregs(pid, &r);
    }
  }
  pt_tid = keep;
}

/* A thread that took a trap at the same time as the one that fired still has its SIGSEGV
 * queued; delivered after the detach, it would kill the game (rel4: the fault address a trap,
 * the thread long since moved on). Let the game run traced for a moment and drop every fault on
 * a trap page; other signals go through. Returns with the game stopped, ready to detach. */
static void drop_trap_faults(pid_t pid, const uint64_t *slot, const uint64_t *orig) {
  int pass = 0, stopping = 0;
  for (int round = 0; round < 64; round++) {
    pt_tid = 0;
    if (pt_continue(pid, pass) != 0)
      return;
    pass = 0;
    int st = 0;
    pid_t w = 0;
    for (int t = 0; !stopping && t < 200 && (w = waitpid(pid, &st, WNOHANG)) == 0; t++)
      usleep(1000);
    if (w == 0) { /* quiet for 200 ms: stop it to detach */
      kill(pid, SIGSTOP);
      stopping = 1;
      w = waitpid(pid, &st, 0);
    }
    if (w != pid || !WIFSTOPPED(st))
      return;
    int sig = WSTOPSIG(st);
    uint64_t addr = 0;
    if (sig == SIGSEGV && pt_event_siginfo(pid, &addr) == SIGSEGV && trap_index(addr) >= 0) {
      say("trap: dropped a queued fault on the %s trap", k_trap_nids[trap_index(addr)]);
      move_off_traps(pid, slot, orig);
      continue;
    }
    if (sig == SIGSTOP) {
      if (stopping)
        return;
      continue; /* the system's own stops */
    }
    pass = sig;
  }
}

/* Puts back the slots that still hold their trap. One the dynamic linker filled in meanwhile (its
 * module loaded while the traps were armed) is left as it is: the value saved when arming is the
 * "not resolved" stub then, and writing it back crashes the game (PRX_NOT_RESOLVED_FUNCTION). */
static void put_slots_back(pid_t pid, const uint64_t *slot, const uint64_t *orig, int stopped) {
  for (unsigned i = 0; i < NTRAPS; i++) {
    uint64_t now = 0, trap = TRAP_BASE + i * 0x1000;
    if (!slot[i])
      continue;
    if (stopped ? pt_copyout(pid, slot[i], &now, 8) != 0
                : kernel_proc_copyout(pid, slot[i], &now, 8) != 0)
      continue;
    if (now != trap)
      continue;
    if (stopped)
      pt_copyin(pid, &orig[i], slot[i], 8);
    else
      kernel_proc_copyin(pid, &orig[i], slot[i], 8);
  }
}

static uint64_t mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

/* How a wait for the game ended, as the kernel said it: the old line printed the last stop's status
 * after a failed waitpid as if the game had ended with it (report 82: "status 0x57f", a SIGTRAP
 * stop). */
/* What the relay loop (serve) is doing, for the watchdog: RESIDENT EVIL 7 418 (9.00) asked for a re-patch after
 * LoadModule(0xd7) and agent.log ended there, with no "re-patch done", no "game gone" and no kernel lines: the
 * payload stopped relaying, or the console went down (log_write syncs each line). A step that takes 3 s says so. */
static const char *volatile g_step;
static volatile uint64_t g_step_ms;
static void step(const char *what) {
  g_step_ms = mono_ms();
  g_step = what;
}
static void *watchdog(void *unused) {
  (void)unused;
  const char *told = NULL;
  uint64_t told_at = 0, told_ms = 0;
  for (;;) {
    sleep(1);
    const char *s = g_step;
    const uint64_t at = g_step_ms, now = mono_ms();
    if (!s || now - at < 3000)
      continue;
    if (told == s && told_at == at && now - told_ms < 30000)
      continue;
    say("watchdog: the relay has been in \"%s\" for %.1f s: the agent's log waits until it comes back", s,
        (double)(now - at) / 1000.0);
    told = s, told_at = at, told_ms = now;
  }
  return NULL;
}

static void say_wait_end(const char *where, pid_t w, int st, int err) {
  if (w < 0)
    say("%s: waiting for the game failed (errno %d): it is no longer ours to wait for", where, err);
  else if (WIFEXITED(st))
    say("%s: game ended (exit code %d)", where, WEXITSTATUS(st));
  else if (WIFSIGNALED(st))
    say("%s: game ended (signal %d)", where, WTERMSIG(st));
  else
    say("%s: game ended (waitpid %d, status 0x%x)", where, (int)w, st);
}

/* The game is attached and stopped. 0 = agent loaded, -1 = no trap fired in 20 s or the load
 * failed, -3 = the game ended. Leaves the game stopped (unless it ended). */
static int inject_by_trap(pid_t pid) {
  uint64_t slot[NTRAPS], orig[NTRAPS];
  int armed = 0;
  for (unsigned i = 0; i < NTRAPS; i++) {
    uint64_t trap = TRAP_BASE + i * 0x1000;
    slot[i] = slot_of(k_trap_nids[i]);
    orig[i] = 0;
    if (!slot[i] || pt_copyout(pid, slot[i], &orig[i], 8) != 0 ||
        (g_unresolved && orig[i] == g_unresolved) || /* its module isn't loaded yet */
        pt_copyin(pid, &trap, slot[i], 8) != 0) {
      slot[i] = 0;
      continue;
    }
    armed++;
  }
  say("trap: %d import slots armed (unresolved stub 0x%lx)", armed, (long)g_unresolved);
  int sig = 0, hit = -1, st = 0;
  for (int waited = 0; hit < 0;) {
    pt_tid = 0;
    if (pt_continue(pid, sig) != 0)
      break;
    pid_t w = 0;
    for (; waited < 20000 && (w = waitpid(pid, &st, WNOHANG)) == 0; waited++)
      usleep(1000);
    if (w == 0) { /* nothing fired: stop the game again to put the slots back */
      say("trap: nothing fired in 20 s");
      kill(pid, SIGSTOP);
      for (int t = 0; t < 3000 && (w = waitpid(pid, &st, WNOHANG)) == 0; t++)
        usleep(1000);
      if (w == 0) { /* it can't be stopped: put the slots back without stopping it */
        put_slots_back(pid, slot, orig, 0);
        say("trap: the game didn't stop, slots put back");
        return -2;
      }
      break;
    }
    if (w != pid || !WIFSTOPPED(st)) {
      say_wait_end("trap", w, st, errno);
      return -3;
    }
    sig = WSTOPSIG(st);
    pt_tid = pt_event_lwp(pid);
    struct reg r;
    if (pt_tid > 0 && pt_getregs(pid, &r) == 0 && (hit = trap_index(r.r_rip)) >= 0) {
      say("trap: thread %d called %s", pt_tid, k_trap_nids[hit]);
      break;
    }
    if (sig == SIGSTOP) /* the system's own stops while the game starts */
      sig = 0;
  }
  put_slots_back(pid, slot, orig, 1);
  /* Every thread at a trap goes on to the real function before anything runs: left there, one
   * the agent's boot call lets run would fault again and again. */
  move_off_traps(pid, slot, orig);
  int rc = hit >= 0 ? load_agent(pid) : -1;
  move_off_traps(pid, slot, orig);
  drop_trap_faults(pid, slot, orig);
  pt_tid = 0;
  return rc;
}

/* Attach, stop the game on a thread that is
 * running game code, map the agent, hook. The register work must happen on a thread in game
 * code, not one blocked in a syscall: the kernel's restart path would overwrite what we set. */
/* Gets the agent in through the traps (inject_by_trap): the game is attached as soon as it can
 * be, and once its imports are bound the import slots of its first PS VR calls and of calls it
 * makes all the time point at unmapped pages; the first thread that makes one stops in game code
 * at a call boundary, where the agent is mapped and booted, and that call goes on into the
 * agent's hook. No thread is borrowed while the game is still loading its modules (its threads
 * then sit in the kernel's loader), and the agent is in before the game can open its "connect PS
 * VR" dialog, during which none of its threads can be stopped at all. */
/* The value an import slot holds while its module isn't loaded yet (g_unresolved): the "not
 * resolved" stub, the one value many slots share (a bound slot holds its own function). */

static int cmp_u64(const void *a, const void *b) {
  uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
  return x < y ? -1 : x > y;
}

static void find_unresolved(pid_t pid) {
  g_unresolved = 0;
  uint64_t *v = calloc(g_nslots ? g_nslots : 1, 8);
  int n = 0;
  if (!v)
    return;
  for (int k = 0; k < g_nslots; k++)
    if (kernel_proc_copyout(pid, g_slots[k].slot, &v[n], 8) == 0)
      n++;
  qsort(v, n, 8, cmp_u64);
  int best = 0;
  for (int i = 0, j; i < n; i = j) {
    for (j = i; j < n && v[j] == v[i]; j++)
      ;
    if (j - i > best && v[i])
      best = j - i, g_unresolved = v[i];
  }
  if (best < 4)
    g_unresolved = 0;
  free(v);
}

/* the game's own calls are bound: sceKernelUsleep's slot no longer holds the stub */
static int slots_bound(pid_t pid) {
  uint64_t v = 0, s = slot_of("1jfXLRVzisc"); /* sceKernelUsleep */
  if (!s)
    s = slot_of("4J2sUJmuHZQ"); /* sceKernelGetProcessTime */
  if (!s || pt_copyout(pid, s, &v, 8) != 0 || v < 0x100000000ull)
    return 0;
  find_unresolved(pid);
  return v != g_unresolved;
}

/* ---- before the game runs: its entry point ----
 * Many games size their memory pools to all the direct memory they have as soon as they start
 * (Squadrons, Moss), before any trap below can fire, and the PS VR2 buffers then find none. While
 * the game still loads its modules, a breakpoint goes on the eboot's entry point; the system
 * libraries are loaded and started when it is reached and no game code has run, so the agent goes
 * in there and takes its memory first. */
static uint64_t eboot_entry(void) {
  char path[96];
  uint8_t b[0x1000];
  snprintf(path, sizeof path, "/mnt/sandbox/pfsmnt/%s-app0-patch0-union/eboot.bin", g_title);
  int fd = open(path, O_RDONLY);
  if (fd < 0) {
    snprintf(path, sizeof path, "/mnt/sandbox/pfsmnt/%s-app0/eboot.bin", g_title);
    fd = open(path, O_RDONLY);
  }
  if (fd < 0)
    return 0;
  ssize_t n = read(fd, b, sizeof b);
  close(fd);
  size_t eo = 0;
  if (n >= 0x20 && *(uint32_t *)b == 0x1D3D154F) /* SELF: the ELF header follows its segment table */
    eo = 0x20 + 32 * (size_t)*(uint16_t *)&b[0x18];
  if (n < 0 || eo + 0x40 > (size_t)n || memcmp(b + eo, "\x7f" "ELF", 4) != 0)
    return 0;
  const Elf64_Ehdr *eh = (const Elf64_Ehdr *)(b + eo);
  uint64_t lo = ~0ull;
  for (int i = 0; i < eh->e_phnum; i++) {
    size_t po = eo + eh->e_phoff + (size_t)i * sizeof(Elf64_Phdr);
    if (po + sizeof(Elf64_Phdr) > (size_t)n)
      return 0;
    const Elf64_Phdr *ph = (const Elf64_Phdr *)(b + po);
    if (ph->p_type == PT_LOAD && ph->p_vaddr < lo)
      lo = ph->p_vaddr;
  }
  return lo == ~0ull ? 0 : EBOOT_BASE + eh->e_entry - lo;
}

/* Memory imports of every game module, trapped from the first attach: a game whose own malloc
 * (called by its libc while the modules start, before the entry point) takes all direct memory
 * stops on its first memory call instead (Squadrons). */
static const char *const k_mem_nids[] = {
    "pO96TwzOm5E", /* sceKernelGetDirectMemorySize */
    "C0f7TJcbfac", /* sceKernelAvailableDirectMemorySize */
    "rTXw65xmLIA", /* sceKernelAllocateDirectMemory */
    "B+vc2AO2Zrc", /* sceKernelAllocateMainDirectMemory */
    "L-Q3LEjIbgA", /* sceKernelMapDirectMemory */
    "NcaWUxfMNIQ", /* sceKernelMapNamedDirectMemory */
    "qCSfqDILlns", /* sceKernelMemoryPoolExpand: a pool takes direct memory too (Tetris Effect, UE4) */
};
#define MEM_TRAP_BASE 0x300000ull
#define MAX_MEM_TRAPS 64
static uint64_t g_mt_slot[MAX_MEM_TRAPS], g_mt_orig[MAX_MEM_TRAPS];
static const char *g_mt_nid[MAX_MEM_TRAPS];
static int g_nmt;

static int mem_trap_index(uint64_t rip) {
  if (rip < MEM_TRAP_BASE || (rip - MEM_TRAP_BASE) % 0x1000 ||
      (rip - MEM_TRAP_BASE) / 0x1000 >= (uint64_t)g_nmt)
    return -1;
  return (int)((rip - MEM_TRAP_BASE) / 0x1000);
}

static void arm_mem_traps(pid_t pid) {
  g_nmt = 0;
  for (int k = 0; k < g_nslots && g_nmt < MAX_MEM_TRAPS; k++) {
    unsigned i;
    for (i = 0; i < sizeof k_mem_nids / sizeof k_mem_nids[0]; i++)
      if (strcmp(g_slots[k].nid, k_mem_nids[i]) == 0)
        break;
    uint64_t orig = 0, trap = MEM_TRAP_BASE + (uint64_t)g_nmt * 0x1000;
    if (i == sizeof k_mem_nids / sizeof k_mem_nids[0] ||
        pt_copyout(pid, g_slots[k].slot, &orig, 8) != 0 || orig < 0x100000000ull ||
        (g_unresolved && orig == g_unresolved) || pt_copyin(pid, &trap, g_slots[k].slot, 8) != 0)
      continue;
    g_mt_slot[g_nmt] = g_slots[k].slot, g_mt_orig[g_nmt] = orig, g_mt_nid[g_nmt] = k_mem_nids[i];
    g_nmt++;
  }
}

/* sceCoredumpRegisterCoredumpHandler never returns while we trace the game: it starts the handler's thread and then
 * asks the kernel for it (mdbg_service 12) until the kernel stops answering EINTR, which it doesn't under a tracer.
 * Newer Unreal games sign their crash handler in right after their memory pool, from their own malloc, before the
 * entry point (Densha de GO 175 310 586, Wraith 522, Kill It With Fire 509: 20000 system calls in 41.6 s, and the
 * console closes a game that hasn't started by then); older ones do it in main (Creed, CUSA15302: the same pool, at
 * the entry point in 0.3 s). So that import is trapped too: the agent goes in at the call, and it runs untraced.
 * The slot is watched while the start is traced, as the game's libkernel binds its imports once more as it starts and
 * takes a trap set before that away (the memory calls' above are left as they are then: the entry point is next). */
#define HANDLER_NID "8zLSfEfW5AU"
static void watch_handler(pid_t pid) {
  for (int k = 0; k < g_nslots; k++) {
    uint64_t now = 0;
    if (strcmp(g_slots[k].nid, HANDLER_NID) != 0 || pt_copyout(pid, g_slots[k].slot, &now, 8) != 0 ||
        mem_trap_index(now) >= 0 || now < 0x100000000ull || (g_unresolved && now == g_unresolved))
      continue;
    int i = 0;
    while (i < g_nmt && g_mt_slot[i] != g_slots[k].slot)
      i++;
    if (i == MAX_MEM_TRAPS)
      return;
    uint64_t trap = MEM_TRAP_BASE + (uint64_t)i * 0x1000;
    if (pt_copyin(pid, &trap, g_slots[k].slot, 8) != 0)
      continue;
    g_mt_slot[i] = g_slots[k].slot, g_mt_orig[i] = now, g_mt_nid[i] = HANDLER_NID;
    if (i == g_nmt)
      g_nmt++;
  }
}
static void disarm_mem_traps(pid_t pid) {
  for (int i = 0; i < g_nmt; i++) {
    uint64_t now = 0;
    if (pt_copyout(pid, g_mt_slot[i], &now, 8) == 0 && mem_trap_index(now) == i)
      pt_copyin(pid, &g_mt_orig[i], g_mt_slot[i], 8);
  }
}

/* Every thread at a memory trap goes on to what its slot holds now (the agent's hook once it is
 * in, the original function before). */
static void move_off_mem_traps(pid_t pid) {
  lwpid_t lwps[512];
  int n = pt_lwps(pid, lwps, 512);
  pid_t keep = pt_tid;
  for (int i = 0; i < n; i++) {
    struct reg r;
    int k;
    pt_tid = lwps[i];
    if (pt_getregs(pid, &r) == 0 && (k = mem_trap_index(r.r_rip)) >= 0) {
      uint64_t now = 0;
      if (pt_copyout(pid, g_mt_slot[k], &now, 8) != 0 || mem_trap_index(now) >= 0 || !now)
        now = g_mt_orig[k];
      r.r_rip = now;
      pt_setregs(pid, &r);
    }
  }
  pt_tid = keep;
}

/* Which engine a game has, for the app: its page shows the Graphics settings that engine knows (app src/data/graphics.js). */
static void engine_note(int engine) {
  const char *now = engine == GX_UNREAL ? "unreal\n" : engine == GX_UNITY ? "unity\n" : "other\n";
  char path[160], was[16] = {0};
  snprintf(path, sizeof path, OUT_DIR "/titles/%s", g_title);
  mkdir(OUT_DIR "/titles", 0777);
  mkdir(path, 0777);
  snprintf(path, sizeof path, OUT_DIR "/titles/%s/engine.txt", g_title);
  FILE *f = fopen(path, "r");
  if (f) {
    if (!fgets(was, sizeof was, f))
      was[0] = 0;
    fclose(f);
  }
  if (strcmp(was, now) != 0 && (f = fopen(path, "w")) != NULL) {
    fputs(now, f);
    fclose(f);
  }
}

/* ---- what a Unity game's scripts have asked about VR (core/unity_calls.h) ---- */
static struct uc_call g_uc[UC_MAX];
static int g_uc_n;

static void unity_calls_find(const struct es_mem *m) {
  g_uc_n = uc_find(m, g_uc, UC_MAX);
  if (g_uc_n)
    say("unity: %d of the engine's VR, controller and system functions known by name", g_uc_n);
}

/* Every 10 s in the first 3 minutes, until VR frames run: a check that stops a game is over long before, and a game
 * that plays isn't slowed by it (the reads take up to a third of a second by the engine search's times, "looked through
 * 32 MB in 190 ms"). The script module's data is read in parts from outside, the game runs on. */
static void unity_calls_tick(pid_t pid, int ticks) {
  if (!g_uc_n || !g_il2cpp_base || g_vr_start_ms || ticks % 500 != 499 || ticks > 9000)
    return;
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, pid};
  size_t size = 0;
  if (sysctl(mib, 4, NULL, &size, NULL, 0) != 0 || !size)
    return;
  size = size * 4 / 3;
  uint8_t *buf = malloc(size);
  static uint64_t part[8192];
  if (buf && sysctl(mib, 4, buf, &size, NULL, 0) == 0) {
    uint64_t next = g_il2cpp_base, left = 64ull << 20; /* the module's segments follow each other from its base... */
    for (uint8_t *p = buf; p < buf + size;) {
      const struct kinfo_vmentry *e = (const struct kinfo_vmentry *)p;
      if (e->kve_structsize <= 0)
        break;
      p += e->kve_structsize;
      if (e->kve_start < next || e->kve_start - next > (2u << 20)) /* ...with at most a small gap */
        continue;
      next = e->kve_end;
      if (!(e->kve_protection & 2))
        continue;
      for (uint64_t at = e->kve_start; at < e->kve_end && left; at += sizeof part) {
        const uint64_t n = e->kve_end - at < sizeof part ? e->kve_end - at : sizeof part;
        if (kernel_proc_copyout(pid, at, part, n) != 0)
          break;
        uc_scan(g_uc, g_uc_n, part, n / 8);
        left -= left < n ? left : n;
      }
    }
    char line[400];
    while (uc_say(g_uc, g_uc_n, line, sizeof line))
      say("unity: the game's scripts have used: %s", line);
  }
  free(buf);
}

/* ---- the engines' frame rate and settings (core/engine_rate.h) ----
 * What the agent needs of the game's engine while it runs, and the one thing that has to change before it starts: the
 * frame sequence of Unreal's PS VR plugin, for a game whose page asks for 90 or 120 frames a second. */
static void engine_find(pid_t pid, const struct es_mem *m) {
  const uint64_t t0 = mono_ms();
  struct engine_in *in = &g_engine.in;
  const float rate = g_set.v[VRSET_RATE];
  in->size = sizeof *in;
  if (er_ue4_console(m, &in->con))
    say("engine: Unreal 4, its console variables through 0x%lx (find 0x%x, set 0x%x, %u uses agree)",
        (unsigned long)in->con.manager, in->con.find, in->con.set, in->con.seen);
  else
    memset(&in->con, 0, sizeof in->con);
  in->unity_change = er_unity_call(m, "UnityEngine.PS4.VR.PlayStationVR::ChangeOutputModeHMD");
  in->unity_rate = er_unity_call(m, "UnityEngine.PS4.VR.PlayStationVR::GetTargetFrameRate");
  if (in->unity_change)
    say("engine: Unity, its PlayStationVR.ChangeOutputModeHMD at 0x%lx", (unsigned long)in->unity_change);
  const int unity = in->con.manager ? 0 : er_unity_graphics(m, in);
  g_uc_n = 0;
  if (!in->con.manager)
    unity_calls_find(m);
  if (unity)
    say("engine: Unity's graphics settings: %d of %d%s", unity, GX_UNITY_N, in->unity_limits ? "" : ", its filtering as it is");
  const int engine = gx_engine(in);
  engine_note(engine);
  /* the settings that count from the start on are on trial from here */
  if (engine != GX_NONE && (g_set.v[VRSET_FILTERING] != 0 || (engine == GX_UNITY && g_set.v[VRSET_DRAWN] != 0)))
    vrf_on(&g_set);
  struct er_sequence s;
  const uint32_t want = rate >= 105 ? 120 : rate >= 45 ? 90 : 0;
  if (want && er_ue4_sequence(m, want == 120 ? ER_SEQ_120 : ER_SEQ_90, &s)) {
    uint8_t back[sizeof s.now];
    const int ok = kernel_proc_copyin(pid, s.now, s.at, s.len) == 0 && kernel_proc_copyout(pid, s.at, back, s.len) == 0 &&
                   !memcmp(back, s.now, s.len);
    if (ok)
      in->sequence = want;
    vrf_on(&g_set); /* on trial from here, not from the first VR frame: it changes how the game starts */
    say("engine: Unreal's PS VR plugin takes its native %u Hz mode (0x%lx, field 0x%x) -> %s", want, (unsigned long)s.at,
        s.field, ok ? "ok" : "FAILED");
  }
  say("engine: looked through %lu MB in %lu ms%s", (unsigned long)(m->size >> 20), (unsigned long)(mono_ms() - t0),
      want && !in->sequence && !in->unity_change ? "; no mode of its own for the frames asked for: by the clock alone" : "");
}

static void engine_settings(uint64_t lo) {
  const uint64_t va = agent_sym("g_engine_in");
  if (va)
    *(struct engine_in *)(g_mirror + va - lo) = g_engine.in;
}

/* ---- the engines' render size (research/06 5b) ----
 * A PS4 game draws its eyes at a size its engine sets, nothing in the PS VR API. Two engines carry
 * most PS VR games (Unity 73, UE4 67 of the 162 whose engine is known), and each keeps that size in
 * one place this finds in the game's code (core/engine_scan.h) while the game is held at its first
 * stop:
 *  - Unity: every call and tail jump to its SetRenderScale (the script setters jump) goes through
 *    three 13-byte padding slots that multiply the requested scale, up to 2.1 and never below the
 *    game's own (Beat Saber 1.4 x 1.5 = 2.1: 2016x2268 an eye, from 1344x1512). Only a game seen drawing
 *    a texture per eye gets it: the ones with both eyes in one texture died of it (core/unity_learn.h).
 *  - UE4 (off unless OUT_DIR/render.txt asks, "ue4 160"): the statics where its PS VR plugin keeps
 *    the address of r.ScreenPercentage's value go to the agent, which keeps that value at least
 *    there while the game runs (vr2.c). UE4 checks no memory first: Moss took 200 (3840x2160 from
 *    2592x1458) at 60 fps, then its graphics memory needed 282 MB more than the console had left and
 *    it stopped with a fatal error (11-07).
 * OUT_DIR/render.txt: "unity 1.25" / "unity_max 2.4" / "ue4 160" change them, "off" leaves every game at its own
 * size; profile flag 0x8000 does that for one title. */
static void engine_patch(pid_t pid) {
  static pid_t done = -1;
  if (done == pid)
    return;
  done = pid;
  memset(&g_engine, 0, sizeof g_engine);
  float unity = 1.5f, unity_max = 2.1f; /* the cap: core/engine_scan.h es_unity_stub_capped */
  unsigned ue4 = 0; /* UE4 runs out of memory: opt-in */
  FILE *f = fopen(OUT_DIR "/render.txt", "r");
  if (f) {
    char line[64];
    while (fgets(line, sizeof line, f)) {
      float v;
      if (!strncmp(line, "off", 3))
        unity = 1.0f, ue4 = 0;
      else if (sscanf(line, "unity_max %f", &v) == 1 && v >= 1.0f && v <= 4.0f)
        unity_max = v;
      else if (sscanf(line, "unity %f", &v) == 1 && v >= 1.0f && v <= 2.0f)
        unity = v;
      else if (sscanf(line, "ue4 %f", &v) == 1 && v >= 0 && v <= 300)
        ue4 = (unsigned)v;
    }
    fclose(f);
  }
  if (!g_eboot_end)
    find_eboot_text(pid);
  size_t size = g_eboot_end > EBOOT_BASE ? g_eboot_end - EBOOT_BASE : 0;
  uint8_t *b = size && size <= 0x20000000 ? malloc(size) : NULL;
  if (!b) {
    say("render size: no copy of the game's code (%zu bytes)", size);
    return;
  }
  for (size_t at = 0; at < size; at += 4 << 20) {
    size_t n = size - at < (4u << 20) ? size - at : 4u << 20;
    if (kernel_proc_copyout(pid, EBOOT_BASE + at, b + at, n) != 0) {
      say("render size: the game's code at 0x%lx can't be read", (unsigned long)(EBOOT_BASE + at));
      free(b);
      return;
    }
  }
  struct es_mem m = {b, EBOOT_BASE, size};
  engine_find(pid, &m);
  /* the player's own "Picture size" for this game (vr.ini `drawn`) comes before all of the above: Unity's through the
   * stub, Unreal's in the agent (graphics.c) */
  const float drawn = g_set.v[VRSET_DRAWN] >= 0.5f ? g_set.v[VRSET_DRAWN] : 0;
  if (drawn > 0) {
    unity = drawn, ue4 = 0;
    if (drawn > 1.5f)
      unity_max = 2.5f;
  }
  const uint32_t prof = profile_for(g_title);
  if (drawn <= 0 && (prof & UL_PROFILE_OWN_SIZE)) {
    say("render size: the game's own (profile 0x8000)");
    free(b);
    return;
  }
  g_engine.ue4_n = es_ue4_cvar_values(&m, "r.ScreenPercentage", g_engine.ue4_value, 4);
  if (g_engine.ue4_n && drawn > 0)
    say("render size: UE4, %d%% of its own, asked for on its page", (int)(drawn * 100 + 0.5f));
  else if (g_engine.ue4_n && !ue4)
    say("render size: UE4, its own size (render.txt \"ue4 160\" raises it; no memory check, it may stop a game)");
  if (g_engine.ue4_n && ue4) {
    g_engine.ue4_pct = ue4;
    g_engine.render_pct = ue4;
    say("render size: UE4, r.ScreenPercentage kept at least at %u (its value's address in %d statics, the first "
        "0x%lx)", ue4, g_engine.ue4_n, (unsigned long)g_engine.ue4_value[0]);
  }
  uint64_t fn, calls[8];
  int nc = es_unity_set_render_scale(&m, &fn, calls, 8);
  g_engine.unity = nc > 0;
  const int learnt = drawn > 0 || ul_raise(prof); /* core/unity_learn.h */
  if (nc && unity != 1.0f && !learnt) {
    say("render size: Unity, its own size (a game seen drawing a texture per eye gets %.2fx from its next start)", unity);
  } else if (nc && unity != 1.0f) {
    uint64_t caves[4] = {0}, factor = es_find_float(&m, unity);
    int ncave = es_caves(&m, 13, fn, caves, 4);
    if (!factor && ncave == 4 && kernel_proc_copyin(pid, &unity, caves[3], 4) == 0)
      factor = caves[3]; /* the game has no such number: in a padding slot of its own */
    if (ncave < 3 || !factor) {
      say("render size: Unity SetRenderScale at 0x%lx (%d calls), but %d of 3 padding slots or no %.2f (0x%lx) for "
          "the stub: its own size", (unsigned long)fn, nc, ncave, unity, (unsigned long)factor);
    } else {
      uint8_t stub[3][13], back[13];
      es_unity_stub_capped(stub, caves, fn, factor, unity_max, unity < 1);
      int ok = 1;
      for (int k = 2; ok && k >= 0; k--) /* the last first: a call reaches only finished slots */
        ok = kernel_proc_copyin(pid, stub[k], caves[k], 13) == 0 && kernel_proc_copyout(pid, caves[k], back, 13) == 0 &&
             !memcmp(stub[k], back, 13);
      for (int c = 0; ok && c < nc; c++) {
        int32_t rel = (int32_t)((int64_t)caves[0] - (int64_t)(calls[c] + 5)), got = 0;
        ok = kernel_proc_copyin(pid, &rel, calls[c] + 1, 4) == 0 &&
             kernel_proc_copyout(pid, calls[c] + 1, &got, 4) == 0 && got == rel;
      }
      say("render size: Unity SetRenderScale at 0x%lx: %d calls and jumps through a stub at 0x%lx/0x%lx/0x%lx that "
          "multiplies the scale by %.2f up to %.2f%s -> %s", (unsigned long)fn, nc,
          (unsigned long)caves[0], (unsigned long)caves[1], (unsigned long)caves[2], unity, unity_max,
          unity > 1 ? " (never below the game's own)" : "", ok ? "ok" : "FAILED");
      if (ok)
        g_engine.render_pct = (uint32_t)(unity * 100.0f + 0.5f), g_engine.unity_raised = drawn <= 0;
    }
  } else if (nc) {
    say("render size: Unity, its own scale (%s)", drawn > 0 ? "asked for on its page" : "render.txt");
  }
  if (!g_engine.ue4_n && !nc)
    say("render size: neither UE4's nor Unity's found: the game's own");
  free(b);
}

/* With OUT_DIR/dump_code present, the game's eboot and sce_module files are copied to
 * OUT_DIR/dump/<TITLEID>/ while it is held at the first attach (a game that dies early). */
static void copy_file(const char *from, const char *to) {
  int in = open(from, O_RDONLY), out = in < 0 ? -1 : open(to, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  static char buf[1 << 16];
  ssize_t n;
  while (out >= 0 && (n = read(in, buf, sizeof buf)) > 0)
    if (write(out, buf, (size_t)n) != n)
      break;
  if (in >= 0)
    close(in);
  if (out >= 0)
    close(out);
}

static void dump_code(void) {
  struct stat st;
  char app[96], dir[96], a[512], b[512];
  if (stat(OUT_DIR "/dump_code", &st) != 0)
    return;
  snprintf(app, sizeof app, "/mnt/sandbox/pfsmnt/%s-app0", g_title);
  snprintf(dir, sizeof dir, OUT_DIR "/dump/%s", g_title);
  mkdir(OUT_DIR "/dump", 0777);
  mkdir(dir, 0777);
  snprintf(a, sizeof a, "%s/eboot.bin", app);
  snprintf(b, sizeof b, "%s/eboot.bin", dir);
  copy_file(a, b);
  snprintf(a, sizeof a, "%s/sce_module", app);
  DIR *d = opendir(a);
  struct dirent *e;
  int n = 1;
  while (d && (e = readdir(d)) != NULL) {
    if (e->d_name[0] == '.')
      continue;
    snprintf(a, sizeof a, "%s/sce_module/%s", app, e->d_name);
    snprintf(b, sizeof b, "%s/%s", dir, e->d_name);
    copy_file(a, b);
    n++;
  }
  if (d)
    closedir(d);
  say("dump: %d code files of %s in %s", n, g_title, dir);
}

/* the game's mappings of 64 MB and more, with their names (what holds its memory) */
static void log_big_maps(pid_t pid) {
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, pid};
  size_t size = 0;
  if (sysctl(mib, 4, NULL, &size, NULL, 0) != 0 || !size)
    return;
  size = size * 4 / 3;
  uint8_t *buf = malloc(size);
  if (!buf || sysctl(mib, 4, buf, &size, NULL, 0) != 0) {
    free(buf);
    return;
  }
  for (uint8_t *p = buf; p < buf + size;) {
    struct kinfo_vmentry *e = (struct kinfo_vmentry *)p;
    if (e->kve_structsize <= 0)
      break;
    if (e->kve_end - e->kve_start >= (64ull << 20))
      say("map 0x%lx-0x%lx (%lu MB) prot 0x%x type %d off 0x%lx %s", (long)e->kve_start,
          (long)e->kve_end, (unsigned long)((e->kve_end - e->kve_start) >> 20), e->kve_protection,
          e->kve_type, (long)e->kve_offset, e->kve_path);
    p += e->kve_structsize;
  }
  free(buf);
}

/* The game's mappings from the agent's start to 4 MB past its end, said when they change (up to 12 listings):
 * the agent and TGOVR's reserve sit side by side with a gap between them that the game's own small mappings
 * fall into. Synth Riders (report 410) died in a PSN toolkit callback reading 0x2103f0138, through a structure
 * at 0x2103efd48 in that gap (agent 0x21001c000-0x2103cc000, reserve at 0x210400000) and past a mapping that
 * ended at 0x2103f0000, and nothing said whose mapping that was. */
static void log_maps_near(pid_t pid) {
  static int listings;
  static uint64_t last;
  if (listings >= 12 || !g_base)
    return;
  uint64_t lo = (uint64_t)g_base, hi = (uint64_t)g_base + g_size + (4ull << 20);
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, pid};
  size_t size = 0;
  if (sysctl(mib, 4, NULL, &size, NULL, 0) != 0 || !size)
    return;
  size = size * 4 / 3;
  uint8_t *buf = malloc(size);
  if (!buf || sysctl(mib, 4, buf, &size, NULL, 0) != 0) {
    free(buf);
    return;
  }
  uint64_t hash = 1469598103934665603ull;
  struct kinfo_vmentry *near[16];
  int n = 0;
  for (uint8_t *p = buf; p < buf + size;) {
    struct kinfo_vmentry *e = (struct kinfo_vmentry *)p;
    if (e->kve_structsize <= 0)
      break;
    if (e->kve_end > lo && e->kve_start < hi) {
      hash = (hash ^ e->kve_start) * 1099511628211ull;
      hash = (hash ^ e->kve_end) * 1099511628211ull;
      hash = (hash ^ (uint64_t)e->kve_protection) * 1099511628211ull;
      if (n < 16)
        near[n++] = e;
    }
    p += e->kve_structsize;
  }
  if (hash != last) {
    last = hash;
    listings++;
    say("maps near the agent (0x%lx-0x%lx, listing %d):", (long)lo, (long)hi, listings);
    for (int i = 0; i < n; i++)
      say("  0x%lx-0x%lx (%lu KB) prot 0x%x type %d %s", (long)near[i]->kve_start, (long)near[i]->kve_end,
          (unsigned long)((near[i]->kve_end - near[i]->kve_start) >> 10), near[i]->kve_protection,
          near[i]->kve_type, near[i]->kve_path);
  }
  free(buf);
}

/* Games size a pool or a budget from the free direct memory before their entry point, before the
 * agent can hold RESERVE_HIDE at the top of their range for the PS VR2 graphics driver (vr2.c):
 * Tetris Effect's UE4 allocator (from libc.prx's start) puts a pool over all of it, Farpoint's keeps
 * it as its budget, both asking up to sceKernelGetDirectMemorySize. Every such question is ioctl
 * 0xc0208016 on the game's dmem device with a block of start (found start out), end, alignment and
 * size (out), one kernel layout for every caller (libkernel 13.60 0x19ac8, 0x19b9c, 0x1b1f1...). So
 * at the question's entry, before the kernel reads the block, its end is pulled down to below the
 * hold: the answer is the one the game gets once the hold is in place, and its pool leaves the room
 * free. Only the block changes, no registers.
 *
 * The answer can't be edited instead. libkernel's ioctl stub is shared, so an exit stop can't tell
 * two of its calls apart by rip, and the question's own exit never came: what was read as its answer
 * (11-01, [0x12fff0000 0x20000000 0x150000000 0x100000000]) was the next call's block, PoolExpand's
 * (length, start, end, alignment as log2 << 24), and cutting 32 MB off "the size" there wrote
 * 0xfe000000 into its alignment, which is why Tetris aborted. Going in at the question and asking it
 * again (the replay) killed Tetris and Farpoint at launch the same way. */
#define SYS_IOCTL 54
#define DMEM_AVAILABLE 0xc0208016u
#define DMEM_POOL_EXPAND 0xc020a801u
#define DMEM_SIZE 0x4008800aul
#define HOLD_TOP 0x2000000ull /* agent vr2.c RESERVE_HIDE */
#define HOLD_HANDS 0x4000000ull /* agent vr2.c HAND_HOLD, below it while hand tracking is on */
static uint64_t g_hold = HOLD_TOP; /* this game's: HOLD_TOP, plus HOLD_HANDS with OUT_DIR/hands */

static int asks_available_dmem(const struct reg *r) {
  return r->r_rax == SYS_IOCTL && (uint32_t)r->r_rsi == DMEM_AVAILABLE;
}

/* The running PS4 game's direct memory size, asked as libkernel asks it for the game (13.60 0x17a78:
 * ioctl 0x4008800a on /dev/dmem<container>; PS4 games run in container 1). From a payload it gives
 * the game's own size (dmemq 11-01, WipEout: 0x144e00000, its 5198 MB). 0 if it can't be asked. */
static uint64_t game_dmem_size(void) {
  uint64_t size = 0;
  int fd = open("/dev/dmem1", O_RDWR);
  if (fd < 0)
    return 0;
  if (ioctl(fd, DMEM_SIZE, &size) != 0)
    size = 0;
  close(fd);
  return size;
}

/* the code at addr belongs to the game (is_game_module): the module mapped closest below it */
static int game_code_at(pid_t pid, uint64_t addr) {
  intptr_t proc = kernel_get_proc(pid);
  uint64_t obj = 0, best = 0;
  int game = 0;
  if (!proc || kernel_copyout(proc + 0x3e8, &obj, 8) != 0)
    return 0;
  for (int i = 0; obj && i < 400; i++) {
    uint8_t o[0x38];
    if (kernel_copyout(obj, o, sizeof o) != 0)
      return 0;
    uint64_t next = *(uint64_t *)&o[0], pathp = *(uint64_t *)&o[8];
    uint64_t handle = *(uint64_t *)&o[0x28], base = handle == 0 ? EBOOT_BASE : *(uint64_t *)&o[0x30];
    if (base <= addr && base >= best) {
      char path[256] = {0};
      if (pathp)
        kernel_copyout(pathp, path, sizeof path - 1);
      best = base, game = is_game_module(handle, path);
    }
    obj = next;
  }
  return game;
}

/* At a free direct memory question's entry: a search from the game's code that reaches into the
 * top HOLD_TOP of its range ends below it. A search that starts in the hold, and libkernel's own
 * questions as it starts, are left as they are. */
static void narrow_question(pid_t pid, const struct reg *r) {
  uint64_t q[2] = {0, 0}, caller = 0, top = 0, end;
  if (pt_copyout(pid, r->r_rdx, q, sizeof q) != 0 || pt_copyout(pid, r->r_rbp + 8, &caller, 8) != 0)
    return;
  const char *why = "not the game's code";
  if (game_code_at(pid, caller)) {
    top = game_dmem_size();
    why = !top ? "its size can't be read" : top <= 2 * g_hold || q[0] >= top - g_hold ||
          q[1] <= top - g_hold ? "it doesn't reach the top" : NULL;
  }
  if (why) {
    say("entry: direct memory question from 0x%lx (0x%lx-0x%lx), left as it is: %s", (long)caller,
        (long)q[0], (long)q[1], why);
    return;
  }
  end = top - g_hold;
  int rc = pt_copyin(pid, &end, r->r_rdx + 8, 8);
  say("entry: the game asks what direct memory is free (0x%lx-0x%lx, from 0x%lx): the search ends "
      "at 0x%lx, %lu MB below the top of its %lu MB, for the PS VR2 hold%s", (long)q[0], (long)q[1],
      (long)caller, (long)end, (unsigned long)(g_hold >> 20), (unsigned long)(top >> 20),
      rc == 0 ? "" : " (write failed)");
}

/* The game is attached and stopped, maybe before its entry point. 0 = agent loaded there (or at
 * the game's first memory call), 1 = neither came in wait_ms (use the traps), -1 = the load
 * failed, -3 = the game ended. */
#define BUSY_START_MS 60000 /* the entry wait for a game whose start-up is busy before its entry point */
#define BIG_POOL (1ull << 30)

/* Whether to keep tracing the game's system calls before its entry point, after one more (a pool expand of
 * pool_len bytes, or 0). Tracing is there for the free direct memory questions, and a traced call costs about
 * 2 ms here (Densha de GO: 20000 in 41.6 s, all of them its crash handler's, watch_handler above). The questions a
 * pool of gigabytes is sized from come before its expand, so after one the rest of the start runs untraced and the
 * entry breakpoint and the traps still catch it. */
static int entry_keep_tracing(unsigned syscalls, uint64_t pool_len) {
  return syscalls < 20000 && pool_len < BIG_POOL;
}

static int inject_at_entry(pid_t pid, int wait_ms) {
  struct stat hands_st;
  g_hold = HOLD_TOP + (stat(OUT_DIR "/hands", &hands_st) == 0 ? HOLD_HANDS : 0);
  uint64_t entry = eboot_entry();
  uint8_t orig = 0, bp = 0xcc;
  int have_bp = entry && pt_copyout(pid, entry, &orig, 1) == 0 && pt_copyin(pid, &bp, entry, 1) == 0;
  if (slots_bound(pid))
    arm_mem_traps(pid), watch_handler(pid);
  else
    g_nmt = 0;
  if (!have_bp && !g_nmt) {
    say("entry: no breakpoint possible (entry 0x%lx)", (long)entry);
    return 1;
  }
  say("entry: breakpoint at 0x%lx, %d memory imports trapped", have_bp ? (long)entry : 0L, g_nmt);
  int sig = 0, st = 0, hit = 0, hit_k = -1, tracing = have_bp;
  unsigned syscalls = 0;
  pid_t hit_tid = 0;
  uint64_t started = mono_ms();
  for (int waited = 0; !hit;) {
    pt_tid = 0;
    if ((tracing ? pt_to_sce(pid, sig) : pt_continue(pid, sig)) != 0)
      break;
    /* By the clock: usleep(100) lasts about a millisecond here, so the old count of wait_ms * 10
     * sleeps let 5 s run to about 50 (Densha de GO, report 82: 43 s from its pool expand). */
    pid_t w = 0;
    while ((w = waitpid(pid, &st, WNOHANG)) == 0 && mono_ms() - started < (uint64_t)wait_ms)
      usleep(100);
    /* waitpid's own errno: the say() below writes the log and left EPIPE (32) in it (Kill It With Fire 509,
     * Wraith 522 said "errno 32") */
    const int werr = errno;
    (void)waited;
    if (w == 0) {
      say("entry: not reached in %d ms (the game had started; %u system calls traced)", wait_ms,
          syscalls);
      kill(pid, SIGSTOP);
      for (int t = 0; t < 3000 && (w = waitpid(pid, &st, WNOHANG)) == 0; t++)
        usleep(1000);
      if (w == 0) /* Densha de GO 586: it only answered 69 s later, with its end */
        say("entry: the game doesn't stop either");
      break;
    }
    if (w != pid || !WIFSTOPPED(st)) {
      say("entry: %u system calls traced, %lu ms after the breakpoint", syscalls,
          (unsigned long)(mono_ms() - started));
      say_wait_end("entry", w, st, werr);
      return -3;
    }
    sig = WSTOPSIG(st);
    pt_tid = pt_event_lwp(pid);
    struct reg r;
    int k = -1;
    if (pt_tid <= 0 || pt_getregs(pid, &r) != 0) {
    } else if (sig == SIGTRAP && have_bp && r.r_rip == entry + 1) {
      r.r_rip = entry;
      hit = pt_setregs(pid, &r) == 0;
      if (hit)
        say("entry: thread %d at the entry point", pt_tid);
    } else if (sig == SIGSEGV && (k = mem_trap_index(r.r_rip)) >= 0) {
      hit = 1, hit_k = k, hit_tid = pt_tid;
      if (strcmp(g_mt_nid[k], HANDLER_NID) == 0)
        say("entry: thread %d signs in the game's crash handler before the entry point: in here, as that never ends "
            "while the game is traced", pt_tid);
      else
        say("entry: thread %d called %s before the entry point", pt_tid, g_mt_nid[k]);
    } else if (sig == SIGTRAP && tracing) {
      watch_handler(pid);
      if (!entry_keep_tracing(++syscalls, 0)) {
        tracing = 0;
        /* still busy before its entry point: its start-up just takes longer (Densha de GO, report 143) */
        if (wait_ms < BUSY_START_MS) {
          wait_ms = BUSY_START_MS;
          say("entry: 20000 system calls before the entry point: waiting up to %d ms for it", wait_ms);
        }
      } else if (r.r_rax == SYS_IOCTL && (uint32_t)r.r_rsi == DMEM_POOL_EXPAND) {
        uint64_t in[4] = {0, 0, 0, 0}, caller = 0;
        pt_copyout(pid, r.r_rdx, in, sizeof in);
        pt_copyout(pid, r.r_rbp + 8, &caller, 8);
        say("entry: pool expand from 0x%lx: length 0x%lx, from 0x%lx to 0x%lx, alignment 0x%x",
            (long)caller, (long)in[0], (long)in[1], (long)in[2], (unsigned)in[3]);
        /* A pool of gigabytes is set up page by page before the entry point (entry_keep_tracing) */
        if (!entry_keep_tracing(syscalls, in[0])) {
          tracing = 0;
          if (wait_ms < BUSY_START_MS)
            wait_ms = BUSY_START_MS;
          say("entry: a pool of %lu MB comes first: its set-up runs untraced, waiting up to %d ms for the entry "
              "point", (unsigned long)(in[0] >> 20), wait_ms);
        }
      } else if (asks_available_dmem(&r)) {
        narrow_question(pid, &r);
      }
    }
    if (hit || sig == SIGSTOP || sig == SIGTRAP)
      sig = 0;
  }
  if (have_bp)
    pt_copyin(pid, &orig, entry, 1);
  disarm_mem_traps(pid);
  move_off_mem_traps(pid);
  if (!hit) {
    g_nmt = 0;
    return 1;
  }
  if (read_game_imports(pid) < 0 || !slots_bound(pid)) {
    say("entry: imports not bound yet");
    g_nmt = 0;
    return 1;
  }
  log_big_maps(pid);
  find_eboot_text(pid);
  pt_tid = hit_tid ? hit_tid : pt_tid;
  int rc = load_agent(pid);
  struct reg r;
  uint64_t now = 0;
  for (int i = 0; i < g_nmt; i++) /* A7: was the real function when armed, a hook now? */
    if (pt_copyout(pid, g_mt_slot[i], &now, 8) == 0)
      say("entry: %s slot 0x%lx holds 0x%lx (armed over 0x%lx)", g_mt_nid[i], (long)g_mt_slot[i],
          (long)now, (long)g_mt_orig[i]);
  now = 0;
  if (hit_k >= 0 && pt_getregs(pid, &r) == 0 && pt_copyout(pid, g_mt_slot[hit_k], &now, 8) == 0 &&
      now >= 0x100000000ull) { /* the trapped call goes on into the agent's hook */
    r.r_rip = now;
    pt_setregs(pid, &r);
  }
  g_nmt = 0;
  pt_tid = 0;
  return rc == 0 ? 0 : -1;
}

/* Another payload's agent in the game (AstroBotVR2's, or a TGOVR agent nobody serves): the address its header is at, or
 * 0. The game's imports then lead into memory that is no module's, with the header (its first 8 bytes are the magic)
 * in the same block. Not hooked over: see ctl_open. */
#define ASTRO_MAGIC 0x00524f5254534100ull /* "\0ASTRO" and its version, in the low 7 bytes and the 8th */
#define OTHER_AGENT_MAX 0x800000ull /* ours is 3.8 MB, AstroBotVR2's less */
static uint64_t other_agent(pid_t pid) {
  uint64_t seen = 0;
  for (int k = 0; k < g_nslots; k++) {
    uint64_t v = 0, start = 0, end = 0;
    unsigned prot = 0;
    if (pt_copyout(pid, g_slots[k].slot, &v, 8) != 0 || v < 0x100000000ull || v >= 0x800000000ull ||
        (seen && v >= seen && v < seen + OTHER_AGENT_MAX) || pt_vm_entry_at(pid, v, &start, &end, &prot) != 0)
      continue;
    seen = start;
    static uint64_t page[0x4000 / 8];
    for (uint64_t at = start; at < start + OTHER_AGENT_MAX && pt_copyout(pid, at, page, sizeof page) == 0; at += sizeof page)
      for (size_t i = 0; i < sizeof page / 8; i++)
        if (page[i] == AGENT_MAGIC || (page[i] & 0x00ffffffffffffffull) == ASTRO_MAGIC)
          return at + i * 8;
  }
  return 0;
}

static int inject(pid_t pid) {
  int unstoppable = 0, entry_tried = 0;
  for (int tries = 0; tries < 400; tries++) {
    int st = 0;
    int a = pt_attach_timed(pid, 300, &st);
    if (a == -1) { /* not attachable yet (exec in progress) */
      usleep(5000);
      continue;
    }
    if (a == -2) { /* attached but it never stopped */
      pt_detach(pid, 0);
      if (++unstoppable >= 20) {
        say("attach: game %d can't be stopped (its PS VR dialog is up?)", pid);
        return -2;
      }
      usleep(20000);
      continue;
    }
    if (a == -3) {
      say("attach: game %d ended (status 0x%x)", pid, st);
      return -1;
    }
    /* The kernel links a PS4 game's modules before it runs any of its code, so the imports are
     * bound at the first attach while the entry point may be ahead: it gets a few seconds. */
    int bound = read_game_imports(pid) >= 0 && slots_bound(pid);
    if (!entry_tried && g_nslots > 0) {
      entry_tried = 1;
      lwpid_t lw[64];
      struct reg r0;
      int nl = pt_lwps(pid, lw, 64);
      pid_t keep = pt_tid;
      pt_tid = nl > 0 ? lw[nl - 1] : 0;
      if (nl > 0 && pt_getregs(pid, &r0) == 0)
        say("attach: try %d, %d threads, first at 0x%lx, imports %s", tries, nl, (long)r0.r_rip,
            bound ? "bound" : "not bound");
      pt_tid = keep;
      uint64_t other = other_agent(pid);
      if (other) {
        say("attach: another payload's agent is in this game already (its header at 0x%lx): left to it", (long)other);
        pt_detach(pid, 0);
        return -4;
      }
      dump_code();
      {
        char name[128], ver[16];
        title_name(g_title, name, sizeof name, ver, sizeof ver);
        keep_eboot(g_title, ver); /* for the game's reports: where in its code it crashed or stalled */
      }
      vr_settings_open(pid, g_title);
      engine_patch(pid); /* before the game runs: Unity sizes its eye pictures as it starts */
      int er = inject_at_entry(pid, bound ? 5000 : 30000);
      if (er == -3)
        return -1;
      if (er == 0) {
        astro_patch(pid); /* Astro Bot 1.00's changes, the game still stopped at its entry point */
        pt_detach(pid, 0);
        say("agent in at the entry point");
        return 0;
      }
      if (er == -1)
        return -1;
      pt_detach(pid, 0); /* only that ends the stops at system calls: the traps go on from a new attach */
      continue;
    }
    if (!bound) { /* still loading its modules */
      pt_detach(pid, 0);
      usleep(10000);
      continue;
    }
    if (!g_eboot_end)
      find_eboot_text(pid);
    int rc = inject_by_trap(pid);
    if (rc == -3)
      return -1;
    if (rc == -2) /* it stopped once but not again: the dialog came up */
      return -2;
    pt_detach(pid, 0);
    pt_tid = 0;
    if (rc == 0) {
      say("agent in through the traps (try %d)", tries);
      return 0;
    }
    usleep(20000);
  }
  say("no trap fired");
  return -1;
}

/* Checks (research/06): with OUT_DIR/peek.cmd holding "<address> <length>" (hex), that much of
 * the game's memory is copied to OUT_DIR/peek.bin and the command file becomes peek.done (its first
 * line the result). Read-only, on this thread, between the log relays, so the kernel R/W stays on
 * one thread (LESSONS). Compose's eye pictures and Hmd2's headset buffers are logged with their
 * addresses. */
static void peek(pid_t pid) {
  FILE *c = fopen(OUT_DIR "/peek.cmd", "r");
  if (!c)
    return;
  unsigned long long addr = 0, len = 0;
  int ok = fscanf(c, "%llx %llx", &addr, &len) == 2 && len > 0 && len <= (256ull << 20);
  fclose(c);
  FILE *o = ok ? fopen(OUT_DIR "/peek.bin", "wb") : NULL;
  static uint8_t buf[1 << 20];
  unsigned long long done = 0;
  while (o && done < len) {
    size_t n = len - done < sizeof buf ? (size_t)(len - done) : sizeof buf;
    if (kernel_proc_copyout(pid, addr + done, buf, n) != 0 || fwrite(buf, 1, n, o) != n)
      break;
    done += n;
  }
  if (o)
    fclose(o);
  rename(OUT_DIR "/peek.cmd", OUT_DIR "/peek.done");
  FILE *d = fopen(OUT_DIR "/peek.done", "a");
  if (d) {
    fprintf(d, "\n%s: %llu of %llu bytes at 0x%llx\n", done == len ? "copied" : "failed", done, len, addr);
    fclose(d);
  }
  say("peek: %llu of %llu bytes at 0x%llx", done, len, addr);
}

/* `text` within the n bytes at p (the payload SDK's libc has no memmem) */
static int has_text(const char *p, size_t n, const char *text) {
  const size_t k = strlen(text);
  for (size_t i = 0; i + k <= n; i++)
    if (p[i] == text[0] && !memcmp(p + i, text, k))
      return 1;
  return 0;
}

static int learnt_write(uint32_t v) {
  char path[96];
  mkdir(OUT_DIR "/learnt", 0777);
  snprintf(path, sizeof path, OUT_DIR "/learnt/%s", g_title);
  FILE *f = fopen(path, "w");
  if (!f)
    return 0;
  const int ok = fprintf(f, "%x\n", v) > 0;
  return fclose(f) == 0 && ok;
}

/* A Unity game that crashed with its render scale raised starts at its own next time (core/unity_learn.h). */
static void unity_learn(int crashed, uint64_t gone_ms) {
  if (!g_engine.unity_raised || !crashed)
    return;
  const uint32_t was = learnt_for(g_title), next = ul_next_profile(was, 1, 1, g_vr_start_ms);
  if (g_vr_start_ms)
    say("render size: the game crashed %.1f s after its first VR frame with Unity's scale raised",
        (double)(gone_ms - g_vr_start_ms) / 1000.0);
  if (!next)
    return;
  const int ok = learnt_write(next);
  say("render size: %s's next start keeps the game's own size (0x%x -> 0x%x%s)", g_title, was, next,
      ok ? "" : ", NOT written");
  if (ok)
    notify("Ghost VR: this game stopped while it drew at the sharper size. Start it again: it now runs at its own size.");
}

/* The agent saw how this Unity game draws its eyes (core/unity_learn.h): one texture each gets the raise next time. */
static void unity_eyes(int eyes) {
  const uint32_t was = learnt_for(g_title), next = ul_eyes_profile(was, eyes);
  if (next == was)
    return;
  const int ok = learnt_write(next);
  say("render size: Unity draws %s: %s from the next start (0x%x -> 0x%x%s)",
      eyes == UL_EYES_ONE ? "both eyes into one texture" : "a texture per eye",
      ul_raise(next) ? "sharper" : "its own size", was, next, ok ? "" : ", NOT written");
}

/* A game whose own blocks filled its whole range (the agent gave the PS VR2 hold back for them) puts the blocks that
 * fit in the extra segment first from its next start (core/dmem_learn.h: RE7 524/526/506). Written as soon as the
 * agent says so: such a game runs on without PS VR2, and the player closes it. */
static void dmem_learn(void) {
  const uint32_t was = profile_set_for(g_title), next = dl_next_profile(was, 1);
  if (!next)
    return;
  char path[96];
  snprintf(path, sizeof path, OUT_DIR "/profiles/%s", g_title);
  FILE *f = fopen(path, "w");
  if (f) {
    fprintf(f, "%x\n", next);
    fclose(f);
  }
  say("memory: %s's own blocks fill its whole direct memory: its next start puts them in the extra segment first "
      "(%s 0x%x -> 0x%x%s)", g_title, path, was, next, f ? "" : ", NOT written");
  if (f)
    notify("Ghost VR: this game needed all of its memory this time, so PS VR2 may find no room. Close it and start it "
           "again: its memory is now laid out to leave PS VR2 room.");
}

/* ---- a crashed game's memory (crash_look.c) ----
 * Every report's crash so far had the kernel's registers and nothing they point at. The game's process stays for a
 * while after the kernel's block: as the agent's log stops growing, the kernel log is read for one about this game,
 * 150 ms into the silence and then five times a second (once a second after 5 s: some games just say little). */
#define LOOK_MS 700 /* the look's own time: most games went 1 to 3 s after their last line */
static uint64_t g_look_at, g_look_until;

struct look_ctx {
  pid_t pid;
  intptr_t proc;
  unsigned asked;
};
/* A page at a time: where the SDK's kernel_proc_copyout goes by the page tables, a read over a page's end writes
 * past the buffer (its second piece is cut to the whole length, not to what is left; crt/kernel_procio.c). */
static int look_read(void *ctx, uint64_t at, void *out, size_t n) {
  const pid_t pid = ((struct look_ctx *)ctx)->pid;
  for (size_t done = 0; done < n;) {
    size_t k = 0x1000 - ((at + done) & 0xfff);
    if (k > n - done)
      k = n - done;
    if (kernel_proc_copyout(pid, (intptr_t)(at + done), (uint8_t *)out + done, k) != 0)
      return -1;
    done += k;
  }
  return 0;
}
static void look_emit(void *ctx, const char *line) {
  (void)ctx;
  say("%s", line);
}
static int look_late(void *ctx) {
  struct look_ctx *c = ctx;
  if (mono_ms() >= g_look_until || kill(c->pid, 0) != 0)
    return 1;
  if (c->asked++ % 32 == 0 && !game_alive(c->pid, c->proc)) /* a walk over the processes: not every time */
    g_look_until = 0;
  return !g_look_until;
}

static CrashMap *look_maps(pid_t pid, int *count) {
  *count = 0;
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, pid};
  size_t size = 0;
  if (sysctl(mib, 4, NULL, &size, NULL, 0) != 0 || !size)
    return NULL;
  size = size * 4 / 3;
  uint8_t *buf = malloc(size);
  if (!buf || sysctl(mib, 4, buf, &size, NULL, 0) != 0) {
    free(buf);
    return NULL;
  }
  int n = 0;
  for (uint8_t *p = buf; p < buf + size && ((struct kinfo_vmentry *)p)->kve_structsize > 0;
       p += ((struct kinfo_vmentry *)p)->kve_structsize)
    n++;
  CrashMap *maps = malloc((size_t)(n ? n : 1) * sizeof *maps);
  uint8_t *p = buf;
  for (int i = 0; maps && i < n; i++) {
    const struct kinfo_vmentry *e = (const struct kinfo_vmentry *)p;
    maps[i] = (CrashMap){e->kve_start, e->kve_end, (e->kve_protection & KVME_PROT_EXEC) != 0};
    p += e->kve_structsize;
  }
  free(buf);
  if (maps)
    *count = n;
  return maps;
}

static void crash_tick(pid_t pid, intptr_t proc, int grew) {
  const uint64_t now = mono_ms();
  if (grew || !g_quiet_ms) {
    g_quiet_ms = now;
    g_look_at = now + 150;
    return;
  }
  if (g_looked || now < g_look_at)
    return;
  g_look_at = now + (now - g_quiet_ms < 5000 ? 200 : 1000);
  size_t length;
  char *text = kernel_log(&length);
  if (!text)
    return;
  CrashRegs regs;
  const int crashed = crash_regs(text, length, pid, &regs);
  free(text);
  if (!crashed)
    return;
  g_looked = 1;
  step("a look at the crashed game");
  const uint64_t from = mono_ms();
  g_look_until = from + LOOK_MS;
  struct look_ctx ctx = {pid, proc, 0};
  int nmaps;
  CrashMap *maps = look_maps(pid, &nmaps);
  say("look: signal %d in the game's thread %s, %lu ms after its last line; what its memory holds (%d mappings):",
      regs.signal, regs.thread, (unsigned long)(now - g_quiet_ms), nmaps);
  const CrashSource source = {look_read, look_emit, look_late, &ctx, maps, nmaps};
  const int lines = maps ? crash_look(&regs, &source) : 0;
  say("look: %d lines in %lu ms", lines, (unsigned long)(mono_ms() - from));
  free(maps);
}

/* Relay the agent's log and serve its requests until the game ends (0) or a newer injector
 * asks this one to leave (1). */
static void vr_settings_tick(pid_t pid);
static void perf_tick(pid_t pid);
static int serve(pid_t pid, intptr_t proc, int adopted) {
  uint64_t shared = mirror_header()->shared;
  uint64_t rpos = 0;
  if (adopted) /* the previous payload already relayed its log */
    kernel_proc_copyout(pid, shared, &rpos, 8);
  static char ring[LOG_SIZE];
  for (int ticks = 0;; ticks++) {
    struct a_shared_head sh;
    step("reading the agent's state");
    if (!game_alive(pid, proc) || kernel_proc_copyout(pid, shared, &sh, sizeof sh) != 0) {
      g_step = NULL;
      say("game gone");
      return 0;
    }
    crash_tick(pid, proc, sh.log_wpos != rpos);
    if (sh.log_wpos != rpos) {
      if (sh.log_wpos - rpos > LOG_SIZE)
        rpos = sh.log_wpos - LOG_SIZE;
      uint64_t n = sh.log_wpos - rpos;
      /* struct agent_shared: log[] follows the 0x40-byte head */
      uint64_t start = rpos % LOG_SIZE, first = n < LOG_SIZE - start ? n : LOG_SIZE - start;
      kernel_proc_copyout(pid, shared + 0x40 + start, ring, first);
      if (n > first)
        kernel_proc_copyout(pid, shared + 0x40, ring + first, n - first);
      fwrite(ring, 1, n, stdout);
      fflush(stdout);
      log_write(ring, n);
      if (!g_vr_start_ms && has_text(ring, n, "VR frames start")) /* hmd.c's line */
        g_vr_start_ms = mono_ms();
      if (g_engine.unity && g_engine.unity_eyes != UL_EYES_ONE) { /* one texture seen once is that kind for good */
        const int eyes = ul_eyes(ring, n);
        if (eyes != UL_EYES_UNKNOWN && eyes != g_engine.unity_eyes)
          g_engine.unity_eyes = eyes, unity_eyes(eyes);
      }
      if (!g_dmem_marked && has_text(ring, n, DL_MARK)) /* vr2.c's line */
        g_dmem_marked = 1, dmem_learn();
      rpos = sh.log_wpos;
    }
    if (sh.cmd >= 2 && sh.cmd <= 12 && sh.cmd_seq != sh.cmd_ack) {
      static const char *const cmd_step[13] = {[2] = "late imports", [5] = "unbound imports", [6] = "an import override",
                                               [7] = "staging a library", [10] = "a hand model", [11] = "the cameras",
                                               [12] = "an import trace"};
      step(cmd_step[sh.cmd] ? cmd_step[sh.cmd] : "an agent command");
      if (sh.cmd == 2)
        say("resolved %d late imports", resolve_missing(pid));
      else if (sh.cmd == 5) {
        say("pointed %d unbound imports at the agent's stub",
            stub_unbound(pid, sh.cmd_arg, mirror_header()->unbound_stub));
        unmount_libs(0); /* the libraries are loaded */
      }
      else if (sh.cmd == 7)
        stage_lib(sh.cmd_arg[0], sh.cmd_arg[1]);
      else if (sh.cmd == 8) {
        FILE *f = fopen(OUT_DIR "/ipd", "w");
        if (f) {
          fprintf(f, "%u\n", (unsigned)sh.cmd_arg[0]);
          fclose(f);
        }
      }
      else if (sh.cmd == 9) {
        char msg[200] = {0};
        kernel_proc_copyout(pid, sh.cmd_arg[0], msg, sizeof msg - 1);
        notify("%s", msg);
      }
      else if (sh.cmd == 6) {
        char nid[16] = {0};
        kernel_proc_copyout(pid, sh.cmd_arg[1], nid, 15);
        int64_t slots = override_import(pid, sh.cmd_arg[0], nid, sh.cmd_arg[2], sh.cmd_arg[3]);
        kernel_proc_copyin(pid, &slots, shared + offsetof(struct a_shared_head, cmd_arg), 8);
      }
      else if (sh.cmd == 10)
        serve_model(pid, shared, sh.cmd_arg);
      else if (sh.cmd == 11)
        open_cameras(pid, shared, sh.cmd_arg[0]);
      else if (sh.cmd == 12) {
        char letters[8] = {0};
        kernel_proc_copyout(pid, sh.cmd_arg[1], letters, 7);
        int64_t got = trace_imports(pid, sh.cmd_arg[0], letters, sh.cmd_arg[2]);
        kernel_proc_copyin(pid, &got, shared + offsetof(struct a_shared_head, cmd_arg), 8);
      }
      kernel_proc_copyin(pid, &sh.cmd_seq, shared + offsetof(struct a_shared_head, cmd_ack), 4);
    }
    if (sh.repatch) {
      uint32_t zero = 0;
      step(sh.repatch == 2 ? "a re-patch with a rescan" : "a re-patch");
      repatch(pid, sh.repatch == 2);
      kernel_proc_copyin(pid, &zero, shared + offsetof(struct a_shared_head, repatch), 4);
    }
    if (ticks % 25 == 24) {
      step("the game's VR settings");
      vr_settings_tick(pid);
      step("the performance view");
      perf_tick(pid);
      step("peek");
      peek(pid);
      step("the maps near the agent");
      log_maps_near(pid);
      step("what the game's scripts have used");
      unity_calls_tick(pid, ticks);
      step("the VR2 record");
      if (!g_avrec_done && g_av_patched && ticks < 25 * 20)
        av_mark_vr2_record(pid);
      step("the periodic re-patch");
      repatch(pid, 0); /* the loader may bind the game's imports after the hooks went in */
      if (ctl_quit_requested()) {
        g_step = NULL;
        say("a newer injector took over");
        return 1;
      }
    }
    step("the stand-in headset");
    standin_loop(pid);
    g_step = NULL;
    usleep(sh.repatch ? 1000 : 20000);
  }
}

/* Resident: waits for a PS VR game (launched from the home screen or anywhere else), puts the agent
 * in as the game starts, serves it until the game ends, then waits for the next one. */
int main(void) {
  mkdir(OUT_DIR, 0777);
  mkdir(OUT_DIR "/profiles", 0777);
  g_logf = fopen(OUT_DIR "/agent.log", "a");
  {
    pthread_t wd;
    if (pthread_create(&wd, NULL, watchdog, NULL) == 0)
      pthread_detach(wd);
  }
  standin_server_start();
  unsigned fw = kernel_get_fw_version() >> 16;
  g_fw = fw_profile(fw);
  if (!g_fw || !g_fw->av[0].va) {
    /* Not supported yet, or the AV control service of this firmware is still missing: save
     * what a profile is made from, decrypted, so the player can send it over. */
    char dir[64];
    snprintf(dir, sizeof dir, OUT_DIR "/firmware-%x.%02x", fw >> 8, fw & 0xff);
    if (dump_firmware(dir, find_proc("SceSysAvControl.elf")) == 6)
      notify("TGOVR doesn't support firmware %x.%02x yet. Send the files in %s to theghostonline to get it added.",
             fw >> 8, fw & 0xff, dir);
    else
      notify("TGOVR doesn't support firmware %x.%02x yet, and its files couldn't all be saved. Details in " OUT_DIR "/agent.log.",
             fw >> 8, fw & 0xff);
    return 1;
  }
  say("firmware %s", g_fw->name);
  if (!g_fw->hand.name) {
    /* hand tracking is added per firmware from its libSceVrHand: save it once, and say so once */
    char dir[64];
    snprintf(dir, sizeof dir, OUT_DIR "/firmware-%x.%02x", fw >> 8, fw & 0xff);
    if (dump_hand(dir) == 0)
      notify("Hand tracking isn't on firmware %s yet. Send %s/libSceVrHand.sprx to theghostonline to get it added.",
             g_fw->name, dir);
  }
  if (prepare(OUT_DIR, g_fw) != 0 || load_gcn(OUT_DIR, &g_gcn, g_gcn_code, GCN_MAX_DWORDS) != 0) {
    notify("TGOVR: the PS VR2 files couldn't be built. Details in " OUT_DIR "/agent.log.");
    return 1;
  }
  g_ctl = ctl_open();
  /* Which TGOVR this is: FNV-1a of the agent it carries. The app compares it with its own (data/tgovr_build.json,
   * tools/tgovr_build.py): reports showed players on app 1.0.9 running a TGOVR from before 0.9.19 (L.A. Noire 391,
   * RE7 375, Blood & Truth 407), with crashes 0.9.19 had already fixed, and nothing in the log said so. */
  uint32_t build = 2166136261u;
  for (const uint8_t *p = agent_elf; p < agent_elf_end; p++)
    build = (build ^ *p) * 16777619u;
  say("resident, agent %ld bytes, build %08x%s", (long)(agent_elf_end - agent_elf), build,
      g_ctl < 0 ? " (control port busy)" : "");
  char tid[16];
  if (find_game(-1, tid) < 0) /* a re-send with a game open says nothing */
    notify("TGOVR is ready. Start a PS VR game.");
  pid_t done = -1;
  for (;;) {
    pid_t pid = find_game(done, tid);
    if (pid < 0) {
      tile_watch_tick();
      if (ctl_quit_requested()) {
        say("a newer injector took over");
        return 0;
      }
      usleep(5000);
      continue;
    }
    intptr_t proc = kernel_get_proc(pid);
    /* ps-patch-system's patch-server stops the game on every module it loads and walks and patches
     * its modules; when the PS VR2 libraries load it has taken the whole console down (10-19, 4
     * times). The game is left alone while it runs. */
    if (find_proc("patch-server.elf") >= 0) {
      notify("TGOVR: ps-patch-system (patch-server) is running. It crashes the console when the PS "
             "VR2 libraries load, so TGOVR stays out of this game. Stop it in Payload Manager and "
             "start the game again.");
      say("patch-server.elf is running: not injecting into pid %d", pid);
      done = pid;
      continue;
    }
    if (g_logf)
      fclose(g_logf);
    g_logf = fopen(OUT_DIR "/agent.log", "a");
    memcpy(g_title, tid, sizeof g_title);
    snprintf(g_title_dir, sizeof g_title_dir, OUT_DIR "/titles/%s", g_title);
    /* the build again at each game: the app's check (data/tgovr.js tgovrStale) reads only the log's end, and the
     * resident line is from the console's start, often megabytes back (724 ran 1.0.21's TGOVR on app 1.4.10 and the
     * app couldn't tell) */
    say("game pid %d (%s), agent %ld bytes, build %08x", pid, g_title, (long)(agent_elf_end - agent_elf), build);
    int adopted = adopt_agent(pid) == 0;
    if (!adopted) {
      find_sandbox();
      astro_before_mount(g_title); /* Astro Bot's scene copies into the overlay's folder first */
      mount_mods();
      mark_vr2_app(pid);
      int ir = inject(pid);
      if (ir != 0) {
        const int alive = game_alive(pid, proc);
        if (alive)
          notify(ir == -2 ? "TGOVR came too late: the game's PS VR screen was already up. Close "
                            "the game and start it again (TGOVR stays ready)."
                 : ir == -4 ? "AstroBotVR2 is running too and has this game. Take it out of Payload Manager and restart "
                              "the PS5: Ghost VR runs Astro Bot by itself."
                          : "TGOVR couldn't get into the game. Close it and start it again.");
        say("load failed (the game is %s)", alive ? "still running" : "gone");
        /* why it went before the agent was in: the kernel's lines, as at a game's end (Kill It With Fire 509 and
         * Wraith 522 went 44 s into their untraced 5215 MB pool set-up and nothing said why) */
        if (!alive) {
          usleep(500000);
          kernel_end_say(pid, g_title);
        }
        done = pid;
        reset_game_state();
        continue;
      }
      say("hooks live");
      FILE *st = fopen(OUT_DIR "/agent_state", "w");
      if (st) {
        fprintf(st, "%d 0x%lx 0x%lx 0x%lx\n", pid, (long)g_base, (long)g_hdroff, (long)g_size);
        fclose(st);
      }
    }
    patch_av_service();
    int quit = serve(pid, proc, adopted);
    restore_av_service();
    unmount_libs(1);
    unmount_mods();
    if (!quit) {
      /* why it went, from the kernel while its lines are still in the buffer (kernel_end.c) */
      const uint64_t gone_ms = mono_ms();
      int crashed = 0;
      usleep(500000);
      kernel_end_say_crash(pid, g_title, &crashed);
      if (crashed && !g_looked)
        say("look: the game's memory was gone before it could be read (%lu ms after its last line)",
            (unsigned long)(gone_ms - g_quiet_ms));
      unity_learn(crashed, gone_ms);
      vrf_over(&g_set, crashed);
    }
    done = pid;
    reset_game_state();
    if (quit)
      return 0;
  }
}

/* The Move controllers' angle the player set on the game's page (handangle.txt, degrees up): a turn about the
 * controller's own x for the agent's Move poses (vr.c g_move_tilt). */
static void move_settings(const char *tid, uint64_t lo) {
  uint64_t va = agent_sym("g_move_tilt");
  if (!va)
    return;
  float *t = (float *)(g_mirror + va - lo);
  double deg = clampd(title_setting(tid, "handangle.txt"), -30, 30), half = deg * 3.14159265358979 / 360.0;
  t[0] = (float)sin(half), t[1] = 0.0f, t[2] = 0.0f, t[3] = (float)cos(half);
  if (deg != 0)
    say("Move controllers: turned %+d degrees in the hand (the game's page: handangle.txt)", (int)deg);
}

/* The game's own VR settings (core/vrset.h: the picture and more, OUT_DIR/titles/<TITLEID>/vr.ini, from its page in
 * Ghost VR) into the agent's g_vrset before it starts, and again whenever the file changes while the game runs.
 * Until the page has written a vr.ini, its older sharpen.txt and fxaa.txt count. Settings a game crashed with in the
 * first SETTINGS_PROVEN_MS of its VR are left off at its next start (core/vrset_file.h). */
#define SETTINGS_PROVEN_MS 10000
static uint64_t g_set_since_ms; /* when the settings on trial reached the headset */
static uint32_t g_set_serial, g_set_asked;

/* Kept in the headset's menu: written as the game's vr.ini, which the next look at the file then puts on trial like any
 * other change. The game is the one that says what to write, so it is held to the table's ranges (vrf_save). */
static void vr_settings_kept(pid_t pid) {
  vrset_live a;
  if (!g_set_ask_at || kernel_proc_copyout(pid, g_set_ask_at, &a, sizeof a) != 0 || a.serial == g_set_asked || a.n != VRSET_N)
    return;
  g_set_asked = a.serial;
  for (int i = 0; i < VRSET_N; i++)
    if (!(a.v[i] >= vrset_defs[i].lo && a.v[i] <= vrset_defs[i].hi))
      a.v[i] = vrset_defs[i].def;
  say("settings: kept in the headset's menu%s", vrf_save(&g_set, a.v) == 0 ? "" : ", but not written: this run only");
}

/* read once a run, before the game's code is looked at (engine_find) */
static void vr_settings_open(pid_t pid, const char *tid) {
  static pid_t read_for;
  char dir[128];
  float old[VRSET_N];
  if (read_for == pid)
    return;
  read_for = pid;
  vrset_defaults(old);
  old[VRSET_SHARPEN] = vrset_clamp(VRSET_SHARPEN, (float)title_setting(tid, "sharpen.txt"));
  old[VRSET_SMOOTH] = vrset_clamp(VRSET_SMOOTH, (float)title_setting(tid, "fxaa.txt"));
  snprintf(dir, sizeof dir, OUT_DIR "/titles/%s", tid);
  vrf_open(&g_set, dir, VRSET_PS4, old);
}

static void vr_settings(uint64_t lo) {
  const uint64_t va = agent_sym("g_vrset");
  if (!va)
    return;
  vrset_live *l = (vrset_live *)(g_mirror + va - lo);
  memcpy(l->v, g_set.v, sizeof l->v);
  l->n = VRSET_N, l->serial = g_set_serial = 1;
  g_set_at = g_base + va - lo;
  const uint64_t ask = agent_sym("g_vrset_ask");
  g_set_ask_at = ask ? g_base + ask - lo : 0;
  g_set_asked = 0;
  g_set_since_ms = 0;
  const uint64_t buttons = agent_sym("g_buttons");
  memset(&g_btn, 0, sizeof g_btn);
  g_btn_at = buttons ? g_base + buttons - lo : 0;
  if (g_btn_at) {
    vrf_buttons(&g_set, &g_btn);
    g_btn_out.map = g_btn.map, g_btn_out.serial = 1;
    *(btn_live *)(g_mirror + buttons - lo) = g_btn_out;
  }
}

/* The app's switch for the performance view of every game (Settings): the file, and its first letter (core/perf.h). */
static uint32_t perf_everywhere(void) {
  char first = 0;
  FILE *f = fopen("/data/ghostvr/osd", "r");
  if (!f)
    return PRF_OFF;
  if (fread(&first, 1, 1, f) != 1)
    first = 0;
  fclose(f);
  return (uint32_t)prf_everywhere(1, first);
}

static void perf_settings(uint64_t lo) {
  const uint64_t in = agent_sym("g_perf_in"), want = agent_sym("g_perf_want");
  if (!in || !want)
    return;
  memset(&g_perf, 0, sizeof g_perf);
  g_perf.everywhere = perf_everywhere();
  *(prf_live *)(g_mirror + in - lo) = g_perf;
  g_perf_at = g_base + in - lo, g_perf_want_at = g_base + want - lo;
}

/* Twice a second while the game runs: the switch, and every 2 s the console's sensors, while they are on view. */
static void perf_tick(pid_t pid) {
  static unsigned n;
  uint32_t want = 0;
  if (!g_perf_at || n++ % 4)
    return;
  prf_live now = g_perf;
  now.everywhere = perf_everywhere();
  if (kernel_proc_copyout(pid, g_perf_want_at, &want, sizeof want) == 0 && want)
    sensors_read(&now.sense, n % 12 == 1 || !now.sense.watts);
  if (!memcmp(&now, &g_perf, sizeof now))
    return;
  g_perf = now;
  kernel_proc_copyin(pid, &g_perf, g_perf_at, sizeof g_perf);
}

/* twice a second while the game runs: a changed vr.ini into it, and the trial */
static void vr_settings_tick(pid_t pid) {
  if (!g_set_at)
    return;
  vr_settings_kept(pid);
  if (g_btn_at && vrf_buttons(&g_set, &g_btn)) {
    g_btn_out.map = g_btn.map, g_btn_out.serial++;
    kernel_proc_copyin(pid, &g_btn_out.map, g_btn_at + offsetof(btn_live, map), sizeof g_btn_out.map);
    kernel_proc_copyin(pid, &g_btn_out.serial, g_btn_at, sizeof g_btn_out.serial);
  }
  if (vrf_poll(&g_set)) {
    g_set_serial++, g_set_since_ms = 0;
    kernel_proc_copyin(pid, g_set.v, g_set_at + offsetof(vrset_live, v), sizeof g_set.v);
    kernel_proc_copyin(pid, &g_set_serial, g_set_at + offsetof(vrset_live, serial), sizeof g_set_serial);
  }
  if (!g_set.trial || !g_vr_start_ms)
    return;
  if (!g_set_since_ms) {
    g_set_since_ms = mono_ms();
    vrf_on(&g_set);
  } else if (mono_ms() - g_set_since_ms >= SETTINGS_PROVEN_MS) {
    vrf_proven(&g_set);
  }
}
