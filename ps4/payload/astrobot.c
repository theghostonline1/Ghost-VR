/* Astro Bot Rescue Mission (CUSA12392, version 1.00): AstroBotVR2's game-specific changes as a title
 * module of TGOVR, from Astro Bot's page in Ghost VR (the title folder OUT_DIR/titles/CUSA12392, its
 * extras.txt saying on). Ported from AstroBotVR2's payload (theghostonline/AstroBotVR2, main 1.1.11 with
 * pull request 24 by mtp: 8457d27), GPL-3.0-or-later like the rest; the resolution sizing is AstroQuest's
 * (bigmak94, GPL-2.0-or-later), as AstroBotVR2 credits it. Included by main.c, so it shares the injector's
 * state (g_mirror, g_base, say, the kernel access).
 *
 * Every change is checked against the stock build's bytes before it is written and only written while
 * the game is stopped at its entry point (astro_patch); a copy that isn't 1.00 (another region,
 * another version) gets none of it, the game then runs on TGOVR as every other PS VR game does.
 * The agent's half: ps4/agent/astro_*.c, told through its g_astro (struct a_astro below).
 *
 * The title folder's files (AstroBotVR2's names): extras.txt (on/off: the whole module, off by default),
 * framerate.txt (120, 90, 60), resolution.txt (1440-2400, off), budget.txt, steps.txt, gpuclock.txt,
 * aniso.txt (2-16), triggers.txt, triggerpad.txt, headbuzz.txt, frametimer.txt, lod.txt, shadows.txt,
 * shadowdistance.txt. SPDX-License-Identifier: GPL-3.0-or-later */
#define RELEASE 1 /* AstroBotVR2's test mode (test.txt) stays out */
#define ASTRO_TID "CUSA12392"
#define ASTRO_DIR OUT_DIR "/titles/" ASTRO_TID

/* the agent's g_astro (astro.c), written by its name */
struct a_astro {
  uint32_t on;         /* the module is in (1.00, extras on): the agent's astro hooks act */
  uint32_t frame_pace; /* AstroBotVR2's astro_hdr.frame_pace: 1 a frame a refresh, 2 not yet */
  uint32_t refresh_hz; /* 90, or 0 for 120 */
  uint32_t pads;       /* pad_options() */
  uint64_t game_base;  /* the eboot's image base */
};
_Static_assert(sizeof(struct a_astro) == 24, "agent astro settings ABI");
static struct a_astro *g_astro_mirror; /* in the agent's image before it goes in, NULL: not in */
static uint64_t g_astro_at;            /* the same in the game */

static uint64_t astro_mapbase(pid_t pid) {
  intptr_t proc = kernel_get_proc(pid);
  uint64_t obj = 0;
  if (!proc || kernel_copyout(proc + 0x3e8, &obj, 8) != 0)
    return 0;
  for (int i = 0; obj && i < 300; ++i) {
    uint64_t o[8];
    if (kernel_copyout(obj, o, sizeof o) != 0)
      return 0;
    if (o[0x28 / 8] == 0) {
      uint64_t base = o[0x30 / 8];
      return base >= 0x10000 && (base >> 47) == 0 ? base : 0;
    }
    obj = o[0];
  }
  return 0;
}


static const uint8_t k_recentre_100[9] = {0x40, 0x0f, 0xb6, 0xc6, 0xff, 0xc0, 0x89, 0x07, 0xc3};

static double read_setting(const char *name);
static double clampd(double v, double lo, double hi);

/* The DualSense's triggers (the agent's pads.c reads the bits), both on unless a file says 0:
 *  - triggers.txt: `0` leaves the adaptive triggers alone;
 *  - triggerpad.txt: `0` keeps its triggers off the touchpad (R2 presses it, L2 pulls a finger
 *    back on it). */
#define PADS_NO_TRIGGERS 8u
#define PADS_TRIGGER_PAD 16u
/* hands.txt: `0` turns hand tracking off (hand.c reads this bit too) */
#define PADS_NO_HANDS 32u
/* The headset's motor (the agent's head.c): headbuzz.txt `0`/`off` leaves it alone; a number
 * 1..25 is a test: three pulses up to that level each time the headset is put on, and the
 * head's fields logged. */
#define PADS_NO_BUZZ 64u
#define PADS_BUZZ_TEST_SHIFT 24     /* bits 24..30 (0..25 used) */
#define OPT_NOTIFY_SIZE 0x80000000u /* in the same header word: not a controller option */

/* a line past a UTF-8 byte order mark, if any, and blanks */
static char *line_start(char *s) {
  if ((unsigned char)s[0] == 0xef && (unsigned char)s[1] == 0xbb && (unsigned char)s[2] == 0xbf)
    s += 3;
  while (*s == ' ' || *s == '\t')
    s++;
  return s;
}
/* a line saying off, from its start (line_start): 0 (0.0, 00 ...) or "off" */
static int line_says_off(char *s) {
  char *e;
  if (!strncasecmp(s, "off", 3))
    return 1;
  double v = strtod(s, &e);
  return e != s && v == 0;
}
/* a file saying off */
static int says_off(const char *name) {
  char path[256], line[32] = {0};
  snprintf(path, sizeof path, ASTRO_DIR "/%s", name);
  FILE *f = fopen(path, "r");
  if (!f)
    return 0;
  if (!fgets(line, sizeof line, f))
    line[0] = 0;
  fclose(f);
  return line_says_off(line_start(line));
}

static uint32_t pad_options(void) {
  uint32_t pads = 0;
  if (says_off("triggers.txt"))
    pads |= PADS_NO_TRIGGERS;
  if (!says_off("triggerpad.txt"))
    pads |= PADS_TRIGGER_PAD;
  /* hand tracking is Ghost VR's own setting for every game (OUT_DIR/hands) */
  if (says_off("headbuzz.txt"))
    pads |= PADS_NO_BUZZ;
  double buzz = clampd(read_setting("headbuzz.txt"), 0, 25);
  pads |= (uint32_t)(buzz + 0.5) << PADS_BUZZ_TEST_SHIFT;
  say("astro: adaptive triggers %s, the DualSense's triggers %s, the headset's motor %s",
      pads & PADS_NO_TRIGGERS ? "off" : "on",
      pads & PADS_TRIGGER_PAD ? "on the touchpad" : "as they are",
      pads & PADS_NO_BUZZ ? "off" : buzz >= 1 ? "with a test buzz (headbuzz.txt)" : "on");
  /* notifysize.txt saying 1: a notification at each change of the game's scene size (hooks.c
   * game_res_watch), to judge in the headset whether a change shows. Off without the file. */
  if (read_setting("notifysize.txt") > 0) {
    pads |= OPT_NOTIFY_SIZE;
    say("agent: a notification at each change of the scene size (notifysize.txt)");
  }
  return pads;
}

static uint64_t agent_sym(const char *name) {
  const Elf64_Ehdr *eh = (const Elf64_Ehdr *)agent_elf;
  const Elf64_Shdr *sh = (const Elf64_Shdr *)(agent_elf + eh->e_shoff);
  for (int i = 0; i < eh->e_shnum; i++) {
    if (sh[i].sh_type != SHT_SYMTAB)
      continue;
    const Elf64_Sym *sy = (const Elf64_Sym *)(agent_elf + sh[i].sh_offset);
    const char *str = (const char *)(agent_elf + sh[sh[i].sh_link].sh_offset);
    for (size_t j = 0; j < sh[i].sh_size / sizeof *sy; j++)
      if (strcmp(str + sy[j].st_name, name) == 0)
        return sy[j].st_value;
  }
  return 0;
}

/* aniso.txt: 2, 4, 8 or 16, anisotropic filtering of the game's textures (agent astro_aniso.c), through
 * the agent's g_filter_cfg (struct a_filter_cfg, main.c: its sharpening and FXAA are every game's,
 * filter_settings) */
#define ANISO_AT 0xef08c0 /* the game's setSamplers; 15 bytes of it replaced */
static uint64_t g_aniso_entry; /* aniso_entry in the game, 0: no anisotropic filtering */
static uint64_t g_aniso_back;  /* where the agent goes back to, as written into it */
static uint64_t g_aniso_ratio_at; /* g_filter_cfg.aniso in the game */
static uint32_t g_aniso_ratio;

/* into the agent's image before it goes into the game; anisotropic filtering stays off in it
 * until patch_aniso has put the jump in */
static void pictures_settings(uint64_t game_base, uint64_t lo) {
  g_aniso_entry = 0;
  uint64_t cfg_va = agent_sym("g_filter_cfg"), entry_va = agent_sym("aniso_entry");
  if (!cfg_va || !entry_va) {
    say("pictures: the agent has no g_filter_cfg or aniso_entry: no anisotropic filtering");
    return;
  }
  struct a_filter_cfg *c = (struct a_filter_cfg *)(g_mirror + cfg_va - lo);
  double a = read_setting("aniso.txt");
  g_aniso_ratio = a >= 16 ? 4 : a >= 8 ? 3 : a >= 4 ? 2 : a >= 2 ? 1 : 0;
  c->aniso = 0;
  c->aniso_back = g_aniso_back = game_base + ANISO_AT + 15;
  g_aniso_entry = g_aniso_ratio && game_base ? g_base + entry_va - lo : 0;
  g_aniso_ratio_at = g_base + cfg_va - lo + offsetof(struct a_filter_cfg, aniso);
  if (g_aniso_ratio)
    say("pictures: anisotropic filtering %dx asked for (aniso.txt; on only from the game's start)",
        1 << g_aniso_ratio);
}

/* The gadget in hand (agent pads.c): a jump to the agent's gadget_entry over the first 16 bytes of
 * the game's function that remakes the controller's gadget (0x5a3770, reached with the controller
 * object in rsi and the new type in it), so the agent sets the triggers' effects by the gadget in
 * hand (pads.c gadget_effects); without it the triggers keep fixed effects (the catapult's on the
 * left, the water cannon's on the right). */
#define GADGET_AT 0x5a3770
static uint64_t g_gadget_entry, g_gadget_back, g_gadget_hooked_at;
static void gadget_settings(uint64_t game_base, uint64_t lo) {
  g_gadget_entry = g_gadget_back = g_gadget_hooked_at = 0; /* none from a game before this one */
  uint64_t entry_va = agent_sym("gadget_entry"), back_va = agent_sym("g_gadget_back");
  if (!entry_va || !back_va || !game_base)
    return;
  g_gadget_back = game_base + GADGET_AT + 16;
  memcpy(g_mirror + back_va - lo, &g_gadget_back, 8);
  g_gadget_entry = g_base + entry_va - lo;
  uint64_t hooked_va = agent_sym("g_gadget_hooked");
  g_gadget_hooked_at = hooked_va ? g_base + hooked_va - lo : 0;
}
static void patch_gadget(pid_t pid) {
  uint64_t base = astro_mapbase(pid), cur[2] = {0, 0};
  if (!g_gadget_entry || !g_gadget_hooked_at || !base || base + GADGET_AT + 16 != g_gadget_back) {
    say("gadget: no hook (the agent lacks it or the game moved): the gadget in hand unknown");
    return;
  }
  static const uint64_t was[2] = {0x89485053e5894855ull, 0x00000180bb8b48f3ull};
  if (kernel_proc_copyout(pid, base + GADGET_AT, cur, 16) != 0 || cur[0] != was[0] ||
      cur[1] != was[1]) {
    say("gadget: 0x%x holds 0x%lx 0x%lx, not the stock build's: the gadget in hand unknown",
        GADGET_AT, (unsigned long)cur[0], (unsigned long)cur[1]);
    return;
  }
  /* the agent told first, then the jump put in: the game can't reach gadget_entry before the
   * agent knows; if the jump fails the flag goes back (left set, the triggers are free: the type
   * never set reads as no gadget) */
  uint32_t one = 1, zero = 0;
  if (kernel_proc_copyin(pid, &one, g_gadget_hooked_at, 4) != 0) {
    say("gadget: telling the agent failed: the gadget in hand unknown");
    return;
  }
  uint8_t now[16] = {0xff, 0x25, 0, 0, 0, 0}; /* jmp [rip+0]; the address; int3 int3 */
  memcpy(now + 6, &g_gadget_entry, 8);
  now[14] = now[15] = 0xcc;
  if (kernel_proc_copyin(pid, now, base + GADGET_AT, 16) != 0) {
    kernel_proc_copyin(pid, &zero, g_gadget_hooked_at, 4);
    say("gadget: writing the game failed: the gadget in hand unknown");
    return;
  }
  say("gadget: the game's gadget changes go through the agent (0x%lx)", (unsigned long)g_gadget_entry);
}

/* The player's head (agent head.c): jumps to the agent over the first bytes of two of the
 * game's VrPlayer methods, its update (0x9e90e0, `this` in rdi) and its damage handler
 * (0x9ee310, `this` in rdi, the event in rsi), and at the game's places where a headbutt, an
 * effect on the visor or a level's rumble shows, so the agent knows the live object and what
 * happens to it. Each site's 16 bytes are checked against the stock build's first. */
static struct head_site {
  const char *what;
  uint64_t at, back_off; /* where the jump goes, and where the agent's entry goes back */
  uint64_t was[2];       /* the stock bytes there */
  int len;               /* bytes replaced: 16 at a function's start, 14 inside one */
  const char *entry_sym, *back_sym;
  uint64_t entry, back;
} g_head_sites[] = {
    {"update", 0x9e90e0, 20, {0x56415741e5894855ull, 0xec81485354415541ull}, 16,
     "head_update_entry", "g_head_update_back", 0, 0},
    {"damage handler", 0x9ee310, 18, {0x56415741e5894855ull, 0x0100ec8148535441ull}, 16,
     "head_damage_entry", "g_head_damage_back", 0, 0},
#ifndef RELEASE
    /* the hunt (test.txt `mark`): the game's rumble request, its first 16 bytes redone by the
     * agent's entry, which logs the levels and the callers (push rbp; mov rbp,rsp; push rbx; sub
     * rsp,0x18; mov rbx,[rip+...]) */
    {"rumble request", 0xba46e0, 16, {0xec834853e5894855ull, 0x00ab47601d8b4818ull}, 14,
     "head_vib_entry", "g_head_vib_back", 0, 0},
#endif
    /* a breakable's VR-head contact handler (0x35da10), after its VrHeroAttackable check: the
     * visor on a sign or a breakable wall; 18 bytes redone by the agent's entry (movw
     * $0,-0x90(%rbp); xorl %eax,%eax; leaq 0x3210(%rbx),%rcx) */
    {"visor on a breakable", 0x35da54, 18, {0x00ffffff7085c766ull, 0x32108b8d48c03100ull}, 14,
     "head_break_entry", "g_head_break_back", 0, 0},
    /* the breakable's general attack handler's break path (0x35bf1c): a sign hit by the visor
     * comes this way (the attack's type 16); 20 bytes redone (xorl %eax,%eax; xchgw
     * %ax,0x3210(%rbx); leaq 0x3210(%rbx),%rax; movl 4(%r14),%ecx) */
    {"visor's attack on a breakable", 0x35bf1c, 20, {0x003210838766c031ull, 0x00003210838d4800ull}, 14,
     "head_break2_entry", "g_head_break2_back", 0, 0},
    /* the level's rumble action (0x941400): a sign or a crane hit by the visor fires it from a
     * Sensor aimed at the VR player; its first 15 bytes redone by the agent's entry (push rbp;
     * mov rbp,rsp; push r15, r14, r12, rbx; mov r12,[rdi+8]) */
    {"rumble action", 0x941400, 15, {0x56415741e5894855ull, 0xe808678b4c535441ull}, 14,
     "head_act_entry", "g_head_act_back", 0, 0},
    /* other things the head hits, at their VR-head contact handlers once the hit counts (agent
     * head.c: the cannonball's launch, the balloon's entry, the trigger set off, the inflatable
     * enemy's attack, the soccer enemy past its speed test, the TV's reaction starting) */
    {"cannonball header", 0x2064b3, 15, {0x9d8d480824748d4dull, 0x4cdf8948ffffff38ull}, 14,
     "head_ball_entry", "g_head_ball_back", 0, 0},
    {"balloon", 0x283150, 15, {0x2ef8c5404610fac5ull, 0xe9057600e8d3bf05ull}, 14,
     "head_balloon_entry", "g_head_balloon_back", 0, 0},
    {"head-tripped trigger", 0x58ddbb, 15, {0x000032508311f8c5ull, 0x4800002f70c38148ull}, 14,
     "head_trig_entry", "g_head_trig_back", 0, 0},
    {"inflatable enemy", 0x6696c9, 15, {0x00000000a045c748ull, 0xc600000000a845c7ull}, 14,
     "head_inflate_entry", "g_head_inflate_back", 0, 0},
    {"soccer enemy header", 0x84c5f5, 16, {0x4800002af8878b49ull, 0x000001ab840fc085ull}, 14,
     "head_soccer_entry", "g_head_soccer_back", 0, 0},
    {"TV touch", 0x7682c6, 15, {0xbe00001e30c68149ull, 0xe8f7894c00000002ull}, 14,
     "head_tv_entry", "g_head_tv_back", 0, 0},
    /* the visor's attack (the VR player's 0x9eb670 sends an attack of type 16, VrHeadbutt, to
     * what the visor hits, at 0x9ec17a): 16 bytes before the call redone (vmovups (%rax),%xmm0;
     * vmovups %xmm0,-0xa0(%rbp); movq (%r13),%rax); r13 the object hit */
    {"visor attack", 0x9ec16a, 16, {0x8511f8c50010f8c5ull, 0x00458b49ffffff60ull}, 14,
     "head_visor_entry", "g_head_visor_back", 0, 0},
    /* a beach ball pushed by the head (its contact handler 0x721bf0), past its state check; 16
     * bytes redone */
    {"beach ball", 0x721c23, 16, {0xa87d8d4808478b48ull, 0x70408b48c8758d48ull}, 14,
     "head_beachball_entry", "g_head_beachball_back", 0, 0},
    /* the gadgets' moments (agent pads.c, the triggers): a star thrown, the slingshot let go
     * (two places), a bazooka missile fired, the hook rope's set-state */
    {"throwing star", 0x5de248, 14, {0x4900001750868d49ull, 0xbb80000016a0c681ull}, 14,
     "trig_star_entry", "g_trig_star_back", 0, 0},
    {"slingshot release", 0x4375bf, 19, {0x01000000cc87c641ull, 0x00000000d487c741ull}, 14,
     "trig_sling1_entry", "g_trig_sling1_back", 0, 0},
    {"slingshot lock-release", 0x43718b, 19, {0x01000000cc87c641ull, 0x00000000d487c741ull}, 14,
     "trig_sling2_entry", "g_trig_sling2_back", 0, 0},
    {"bazooka missile", 0x42e803, 14, {0x4c436348384b8b48ull, 0xff48304b2b48d231ull}, 14,
     "trig_missile_entry", "g_trig_missile_back", 0, 0},
    {"hook rope state", 0x67d2a0, 16, {0x56415741e5894855ull, 0xf78941fe89495053ull}, 16,
     "trig_rope_entry", "g_trig_rope_back", 0, 0},
    /* the game's general effect call: the visor's splats are played through it by name */
    {"effects", 0x719fe0, 14, {0x56415741e5894855ull, 0x8949cf8941535441ull}, 14,
     "head_fx_entry", "g_head_fx_back", 0, 0},
    /* the head's own visor effects (rain, water, electricity): the first 17 bytes are redone by
     * the agent, the lea among them with the address the injector gives (g_head_rq_vt) */
    {"visor effects", 0x9b4480, 17, {0x56415741e5894855ull, 0xc5357f058d485053ull}, 14,
     "head_hfx_entry", "g_head_hfx_back", 0, 0},
};
#define HEAD_SITES (int)(sizeof g_head_sites / sizeof g_head_sites[0])
static void head_settings(uint64_t game_base, uint64_t lo) {
  for (int i = 0; i < HEAD_SITES; i++) {
    struct head_site *h = &g_head_sites[i];
    uint64_t entry_va = agent_sym(h->entry_sym), back_va = agent_sym(h->back_sym);
    if (!entry_va || !back_va || !game_base)
      continue;
    h->back = game_base + h->at + h->back_off;
    memcpy(g_mirror + back_va - lo, &h->back, 8);
    h->entry = g_base + entry_va - lo;
  }
  /* the balloon's speed threshold and the soccer enemy's way out, absolute for the agent's entries */
  static const struct {
    const char *sym;
    uint64_t at;
  } abs_addrs[] = {{"g_head_balloon_thr", 0x111051c}, {"g_head_soccer_skip", 0x84c7b0}};
  for (size_t i = 0; i < sizeof abs_addrs / sizeof abs_addrs[0]; i++) {
    uint64_t va = agent_sym(abs_addrs[i].sym), v = game_base + abs_addrs[i].at;
    if (va && game_base)
      memcpy(g_mirror + va - lo, &v, 8);
  }
  uint64_t vt_va = agent_sym("g_head_rq_vt");
  if (vt_va && game_base) {
    uint64_t vt = game_base + 0x1607a10;
    memcpy(g_mirror + vt_va - lo, &vt, 8);
  }
}
#ifndef RELEASE
static void hunt_settings(uint64_t game_base, uint64_t lo) {
  uint64_t va = agent_sym("g_head_vib_guard"); /* the rumble request's rip-relative load, absolute */
  if (va && game_base) {
    uint64_t guard = game_base + 0x1658e50;
    memcpy(g_mirror + va - lo, &guard, 8);
  }
}
#endif
static void patch_head(pid_t pid) {
  uint64_t base = astro_mapbase(pid);
  /* the gadgets' moments only serve the triggers on the touchpad: with them off, stock code */
  uint32_t pads = g_astro_mirror ? g_astro_mirror->pads : PADS_NO_TRIGGERS;
  int trig = !(pads & PADS_NO_TRIGGERS) && (pads & PADS_TRIGGER_PAD);
  for (int i = 0; i < HEAD_SITES; i++) {
    struct head_site *h = &g_head_sites[i];
    uint64_t cur[2] = {0, 0};
    if (!trig && !strncmp(h->entry_sym, "trig_", 5))
      continue;
    if (!h->entry || !base || base + h->at + h->back_off != h->back) {
      say("head: no hook on the %s (the agent lacks it or the game moved)", h->what);
      continue;
    }
    if (kernel_proc_copyout(pid, base + h->at, cur, 16) != 0 || cur[0] != h->was[0] ||
        cur[1] != h->was[1]) {
      say("head: 0x%lx holds 0x%lx 0x%lx, not the stock build's: the %s not hooked",
          (unsigned long)h->at, (unsigned long)cur[0], (unsigned long)cur[1], h->what);
      continue;
    }
    uint8_t now[16] = {0xff, 0x25, 0, 0, 0, 0}; /* jmp [rip+0]; the address; int3 int3 */
    memcpy(now + 6, &h->entry, 8);
    now[14] = now[15] = 0xcc;
    if (kernel_proc_copyin(pid, now, base + h->at, (size_t)h->len) != 0) {
      say("head: writing the game failed: the %s not hooked", h->what);
      continue;
    }
    say("head: the game's %s goes through the agent (0x%lx)", h->what,
        (unsigned long)h->entry);
  }
}

/* aniso.txt: a jump to the agent's aniso_entry over the start of the game's setSamplers (agent
 * aniso.c), at the entry point; the bytes are checked against the stock build's first */
static void patch_aniso(pid_t pid) {
  uint64_t base = astro_mapbase(pid), cur[2] = {0, 0};
  if (!g_aniso_entry || !base)
    return;
  if (base + ANISO_AT + 15 != g_aniso_back) { /* not where the agent was told it goes back to */
    say("aniso: the game moved (0x%lx, 0x%lx): off", (unsigned long)base,
        (unsigned long)g_aniso_back);
    return;
  }
  /* push rbp, r15, r14, r13, r12, rbx; movsxd r9, esi; test ecx, ecx; (je) */
  static const uint64_t was[2] = {0x4155415641574155ull, 0x0fc985ce634c5354ull};
  if (kernel_proc_copyout(pid, base + ANISO_AT, cur, 16) != 0 || cur[0] != was[0] ||
      cur[1] != was[1]) {
    say("aniso: 0x%x holds 0x%lx 0x%lx, not the stock build's: off", ANISO_AT,
        (unsigned long)cur[0], (unsigned long)cur[1]);
    return;
  }
  /* the ratio first (the agent's aniso.c reads it), then jmp [rip+0]; the address; int3; the je's
   * first byte as it was */
  uint8_t now[16] = {0xff, 0x25, 0, 0, 0, 0};
  memcpy(now + 6, &g_aniso_entry, 8);
  now[14] = 0xcc, now[15] = 0x0f;
  if (kernel_proc_copyin(pid, &g_aniso_ratio, g_aniso_ratio_at, 4) != 0 ||
      kernel_proc_copyin(pid, now, base + ANISO_AT, 16) != 0) {
    uint32_t off = 0;
    kernel_proc_copyin(pid, &off, g_aniso_ratio_at, 4);
    say("aniso: writing the game failed: off");
    return;
  }
  say("aniso: the game's samplers go through the agent (0x%lx)", (unsigned long)g_aniso_entry);
}

/* frametimer.txt saying 0: the game's own 3 ms frame timer kept at 120 fps (hooks.c) */
static void frame_timer_settings(uint64_t lo) {
  uint64_t va = agent_sym("g_frame_timer");
  if (!va)
    return;
  if (says_off("frametimer.txt")) {
    uint32_t off = 0;
    memcpy(g_mirror + va - lo, &off, 4);
    say("frame rate: the game's own 3 ms frame timer kept (frametimer.txt)");
  }
}


/* ---- the eyes' resolution (resolution.txt) ----
 * Astro Bot draws each eye's scene at one of four sizes (816x870, 960x1080, 1200x1280, 1440x1536;
 * its variable resolution moves between them) and hands six 1440x1536 eye textures over. PS VR2's
 * panels are 2000x2040, so the picture is stretched. With the title folder\'s resolution.txt giving a width
 * above 1440 ("1728", or "1728x1840": the height follows), every one of those sizes grows by the
 * same factor (rounded to eighths), the eye textures with the largest, and the memory they take
 * with them: the render targets' pool (200 MB), the smaller one beside it (10 MB) and the
 * graphics heap both come out of (872 MB), the pools by their pixels and a tenth more, the heap
 * by what they grow and 200 MB a factor of pixels more. "off" (or 0) leaves the stock sizes; without the
 * file RES_DEFAULT_WIDTH. Where each size is kept (a table of widths, one of heights, the switch
 * that makes the scene's targets, a table of pixel counts the game's own choice goes by, the eye
 * textures), the pools and the heap, and the sizing, are AstroQuest's (bigmak94, GPL-2.0-or-later:
 * src/core/known_title_builds.h, known_title.cpp), checked here in this build. Written only while
 * the game is stopped at its entry point, before it makes a render target, and only if every place
 * holds what the stock build has there. */
/* 2400 by default: the game's variable resolution, set for the refresh (patch_budget), steps it
 * down where a scene needs it (to 1600, the evenly spaced steps); on the console at 120 fps that
 * held 119.5+ fps with no frame lost, 2400 about 40 % of the time (runs nobuzz-a/b, 11-10).
 * 2000 matches the panels. */
#define RES_DEFAULT_WIDTH 2400
/* The most the game's memory took with PS VR2's buffers beside it in its own range: with a
 * graphics heap of 1295 MB (2000) and 1375 MB (80 MB more render targets) it ran, with 1487 MB
 * (192 MB more) it went down as a level came up, and with 1661 MB (2400) at the start. With PS
 * VR2's buffers in the container's extra segment (agent vr2.c, the reserve) and the game's
 * refused blocks served from the rest of it, the cap is what the GPU manages a frame: at 120 fps
 * the busy stages already take 6.8-7.5 of the 8.34 ms at 2000, so at 2400 the game steps down
 * there. The log's health line says what it costs. */
#define RES_MAX_WIDTH 2400
static const uint32_t k_res_sizes[7][2] = {{640, 360},  {1280, 720}, {1920, 1080}, {816, 870},
                                           {960, 1080}, {1200, 1280}, {1440, 1536}};
#define RES_WIDTHS 0x12da900   /* u32 [7] */
#define RES_HEIGHTS 0x12da920  /* u32 [7] */
#define RES_PIXELS 0x1645048   /* u64, 32 bytes apart */
static const uint32_t k_res_switch[4][2] = {/* levels 3..6: height, then width (u32 immediates) */
                                            {0xf2242f, 0xf22435},
                                            {0xf2240d, 0xf22413},
                                            {0xf22551, 0xf22557},
                                            {0xf2255f, 0xf22565}};
static const uint32_t k_res_eye[4] = {0xc3fad0, 0xc3fad5, 0xc3fb5c, 0xc3fb61}; /* w, h, w, h */
static const uint32_t k_res_target_pool[2] = {0xef8bf7, 0xef8c4d};             /* 200 MB */
static const uint32_t k_res_small_pool[3] = {0xf22194, 0xf221be, 0xf221dd};    /* 10 MB */
#define RES_HEAP 0x1269708 /* u64: 872 MB */
#define RES_TARGET_POOL 0xc800000u
#define RES_SMALL_POOL 0xa00000u
#define RES_HEAP_SIZE 0x36800000ull

struct res_change {
  uint32_t at;
  uint8_t bytes;
  uint64_t was, now;
};

static uint32_t res_eighths(double v) { return (uint32_t)(v / 8.0 + 0.5) * 8; }

/* The four sizes' share of the largest. The game's are 57, 67, 83 and 100 % of the width, so a
 * stage that doesn't quite fit at one size drops by 31 % of its pixels (2000 to 1664 at 2400's
 * third step). With the budget (patch_budget) they are evenly spaced instead, 67, 78, 89 and
 * 100 %: 1600, 1864, 2136 and 2400 at 2400, each step about 23 % of the pixels, reaching a
 * third further down than 75-100 % for the heaviest scenes (a worn session at 2400 repeated 102
 * of its 118 refreshes at 1800, the smallest of 1800, 2000, 2200, 2400). the title folder\'s steps.txt
 * saying "fine" gives those (17 % a step), "game" the game's. The game makes all four sizes'
 * targets at once (the list {3, 4, 5, 6} at 0x12ab6f0), so their sum is what the pool holds:
 * 2.84 times the largest's pixels evenly spaced, 3.10 fine, 2.46 the game's. Set by
 * patch_resolution, read by patch_budget (the floor, the lines). g_res_fine: 0 the game's. */
static const double k_res_steps[2][4] = {{2.0 / 3.0, 7.0 / 9.0, 8.0 / 9.0, 1.0},
                                         {0.75, 10.0 / 12.0, 11.0 / 12.0, 1.0}};
static int g_res_fine; /* 0 the game's, 1 evenly spaced, 2 fine */

/* every place the sizes are kept, with the stock build's value and the one for `factor` */
static int res_changes(double factor, uint64_t more, struct res_change *c, uint64_t *pools) {
  const uint64_t MB = 1ull << 20;
  int n = 0;
  uint32_t now[7][2];
  for (int l = 3; l <= 6; l++) {
    if (g_res_fine) {
      const double *k = k_res_steps[g_res_fine - 1];
      now[l][0] = res_eighths(k_res_sizes[6][0] * factor * k[l - 3]);
      now[l][1] = res_eighths(k_res_sizes[6][1] * factor * k[l - 3]);
    } else {
      now[l][0] = res_eighths(k_res_sizes[l][0] * factor);
      now[l][1] = res_eighths(k_res_sizes[l][1] * factor);
    }
    const uint32_t *was = k_res_sizes[l];
    c[n++] = (struct res_change){RES_WIDTHS + 4 * l, 4, was[0], now[l][0]};
    c[n++] = (struct res_change){RES_HEIGHTS + 4 * l, 4, was[1], now[l][1]};
    c[n++] = (struct res_change){k_res_switch[l - 3][0], 4, was[1], now[l][1]};
    c[n++] = (struct res_change){k_res_switch[l - 3][1], 4, was[0], now[l][0]};
    c[n++] = (struct res_change){RES_PIXELS + 32 * l, 8, (uint64_t)was[0] * was[1],
                                 (uint64_t)now[l][0] * now[l][1]};
  }
  for (int i = 0; i < 4; i++)
    c[n++] = (struct res_change){k_res_eye[i], 4, k_res_sizes[6][i % 2], now[6][i % 2]};
  /* what they take grows with their pixels, and some room besides */
  double px = factor * factor;
  uint64_t tp = ((uint64_t)(RES_TARGET_POOL * px * 1.1) + more + MB - 1) / MB * MB;
  uint64_t sp = ((uint64_t)(RES_SMALL_POOL * px * 1.1) + MB - 1) / MB * MB;
  uint64_t heap = RES_HEAP_SIZE + (tp - RES_TARGET_POOL) + (sp - RES_SMALL_POOL) +
                  (uint64_t)(200.0 * MB * (px - 1.0));
  heap = (heap + MB - 1) / MB * MB;
  for (int i = 0; i < 2; i++)
    c[n++] = (struct res_change){k_res_target_pool[i], 4, RES_TARGET_POOL, tp};
  for (int i = 0; i < 3; i++)
    c[n++] = (struct res_change){k_res_small_pool[i], 4, RES_SMALL_POOL, sp};
  c[n++] = (struct res_change){RES_HEAP, 8, RES_HEAP_SIZE, heap};
  pools[0] = tp, pools[1] = sp, pools[2] = heap;
  pools[3] = now[6][0], pools[4] = now[6][1], pools[5] = now[3][0], pools[6] = now[3][1];
  return n;
}

/* `more`: bytes the targets' pool (and the heap) take besides: larger shadow maps */
static void patch_resolution(pid_t pid, uint64_t more) {
  unsigned w = RES_DEFAULT_WIDTH;
  g_res_fine = 0; /* the game's steps unless set below (a game before this one may have set it) */
  FILE *f = fopen(ASTRO_DIR "/resolution.txt", "r");
  if (f) {
    char line[64] = {0};
    unsigned a = 0;
    if (fgets(line, sizeof line, f)) {
      char *s = line_start(line); /* past a byte order mark */
      if (line_says_off(s)) {
        fclose(f);
        say("resolution: stock, 1440x1536 (resolution.txt says off)");
        return;
      }
      if (sscanf(s, "%u", &a) == 1 && a >= 1440 && a <= RES_MAX_WIDTH)
        w = a;
      else
        say("resolution: resolution.txt is not a width from 1440 to %u; using %u", RES_MAX_WIDTH,
            w);
    }
    fclose(f);
  }
  if (w <= 1440) {
    say("resolution: stock, 1440x1536");
    return;
  }
  uint64_t base = astro_mapbase(pid);
  if (!base)
    return;
  { /* the finer steps go with the budget's lines (patch_budget): not with budget.txt off */
    char s[16] = {0};
    FILE *fs = fopen(ASTRO_DIR "/steps.txt", "r");
    if (fs) {
      if (!fgets(s, sizeof s, fs))
        s[0] = 0;
      fclose(fs);
    }
    const char *st = line_start(s); /* past a byte order mark */
    g_res_fine = !strncasecmp(st, "game", 4) || says_off("budget.txt") ? 0
                 : !strncasecmp(st, "fine", 4)                         ? 2
                                                                       : 1;
  }
  struct res_change c[48];
  uint64_t got[7];
  int n = res_changes(w / 1440.0, more, c, got);
  for (int i = 0; i < n; i++) {
    uint64_t cur = 0;
    if (kernel_proc_copyout(pid, base + c[i].at, &cur, c[i].bytes) != 0 || cur != c[i].was) {
      say("resolution: 0x%x holds 0x%lx, not the stock build's 0x%lx: stock 1440x1536", c[i].at,
          (unsigned long)cur, (unsigned long)c[i].was);
      g_res_fine = 0; /* the stock sizes: the budget's lines in the game's proportions */
      return;
    }
  }
  for (int i = 0; i < n; i++)
    kernel_proc_copyin(pid, &c[i].now, base + c[i].at, c[i].bytes);
  say("resolution: eyes at %lux%lu (stock 1440x1536), the smallest step %lux%lu (%s steps); "
      "render targets %lu MB, the small pool %lu MB, the graphics heap %lu MB (stock 200, 10, 872)",
      (unsigned long)got[3], (unsigned long)got[4], (unsigned long)got[5], (unsigned long)got[6],
      g_res_fine == 1 ? "evenly spaced" : g_res_fine == 2 ? "fine" : "the game's",
      (unsigned long)(got[0] >> 20), (unsigned long)(got[1] >> 20),
      (unsigned long)(got[2] >> 20));
}

/* ---- the resolution budget (budget.txt) ----
 * The game draws each eye's scene at one of four sizes (resolution.txt) and moves between them by
 * its own GPU times (its controller, 0xf308c0, called from the renderer every second frame): one
 * size down as soon as a frame's GPU time passes the size's threshold, one up once the next
 * size's predicted time (0.9 times the pixel ratio times the scene's time) has fitted the frame's
 * budget for 31 updates. The thresholds are two doubles for each size in its table of sizes
 * (0x1645040, 32 bytes a size: name, pixels (RES_PIXELS), the two): PS VR's 60 fps frame, 16.67 ms
 * at the largest size and 17.24 or 18.52 at the smaller ones, whatever the refresh; the budget is
 * 1000 (0x12b0420; 0x12b0438 for its on-screen readout) over its own frame rate (60, +0x18)
 * less the frame's time outside the scene. At 120 Hz a frame over 8.33 ms repeats a refresh but
 * never reaches 16.67 ms, so the game stays at its largest size. With the title folder\'s budget.txt giving
 * milliseconds (4 to 20), or without the file, the thresholds are scaled so the largest size's is
 * that (8.3 ms at 120 Hz, 11.0 at 90, 16.5 at the game's own 60; only 120 measured: on the
 * 13.5-minute recording 8.3 held 2000 or more a third more of the time than 8.0, with no more
 * repeated refreshes, 0.06 % against 0.07), the smaller sizes' in the game's own proportion or,
 * with the finer steps, the same. "off" keeps the
 * game's. Written at the entry point with the frame rate, each place checked for the stock bytes;
 * where PS VR2 refuses the 90 Hz mode and the agent goes back to 60 fps, the agent rescales them
 * for the longer frame (hooks.c game_time_stock). Pairs with lod.txt and shadows.txt: the game
 * then pays for more detail with its scene size where a scene needs it, not with repeated
 * refreshes. The agent logs each change of size with the game's own GPU times (hooks.c,
 * game_res_watch). */
#define BUDGET_120 8.3
#define BUDGET_90 11.0
#define BUDGET_60 16.5
#define BUDGET_MIN 4.0
#define BUDGET_MAX 20.0
/* The step up's own budget, under the step down's: the game climbs when the next size's predicted
 * frame fits this, and drops when the frame passes the threshold above. Both at 8.0-8.3 ms (run
 * budget4, 11-04) the game climbed and dropped twice a second through a whole stage, 624 changes
 * in four minutes and 14-38 repeated refreshes every 10 s where the game's own rules gave 0-1: a
 * prediction a few percent short of the real cost lands the frame between the two lines. The
 * game's own band is none (the climb at 1000 / 60 against 16.7, so it climbed and fell every
 * few seconds in a stage even by its own rules). That costs little, though: on a 13.5-minute
 * recording (rec7, 11-06) the game's own rules at 2000 changed size 172 times with 0.07 % of
 * refreshes repeated, while a climb budget of seven eighths of the line and a two-second hold
 * kept it at the smaller size three quarters of the time for the same 0.08 %. Here the climb
 * is the game's own, on its corrected clock and the finer steps: the climb line on the drop line
 * (8.3 ms at 120 Hz) and the next size predicted at 0.9 of its share of the pixels, but only
 * after two seconds of fitting (the hold below), which keeps the flapping the finer steps would
 * cause in check. On rec7: 2000 or more 55 % of the time (a steady 1995 or so), 357 changes,
 * 0.08 % of refreshes repeated (with the game's half second: 1207 changes, 0.24 %; with a climb
 * line at 15/16 of the drop line and 1.0: 42 %, 0.06 %); worn, the changes didn't show.
 * budget.txt's second number sets the climb line (2 to 20, at most the first), written as 60
 * times that where the game keeps 1000 (0x12b0420, and 0x12b0438 for its readout): the game
 * divides it by its own frame rate, 60 (its controller's +0x18), whatever it asks the output
 * for; its third the optimism (0.7 to 1.2), its fourth the hold (8 to 127 updates). */
#define BUDGET_UP_SHARE 1.0
#define BUDGET_UP_MIN 2.0
#define BUDGET_UP_MAX 20.0
#define BUDGET_OPTIMISM 0.9
/* ... and only once the prediction has fitted for this many of the game's updates in a row (one
 * every second frame; the game's 31, `cmp ecx, 0x1f` at 0xf309e5, half a second at 120 fps):
 * 120, two seconds. An imm8, sign-extended: 0x7f is the most it can hold. */
#define BUDGET_HOLD_AT 0xf309e7
#define BUDGET_HOLD_WAS 0x1f
#define BUDGET_HOLD 0x78
#if BUDGET_HOLD > 0x7f
#error "BUDGET_HOLD is an imm8 compared signed: 0x7f at most"
#endif
#define BUDGET_STOCK (1000.0 / 60.0)
#define RES_LEVELS 0x1645040
static const struct {
  uint32_t at;
  uint64_t was; /* the double's bits */
} k_budget_at[8] = {
    {RES_LEVELS + 32 * 3 + 0x10, 0x40313dcb08d3dcb1ull}, /* 17.24 ms: Hmd_816x870 */
    {RES_LEVELS + 32 * 3 + 0x18, 0x40313dcb08d3dcb1ull},
    {RES_LEVELS + 32 * 4 + 0x10, 0x403284bda12f684cull}, /* 18.52: Hmd_960x1080 */
    {RES_LEVELS + 32 * 4 + 0x18, 0x403284bda12f684cull},
    {RES_LEVELS + 32 * 5 + 0x10, 0x40313dcb08d3dcb1ull}, /* 17.24: Hmd_1200x1280 */
    {RES_LEVELS + 32 * 5 + 0x18, 0x40313dcb08d3dcb1ull},
    {RES_LEVELS + 32 * 6 + 0x10, 0x4030aaaaaaaaaaabull}, /* 16.67: Hmd_1440x1536 */
    {RES_LEVELS + 32 * 6 + 0x18, 0x40313dcb08d3dcb1ull}, /* 17.24: its second column */
};
static const uint32_t k_budget_stepup[2] = {0x12b0420, 0x12b0438};
#define BUDGET_STEPUP_WAS 0x408f400000000000ull /* 1000.0 */
/* The step up's optimism: the next size is predicted at 0.9 times the pixel ratio times the
 * scene's time (0x12b0418; 0x12b0430 for the readout). Measured at 2400 (run budget1, 11-04): the
 * scene cost 1.38 times as much for 1.44 times the pixels, close to 1.0; the 0.9 is kept
 * (BUDGET_OPTIMISM), with the two-second hold. */
static const uint32_t k_budget_margin[2] = {0x12b0418, 0x12b0430};
#define BUDGET_MARGIN_WAS 0x3feccccccccccccdull /* 0.9 */
/* BUDGET_OPTIMISM (0.9) by default; budget.txt's third number sets it */
/* The game's GPU clock. Its spans are GPU clock ticks (0xf902f0: end - start, >> 5, then times
 * 2^64 / 25: microseconds at the PS4's 800 MHz). On the PS5 the PS4-mode GPU ticks about 2.05
 * times as fast (runs budget2 and budget3, 11-04: the game's frame against the agent's, first
 * command buffer to GPU done, 2.00-2.10 in busy scenes), so every GPU time the game sees, and
 * its readout, read twice the real one: its 16.7 ms thresholds were an 8.1 ms budget at 120 Hz by
 * accident, and far too tight at 90. The multiplier (the imm64 at 0xf90314) is written for the
 * clock in the title folder\'s gpuclock.txt (MHz, 800 to 3000; 1640 without the file) with the budget. */
#define GPUCLOCK_AT 0xf90314
#define GPUCLOCK_WAS 0x0a3d70a3d70a3d71ull /* 2^64 / 25 */
#define GPUCLOCK_MHZ 1640.0
#define GPUCLOCK_MIN 800.0
#define GPUCLOCK_MAX 3000.0
/* How far down the game may step: one size below the scene's base (its controller's +0x2c, -1
 * where its mode is on, 0 otherwise: `mov edx/eax, -1` at four places, then cmov), two above.
 * A heavy stage at 2400 sat at 2000 with frames of 8 to 9 ms and the drop rule firing for nothing
 * (play-budget-lod2.log: four minutes at the floor, 2.6 % of refreshes repeated). With the budget
 * the floor is two sizes below (1664 at 2400, with the game's steps), and three with the finer
 * steps (1600 at 2400: every size), reached only while the size above is still over the line. */
static const uint32_t k_budget_floor[4] = {0x933, 0xc54, 0x1760, 0xbe4bbb}; /* the imm32s */
#define BUDGET_FLOOR_WAS 0xffffffffu
#define BUDGET_FLOOR 0xfffffffeu
#define BUDGET_FLOOR_FINE 0xfffffffdu

/* `fps`: what framerate.txt gave and the game runs at (60 where its changes were refused) */
static void patch_budget(pid_t pid, int fps) {
  double ms = fps == 90 ? BUDGET_90 : fps == 120 ? BUDGET_120 : BUDGET_60, up_ms = 0;
  double margin = BUDGET_OPTIMISM; /* budget.txt's third number */
  uint8_t hold_n = BUDGET_HOLD;
  char line[48] = {0};
  FILE *f = fopen(ASTRO_DIR "/budget.txt", "r");
  if (f) {
    if (!fgets(line, sizeof line, f))
      line[0] = 0;
    fclose(f);
    char *s = line_start(line); /* past a byte order mark: the numbers too */
    if (line_says_off(s)) {
      ms = 0;
    } else {
      char *rest = NULL;
      double v = strtod(s, &rest);
      if (v >= BUDGET_MIN && v <= BUDGET_MAX)
        ms = v;
      else
        say("budget: budget.txt is not off or milliseconds from %g to %g; using %g", BUDGET_MIN,
            BUDGET_MAX, ms);
      char *rest2 = NULL;
      double u = rest ? strtod(rest, &rest2) : 0;
      if (u >= BUDGET_UP_MIN && u <= BUDGET_UP_MAX)
        up_ms = u;
      else if (u != 0)
        say("budget: budget.txt's second number is not milliseconds from %g to %g; using %g",
            BUDGET_UP_MIN, BUDGET_UP_MAX, ms * BUDGET_UP_SHARE);
      char *rest3 = NULL;
      double m = rest2 && rest2 != rest ? strtod(rest2, &rest3) : 0;
      if (m >= 0.7 && m <= 1.2)
        margin = m;
      else if (m != 0)
        say("budget: budget.txt's third number is not a share from 0.7 to 1.2; using %g",
            BUDGET_OPTIMISM);
      /* the fourth: the game's updates (one every second frame) a climb waits for, 8 to 127 */
      double h = rest3 && rest3 != rest2 ? strtod(rest3, NULL) : 0;
      if (h >= 8 && h <= 0x7f)
        hold_n = (uint8_t)h;
      else if (h != 0)
        say("budget: budget.txt's fourth number is not updates from 8 to 127; using %u", hold_n);
    }
  }
  if (ms <= 0) {
    say("budget: the game's own (its scene size steps down above 16.7 ms of its GPU clock, which "
        "reads about double on a PS5)");
    return;
  }
  /* A climb line may reach the drop line (the game's own rules have it there, and with the
   * two-second hold that cost no more repeated refreshes on rec7); above it, it is kept at it.
   * Without one in budget.txt, BUDGET_UP_SHARE of it: the drop line itself. */
  if (up_ms > ms) {
    say("budget: the climb budget %.1f ms is kept at the drop line, %.1f", up_ms, ms);
    up_ms = ms;
  }
  if (up_ms <= 0)
    up_ms = ms * BUDGET_UP_SHARE;
  uint64_t base = astro_mapbase(pid);
  if (!base)
    return;
  uint64_t now[8], up, mg;
  memcpy(&mg, &margin, 8);
  double got[4];
  for (int i = 0; i < 8; i++) {
    double d;
    memcpy(&d, &k_budget_at[i].was, 8);
    /* the game's lines are looser at its smaller sizes (17.2-18.5 against 16.7): with the finer
     * steps every size gets the same line, so no size keeps frames over the refresh */
    d = g_res_fine ? ms : d * ms / BUDGET_STOCK;
    memcpy(&now[i], &d, 8);
    if (i % 2 == 0)
      got[i / 2] = d;
  }
  { /* run budget6: with 120 assumed the climb budget was 14 ms, a climb every two seconds */
    double d = up_ms * 60;
    memcpy(&up, &d, 8);
  }
  for (int i = 0; i < 8; i++) {
    uint64_t cur = 0;
    if (kernel_proc_copyout(pid, base + k_budget_at[i].at, &cur, 8) != 0 ||
        cur != k_budget_at[i].was) {
      say("budget: 0x%x holds 0x%lx, not the stock build's: the game's own", k_budget_at[i].at,
          (unsigned long)cur);
      return;
    }
  }
  double mhz = read_setting("gpuclock.txt");
  if (mhz != 0 && (mhz < GPUCLOCK_MIN || mhz > GPUCLOCK_MAX))
    say("budget: gpuclock.txt is not MHz from %g to %g; using %g", GPUCLOCK_MIN, GPUCLOCK_MAX,
        GPUCLOCK_MHZ);
  if (mhz < GPUCLOCK_MIN || mhz > GPUCLOCK_MAX)
    mhz = GPUCLOCK_MHZ;
  /* microseconds = ticks / 32 * clock / 2^64: clock = 2^64 * 32 / MHz */
  uint64_t clock = (uint64_t)(18446744073709551616.0 * 32.0 / mhz), cc = 0;
  if (kernel_proc_copyout(pid, base + GPUCLOCK_AT, &cc, 8) != 0 || cc != GPUCLOCK_WAS) {
    say("budget: 0x%x holds 0x%lx, not the stock build's: the game's own", GPUCLOCK_AT,
        (unsigned long)cc);
    return;
  }
  uint8_t hold = hold_n, ch = 0;
  if (kernel_proc_copyout(pid, base + BUDGET_HOLD_AT, &ch, 1) != 0 || ch != BUDGET_HOLD_WAS) {
    say("budget: 0x%x holds 0x%x, not the stock build's: the game's own", BUDGET_HOLD_AT, ch);
    return;
  }
  uint32_t floor = g_res_fine ? BUDGET_FLOOR_FINE : BUDGET_FLOOR;
  for (int i = 0; i < 4; i++) {
    uint32_t cf = 0;
    if (kernel_proc_copyout(pid, base + k_budget_floor[i], &cf, 4) != 0 || cf != BUDGET_FLOOR_WAS) {
      say("budget: 0x%x holds 0x%x, not the stock build's: the game's own", k_budget_floor[i], cf);
      return;
    }
  }
  for (int i = 0; i < 2; i++) {
    uint64_t cur = 0, cm = 0;
    if (kernel_proc_copyout(pid, base + k_budget_stepup[i], &cur, 8) != 0 ||
        cur != BUDGET_STEPUP_WAS) {
      say("budget: 0x%x holds 0x%lx, not the stock build's: the game's own", k_budget_stepup[i],
          (unsigned long)cur);
      return;
    }
    if (kernel_proc_copyout(pid, base + k_budget_margin[i], &cm, 8) != 0 ||
        cm != BUDGET_MARGIN_WAS) {
      say("budget: 0x%x holds 0x%lx, not the stock build's: the game's own", k_budget_margin[i],
          (unsigned long)cm);
      return;
    }
  }
  for (int i = 0; i < 8; i++)
    kernel_proc_copyin(pid, &now[i], base + k_budget_at[i].at, 8);
  for (int i = 0; i < 2; i++) {
    kernel_proc_copyin(pid, &up, base + k_budget_stepup[i], 8);
    kernel_proc_copyin(pid, &mg, base + k_budget_margin[i], 8);
  }
  kernel_proc_copyin(pid, &clock, base + GPUCLOCK_AT, 8);
  kernel_proc_copyin(pid, &hold, base + BUDGET_HOLD_AT, 1);
  for (int i = 0; i < 4; i++)
    kernel_proc_copyin(pid, &floor, base + k_budget_floor[i], 4);
  say("budget: the game steps its scene size down above %.1f ms of GPU a frame at its largest "
      "size (%.1f, %.1f and %.1f ms at the smaller ones), %s sizes below a scene's base at most, "
      "and back up once the next size, predicted at %.2f times its share of the pixels, has fitted "
      "%.2f ms less what the frame spends outside the scene for %u updates; its GPU clock %.0f MHz "
      "(budget.txt, gpuclock.txt)",
      got[3], got[2], got[1], got[0], g_res_fine ? "three" : "two", margin, up_ms, hold, mhz);
}

/* ---- 90 fps (framerate.txt) ----
 * The game draws a frame every two refreshes of its PS VR (60 fps, which the headset reprojects to
 * 120 Hz) and counts its time in sixtieths of a second. On PS5 its frames take about 11 ms: PS VR2
 * is put in its 90 Hz mode and each frame shown for one refresh (agent: vr2.c, hooks.c), so it
 * draws one for every refresh, and its time step follows what its frames take (agent: hooks.c),
 * as AstroQuest's PC version has it (bigmak94: known_title_builds.h, known_title.cpp,
 * "fps=full"). (At 120 Hz it managed about 82 fps, its frames shown for one refresh or two:
 * uneven.) Two changes of the game's then keep it as on the console, both as AstroQuest found them
 * in 1.00, and both doing exactly what the console does at 60 fps:
 *  - its physics take each step with the time step its bodies were sent with, and write the new
 *    one down after (the function that has the physics library take a step wrote it first, so a
 *    platform sent somewhere with one step was moved with the next one: collisions short of or
 *    beyond where they are drawn);
 *  - its soccer robots count their frames in the console's sixtieths (a constant of the game's)
 *    rather than with the time step (with a shorter one they change state before their animation
 *    ends, and the game's own check of that stops it).
 * Written at the entry point with the other changes, each place checked for the stock bytes; the
 * agent is told the pace only then (its header). the title folder\'s framerate.txt: 120 (the default: a
 * frame for every refresh at 120 Hz, see hooks.c's 120 fps section), 90, or 60 (the game as it
 * is). */
#define FPS_DEFAULT 120
/* 8 bytes of the game's code at `at`: the stock build's, and ours */
struct code_change {
  uint32_t at;
  uint64_t was, now;
};
/* All or none: every place checked for the stock bytes first. Back: n when all were written,
 * else the first place that differs (what it holds in *held). */
static unsigned patch_code(pid_t pid, uint64_t base, const struct code_change *c, unsigned n,
                           uint64_t *held) {
  for (unsigned i = 0; i < n; i++) {
    *held = 0;
    if (kernel_proc_copyout(pid, base + c[i].at, held, 8) != 0 || *held != c[i].was)
      return i;
  }
  for (unsigned i = 0; i < n; i++)
    kernel_proc_copyin(pid, &c[i].now, base + c[i].at, 8);
  return n;
}
static const struct code_change k_fps_changes[] = {
    /* the physics step (0xc2dea0): mov rdi, [rdi+0x20]; vmovss [rdi+0x2760], xmm0; jmp <step>
     * becomes mov rdi, [rdi+0x20]; vmovd eax, xmm0; push rax; push rdi; push rdi; call <step>;
     * pop rdi; pop rdi; pop rax; mov [rdi+0x2760], eax; ret */
    {0xc2dea0, 0x8711fac5207f8b48ull, 0xc07ef9c5207f8b48ull},
    {0xc2dea8, 0x0449bfe900002760ull, 0x000449c0e8575750ull},
    {0xc2deb0, 0x9090909090909000ull, 0x0027608789585f5full},
    {0xc2deb8, 0x9090909090909090ull, 0x909090909090c300ull},
    /* the soccer robots: the step from [rbp-0x2598] becomes the 1/60 at 0x10d1694 */
    {0x843133, 0xffffda688510fac5ull, 0x0088e5590510fac5ull},
    {0x8432d0, 0xffffda689559eac5ull, 0x0088e3bc1559eac5ull},
    {0x8438ea, 0xffffda688510fac5ull, 0x0088dda20510fac5ull},
    {0x8439d1, 0xffffda689559eac5ull, 0x0088dcbb1559eac5ull},
    {0x843a01, 0xffffda689559cac5ull, 0x0088dc8b1559cac5ull},
    {0x843a2b, 0xffffda689559eac5ull, 0x0088dc611559eac5ull},
};
#define FPS_NCHANGES (sizeof k_fps_changes / sizeof k_fps_changes[0])

/* ---- the water decals in both eyes ----
 * With PS VR2's lopsided eyes (tangents 1.84 out, 0.95 in) the water gun's puddles showed in the
 * left eye only (AstroQuest #18), right with any symmetric view. The decals' screen pass runs once
 * and clips its viewport to a rect projected with the CENTER view (0xf606f0.., the viewport set
 * at 0xf60edd), which cuts the right eye's side off. Its two constant loads swapped, the rect
 * starts as the whole target. Felt 2026-11-15: puddles in both eyes. (The frame pass also copies
 * the per-eye descriptions crossed, 0xfb7f8c/0xfb80e3; righting that changed nothing seen.) */
static const struct code_change k_view_changes[] = {
    {0xf606ab, 0x00341ecd0510f8c5ull, 0x00341edd0510f8c5ull}, /* vmovups 0x12a2580 -> 0x12a2590 */
    {0xf606ca, 0x00341ebe0d10f8c5ull, 0x00341eae0d10f8c5ull}, /* vmovups 0x12a2590 -> 0x12a2580 */
};
#define VIEW_NCHANGES (sizeof k_view_changes / sizeof k_view_changes[0])
static void patch_view_fix(pid_t pid) {
  uint64_t base = astro_mapbase(pid), held;
  if (!base)
    return;
  /* both or neither: one alone would leave the rect half swapped */
  unsigned bad = patch_code(pid, base, k_view_changes, VIEW_NCHANGES, &held);
  if (bad < VIEW_NCHANGES) {
    say("water decals: 0x%x holds 0x%lx, not the stock build's: left alone",
        k_view_changes[bad].at, (unsigned long)held);
    return;
  }
  say("water decals: drawn over each eye's whole view (not the centre view's)");
}

/* ---- particles in both eyes ----
 * Sprite particles (fire, smoke, the dust of a landing: 4-3 and 5-1 reported, sprites in most
 * stages) vanished toward the nose in each eye. Every shader gets a per-view block (PerStageView,
 * filled at 0xfbda80 and copied to the GPU at 0xfbec83) whose ProjNormalizedTopBottomLeftRight
 * (+0x170) holds each eye's sides the wrong way round: the left eye (x -0.034) has left -0.947,
 * right 1.842, where its view (its matrices, which draw the scene right) is -1.842 / 0.947. The
 * particles' shader drops sprites beyond those, so the narrow 0.947 cut the nose side. (A real
 * PS VR is near symmetric, 1.207 out and 1.181 in, which hid it.) At 0xfbeb72 the four are
 * gathered from the view's record (r14 = the record + 0x80): top +0x9c, bottom +0x98, left +0x90,
 * right +0x94, then divided by near (+0x80) and stored at 0xfbebd5. Gathered instead as top,
 * bottom, -right, -left: the eyes are built from the same out/in tangents, so each one's
 * mirrored sides are its own. Every view this fill makes is mirrored; the centre view (0) and
 * view 3 seen in 4-3 are symmetric, so they don't change. The same 50 bytes; the store at
 * 0xfbeb9c, which the one after the divide overwrites, is dropped. The sign mask is the game's
 * own (0x12a43b0, four 0x80000000, what 0xfbeb44 negates with). Every shader that reads these
 * values gets them right too, not only the particles' culling.
 * 2026-11-16: the same mirror made at the block's copy (a switch build) brought fire and dust
 * back in 4-3; this patch itself is still to be seen on the console. */
static const struct code_change k_particle_changes[] = {
    /* vmovss xmm1, [r14+0x94]; vinsertps xmm1, xmm1, [r14+0x90], 0x10;
     * vxorps xmm1, xmm1, [rip+0x2e5823] (0x12a43b0); vmovss xmm0, [r14+0x9c];
     * vinsertps xmm0, xmm0, [r14+0x98], 0x10; vmovlhps xmm0, xmm0, xmm1 (50 bytes; the last
     * entry's 6 bytes after them are the stock vbroadcastss at 0xfbeba4) */
    {0xfbeb72, 0x011c2584107a81c4ull, 0x0000948e107ac1c4ull},
    {0xfbeb7a, 0x2584217983c40000ull, 0x00908e2171c3c400ull},
    {0xfbeb82, 0x79c3c41000000118ull, 0x230d57f0c5100000ull},
    {0xfbeb8a, 0xc420000000908621ull, 0x86107ac1c4002e58ull},
    {0xfbeb92, 0x0001142584217983ull, 0x2179c3c40000009cull},
    {0xfbeb9a, 0x01708311f8c53000ull, 0xf8c5100000009886ull},
    {0xfbeba2, 0x808e1879c2c40000ull, 0x808e1879c2c4c116ull},
};
#define PARTICLE_NCHANGES (sizeof k_particle_changes / sizeof k_particle_changes[0])
static void patch_particles(pid_t pid) {
  uint64_t base = astro_mapbase(pid), held;
  if (!base)
    return;
  /* all or none: a part would run half the old instructions, half the new */
  unsigned bad = patch_code(pid, base, k_particle_changes, PARTICLE_NCHANGES, &held);
  if (bad < PARTICLE_NCHANGES) {
    say("particles: 0x%x holds 0x%lx, not the stock build's: left alone",
        k_particle_changes[bad].at, (unsigned long)held);
    return;
  }
  say("particles: each eye's own view extents (were the other eye's)");
}

static void patch_frame_rate(pid_t pid) {
  char line[32] = {0};
  int fps = FPS_DEFAULT;
  FILE *f = fopen(ASTRO_DIR "/framerate.txt", "r");
  if (f) {
    if (fgets(line, sizeof line, f))
      fps = atoi(line_start(line)); /* past a byte order mark */
    fclose(f);
  }
  if (fps == 60) {
    say("frame rate: 60 fps, reprojected to 120 Hz (framerate.txt)");
    patch_budget(pid, 60);
    return;
  }
  if (fps != 90 && fps != 120) {
    say("frame rate: framerate.txt is not 60, 90 or 120; using %d", FPS_DEFAULT);
    fps = FPS_DEFAULT;
  }
  uint64_t base = astro_mapbase(pid);
  if (!base || !g_base)
    return;
  uint64_t held;
  unsigned bad = patch_code(pid, base, k_fps_changes, FPS_NCHANGES, &held);
  if (bad < FPS_NCHANGES) {
    say("frame rate: 0x%x holds 0x%lx, not the stock build's: 60 fps", k_fps_changes[bad].at,
        (unsigned long)held);
    patch_budget(pid, 60);
    return;
  }
  uint32_t pace[2] = {1, fps == 90 ? 90u : 0u}; /* frame_pace, refresh_hz (0: 120) */
  kernel_proc_copyin(pid, pace, g_astro_at + offsetof(struct a_astro, frame_pace), 8);
  say("frame rate: a frame for every refresh of PS VR2 at %d Hz (up to %d fps), the game's time "
      "step following its frames", fps, fps);
  patch_budget(pid, fps);
}

/* ---- sharper shadows, more distant detail (shadows.txt, lod.txt) ----
 * What a scene draws is set by the game's scene parameter files (XML, the .spx files in
 * data/multi_platformer/spx), which it reads as it starts: default_hmd.spx for every scene drawn
 * for the headset, the others for what a level changes of it. Among them (AstroQuest, bigmak94:
 * known_title_scenes.h) the distances at which models change to coarser forms (<Distance0> to
 * <Distance2>, 15, 20 and 25 m for the headset; beyond <Distance3> nothing is drawn). With
 * the title folder\'s lod.txt giving a factor (1.5: the first three distances half as far again, the last
 * staying the game's; 0.1 to 4), the game's files are copied to OUT_DIR/libs/spx with those
 * distances changed, the libraries' mount (/astrobotvr2 in the game's sandbox) is kept while the
 * game runs, and the agent opens the copies when the game opens one of its own (hooks.c:
 * scene_copy). Nothing is mounted inside the game's own folders, and its files are not changed.
 *
 * The same files give the size of the sun's shadow maps (<DirShadowMapSize>: 2048 for the headset,
 * 1536 or 1024 in some scenes), but the game takes only "2048", "1536" and "1024" there: it makes
 * that setting a list of three (0x241cba), each a text and the size it stands for, and a file with
 * any other size keeps the game's. With the title folder\'s shadows.txt saying "3072" or "4096", the list's
 * last two entries are changed at the entry point (k_shadow_lists) and every scene's size in the
 * copies goes up with them: 1024 -> 1536, 1536 -> 2048, 2048 -> 3072 for 3072; 1024 -> 2048,
 * 1536 -> 3072, 2048 -> 4096 for 4096. The render targets' pool and the heap get room for the
 * larger maps (the game's own count of them isn't known): four of 3072 (80 MB; a heap of 1375 MB
 * at 2000 is one the game took), one of 4096 (48 MB; the pool, grown for the eyes by their pixels
 * and a tenth more, has room besides; a heap of 1487 MB brought the game down). How far the sun's shadows reach
 * (<DirShadowFar>, 10 m for the headset) is what a map is spread over: the title folder\'s shadowdistance.txt
 * giving metres (3 to 20; 6: shadows end 6 m away, each map's texels on 0.6 of the ground, finer)
 * scales every scene's reach by that over 10 (a reach of 0, no limit to the game, stays). */
#define SPX_DIR "/data/multi_platformer/spx"
#ifndef SPX_GAME /* tests/ps4/test_astro_patch.c: the game's own files on the Mac */
#define SPX_GAME "/mnt/sandbox/pfsmnt/CUSA12392-app0" SPX_DIR
#endif
#define SPX_OUT OUT_DIR "/mods/" ASTRO_TID SPX_DIR /* served by the mods overlay (mount_mods, agent mods.c) */
#define SPX_FAR_HMD 10.0 /* the headset's shadow reach (default_hmd.spx), m */
#define SPX_FAR_MIN 3.0
#define SPX_FAR_MAX 20.0
#define SPX_LOD_MIN 0.1 /* below 1 makes the change easy to see */
#define SPX_LOD_MAX 4.0
/* Without lod.txt: twice the game's detail distances. At 2400 with the resolution budget it cost
 * nothing measurable (runs budget8 and budget9, 11-04: the same GPU time in the same stage
 * minute); lod.txt saying 1 keeps the game's own. */
#define SPX_LOD_DEFAULT 2.0
/* The list's second and third entries: the size each stands for (mov esi, size) and its text. */
static const uint32_t k_shadow_at[4] = {0x241d2c, 0x241d45, 0x110e66a, 0x110e66f};
static const uint32_t k_shadow_was[4] = {0x600, 0x400, 0x36333531, 0x34323031}; /* "1536" "1024" */
static const struct {
  uint32_t size, maps, now[4];
} k_shadow_lists[] = {
    {3072, 4, {0xc00, 0x600, 0x32373033, 0x36333531}},  /* "3072" "1536" */
    {4096, 1, {0x1000, 0xc00, 0x36393034, 0x32373033}}, /* "4096" "3072" */
};
static unsigned g_spx_files, g_spx_changed;

static double clampd(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

static double read_setting(const char *name) {
  char path[256], line[32] = {0};
  snprintf(path, sizeof path, ASTRO_DIR "/%s", name);
  FILE *f = fopen(path, "r");
  if (!f)
    return 0;
  if (!fgets(line, sizeof line, f))
    line[0] = 0;
  fclose(f);
  double v = strtod(line_start(line), NULL); /* past a byte order mark */
  return v == v ? v : 0; /* "nan": as if not there */
}

/* `in` with each of the first three distances times `lod` (1: left as they are), with
 * `shadows` (3072 or 4096) each shadow map size to go with it, and each shadow reach times `far`;
 * `out` has room for twice `len` */
static size_t spx_adjust(const char *in, size_t len, char *out, double lod, int shadows,
                         double far) {
  static const char *const tags[] = {"<DirShadowMapSize>", "<Distance0>", "<Distance1>",
                                     "<Distance2>", "<DirShadowFar>"};
  size_t o = 0;
  for (size_t i = 0; i < len;) {
    int k = -1;
    for (int t = 0; in[i] == '<' && t < 5 && k < 0; t++)
      if (len - i > strlen(tags[t]) && !memcmp(in + i, tags[t], strlen(tags[t])))
        k = t;
    if (k < 0 || (k == 0 ? !shadows : k == 4 ? far == 1.0 : lod == 1.0)) {
      out[o++] = in[i++];
      continue;
    }
    size_t tl = strlen(tags[k]), j = i + tl;
    memcpy(out + o, in + i, tl);
    o += tl, i = j;
    while (j < len && in[j] != '<')
      j++;
    char num[32] = {0}, *e;
    memcpy(num, in + i, j - i < sizeof num - 1 ? j - i : sizeof num - 1);
    double v = strtod(num, &e);
    /* the game's three sizes, and what each becomes */
    int at = v == 2048 ? 0 : v == 1536 ? 1 : v == 1024 ? 2 : -1;
    static const unsigned to3072[3] = {3072, 2048, 1536}, to4096[3] = {4096, 3072, 2048};
    unsigned up = at < 0 ? 0 : shadows == 3072 ? to3072[at] : to4096[at];
    if (e == num || v <= 0 || v > 1e6 || j - i >= sizeof num || (k == 0 && !up)) {
      memcpy(out + o, in + i, j - i);
      o += j - i;
    } else if (k == 0) {
      o += sprintf(out + o, "%u", up);
      g_spx_changed++;
    } else {
      o += sprintf(out + o, "%.3f", v * (k == 4 ? far : lod));
      g_spx_changed++;
    }
    i = j;
  }
  return o;
}

static int spx_copy(const char *from, const char *to, double lod, int shadows, double far,
                    int depth) {
  DIR *d = opendir(from);
  if (!d) {
    say("scenes: %s: errno %d", from, errno);
    return -1;
  }
  if (mkdir(to, 0777) != 0 && errno != EEXIST) {
    say("scenes: mkdir %s: errno %d", to, errno);
    closedir(d);
    return -1;
  }
  int r = 0;
  struct dirent *e;
  while (r == 0 && (e = readdir(d)) != NULL) {
    char src[256], dst[256];
    struct stat st;
    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
      continue;
    snprintf(src, sizeof src, "%s/%s", from, e->d_name);
    snprintf(dst, sizeof dst, "%s/%s", to, e->d_name);
    if (stat(src, &st) != 0)
      continue;
    if (S_ISDIR(st.st_mode)) {
      r = depth < 4 ? spx_copy(src, dst, lod, shadows, far, depth + 1) : -1;
      continue;
    }
    if (!S_ISREG(st.st_mode))
      continue;
    size_t len = (size_t)st.st_size, n = strlen(e->d_name);
    char *in = malloc(len + 1), *out = malloc(2 * len + 64);
    FILE *f = fopen(src, "rb");
    if (!in || !out || !f || fread(in, 1, len, f) != len) {
      say("scenes: reading %s failed", src);
      r = -1;
    } else {
      size_t olen = len;
      if (n > 4 && !strcmp(e->d_name + n - 4, ".spx"))
        olen = spx_adjust(in, len, out, lod, shadows, far);
      else
        memcpy(out, in, len);
      FILE *g = fopen(dst, "wb");
      if (!g || fwrite(out, 1, olen, g) != olen) {
        say("scenes: writing %s failed: errno %d", dst, errno);
        r = -1;
      }
      if (g)
        fclose(g);
      g_spx_files++;
    }
    if (f)
      fclose(f);
    free(in);
    free(out);
  }
  closedir(d);
  return r;
}

/* the shadow size list a step up, where every place holds the stock build's (1: done) */
static int patch_shadow_list(pid_t pid, unsigned list) {
  uint64_t base = astro_mapbase(pid);
  if (!base)
    return 0;
  for (unsigned i = 0; i < 4; i++) {
    uint32_t cur = 0;
    if (kernel_proc_copyout(pid, base + k_shadow_at[i], &cur, 4) != 0 || cur != k_shadow_was[i]) {
      say("scenes: 0x%x holds 0x%x, not the stock build's: the game's own shadows",
          k_shadow_at[i], cur);
      return 0;
    }
  }
  for (unsigned i = 0; i < 4; i++)
    kernel_proc_copyin(pid, &k_shadow_lists[list].now[i], base + k_shadow_at[i], 4);
  return 1;
}

/* Astro Bot's scene files, copied with the distances and shadow sizes asked for, into the mods
 * overlay's folder (OUT_DIR/mods/CUSA12392/data/multi_platformer/spx), which the agent's mods.c opens
 * in place of the game's own. Made before the overlay is mounted (main.c, before mount_mods): the
 * overlay only mounts a folder that exists. Nothing asked for: the copies of an earlier run are
 * removed, so the game's own are read. g_scene_list: the shadow list to step up at the entry point
 * (-1 none); g_scene_more: the room the larger maps take in the render targets' pool. */
static int g_scene_list = -1;
static uint64_t g_scene_more;
static void spx_remove(const char *dir, int depth) {
  DIR *d = opendir(dir);
  if (!d)
    return;
  struct dirent *e;
  while ((e = readdir(d)) != NULL) {
    char p[256];
    struct stat st;
    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
      continue;
    snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
    if (stat(p, &st) != 0)
      continue;
    if (S_ISDIR(st.st_mode) && depth < 4)
      spx_remove(p, depth + 1), rmdir(p);
    else if (S_ISREG(st.st_mode))
      unlink(p);
  }
  closedir(d);
}
static void astro_scenes_prepare(int on) {
  g_scene_list = -1, g_scene_more = 0;
  double lod = on ? read_setting("lod.txt") : 1.0;
  lod = lod > 0 ? clampd(lod, SPX_LOD_MIN, SPX_LOD_MAX) : SPX_LOD_DEFAULT;
  double shadows_d = on ? read_setting("shadows.txt") : 0;
  int shadows = shadows_d == shadows_d ? (int)clampd(shadows_d, 0, 8192) : 0, list = -1;
  for (unsigned i = 0; i < sizeof k_shadow_lists / sizeof k_shadow_lists[0]; i++)
    if ((unsigned)shadows == k_shadow_lists[i].size)
      list = (int)i;
  if (list < 0)
    shadows = 0;
  double reach = on ? read_setting("shadowdistance.txt") : 0;
  double far = reach > 0 ? clampd(reach, SPX_FAR_MIN, SPX_FAR_MAX) / SPX_FAR_HMD : 1.0;
  spx_remove(SPX_OUT, 0); /* this run's copies only */
  if (!on || (lod == 1.0 && !shadows && far == 1.0)) {
    if (on)
      say("scenes: the game's own shadows and detail distances");
    return;
  }
  mkdir(OUT_DIR "/mods", 0777), mkdir(OUT_DIR "/mods/" ASTRO_TID, 0777);
  mkdir(OUT_DIR "/mods/" ASTRO_TID "/data", 0777);
  mkdir(OUT_DIR "/mods/" ASTRO_TID "/data/multi_platformer", 0777);
  time_t t0 = time(NULL);
  g_spx_files = g_spx_changed = 0;
  if (spx_copy(SPX_GAME, SPX_OUT, lod, shadows, far, 0) != 0) {
    spx_remove(SPX_OUT, 0);
    say("scenes: copying the game's files failed: the game's own");
    return;
  }
  g_scene_list = list;
  if (list >= 0) {
    uint64_t size = k_shadow_lists[list].size;
    g_scene_more = k_shadow_lists[list].maps * (size * size - 2048 * 2048) * 4;
  }
  say("scenes: shadow maps %s%u, shadows reaching %.1f m (the game's 10), the first three detail "
      "distances x%.2f: %u values in %u files, opened from the mods overlay (%lds)",
      list >= 0 ? "a step up, the headset's 2048 -> " : "the game's, ",
      shadows ? (unsigned)shadows : 2048, SPX_FAR_HMD * far, lod, g_spx_changed, g_spx_files,
      (long)(time(NULL) - t0));
}

/* ---- the module's entry points (main.c) ---- */
static const uint8_t k_recentre_100_check[9] = {0x40, 0x0f, 0xb6, 0xc6, 0xff, 0xc0, 0x89, 0x07, 0xc3};

/* extras.txt saying on (or 1): the module wanted for Astro Bot. Off without the file: Ghost VR's TGOVR
 * runs the game as any other PS VR game until the player turns the extras on from its page. */
static int astro_wanted(const char *tid) {
  if (strcmp(tid, ASTRO_TID) != 0)
    return 0;
  char path[256], line[32] = {0};
  snprintf(path, sizeof path, ASTRO_DIR "/extras.txt");
  FILE *f = fopen(path, "r");
  if (!f)
    return 0;
  if (!fgets(line, sizeof line, f))
    line[0] = 0;
  fclose(f);
  char *s = line_start(line);
  return !strncasecmp(s, "on", 2) || (!line_says_off(s) && strtod(s, NULL) > 0);
}

/* main.c, before the mods overlay is mounted for a game */
static void astro_before_mount(const char *tid) {
  if (!strcmp(tid, ASTRO_TID))
    astro_scenes_prepare(astro_wanted(tid));
}

/* main.c load_agent, the agent's image ready and not yet in the game: the module's settings into it
 * when this is Astro Bot 1.00 with its extras on (its code checked: the tracking manager's SetRecentre
 * at 0xc48320, AstroBotVR2's and AstroQuest's build check) */
static void astro_settings(pid_t pid, const char *tid, uint64_t lo) {
  g_astro_mirror = NULL, g_astro_at = 0;
  g_aniso_entry = g_gadget_entry = 0;
  for (int i = 0; i < HEAD_SITES; i++)
    g_head_sites[i].entry = g_head_sites[i].back = 0;
  if (!astro_wanted(tid))
    return;
  uint64_t va = agent_sym("g_astro"), base = astro_mapbase(pid);
  uint8_t code[9] = {0};
  if (!va || !base || kernel_proc_copyout(pid, base + 0xc48320, code, sizeof code) != 0 ||
      memcmp(code, k_recentre_100_check, sizeof code) != 0) {
    say("astro: extras asked for, but this isn't Astro Bot 1.00 (code at 0xc48320 %02x %02x %02x %02x, "
        "base 0x%lx): the game runs as every PS VR game does", code[0], code[1], code[2], code[3],
        (unsigned long)base);
    return;
  }
  g_astro_mirror = (struct a_astro *)(g_mirror + va - lo);
  g_astro_at = g_base + va - lo;
  memset(g_astro_mirror, 0, sizeof *g_astro_mirror);
  g_astro_mirror->on = 1;
  g_astro_mirror->game_base = base;
  g_astro_mirror->frame_pace = 2; /* 90/120 fps only once its patches are in, at the entry point */
  g_astro_mirror->pads = pad_options();
  pictures_settings(base, lo);
  gadget_settings(base, lo);
  head_settings(base, lo);
  frame_timer_settings(lo);
  say("astro: Astro Bot 1.00, AstroBotVR2's extras in (image base 0x%lx)", (unsigned long)base);
}

/* main.c, the agent in at the entry point and the game still stopped there */
static void astro_patch(pid_t pid) {
  if (!g_astro_mirror)
    return;
  if (g_scene_list >= 0 && !patch_shadow_list(pid, (unsigned)g_scene_list))
    g_scene_more = 0; /* the copies' larger sizes then mean nothing to the game: its own */
  patch_resolution(pid, g_scene_more); /* before the game makes a render target */
  if (agent_sym("g_frame_timer"))
    patch_frame_rate(pid);
  else /* the agent has no 90/120 fps pacing (AstroBotVR2's hooks.c): the game's own 60, its budget for it */
    say("frame rate: 60 fps, reprojected to 120 Hz (this TGOVR has no 90/120 fps pacing yet)"),
        patch_budget(pid, 60);
  patch_view_fix(pid);
  patch_particles(pid);
  patch_aniso(pid);
  patch_gadget(pid);
  patch_head(pid);
}
