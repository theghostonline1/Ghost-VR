/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * title_init_sim: runs a PS5 title's start (the CRT's _init: every static
 * constructor) on the Mac, from the very llvm-pie.elf link_title.sh signs.
 * The title is x86-64 SysV code that reaches the system only through its
 * module imports (no %fs/%gs, no raw syscalls), so an x86-64 macOS process
 * (Rosetta, which runs AVX) maps it, relocates it and answers its imports.
 *
 * The console's libSceLibcInternal malloc/free is stood in for by a strict
 * allocator: a free() of anything it did not hand out is what the console's
 * libc aborts on ("abort is called(system)" under free), and here it prints
 * the pointer, the title heap's state and the backtrace instead.
 * The title heap (libps5platform heap.c) runs unchanged on stand-ins for
 * sceKernelReserveVirtualRange / AllocateDirectMemory / MapDirectMemory.
 *
 *   clang -arch x86_64 -O1 -g -o title_init_sim title_init_sim.c
 *   ./title_init_sim <llvm-pie.elf> [--main]
 * Imports nothing here answers stop the run with their name (add them).
 */
#define _DARWIN_C_SOURCE 1
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include <ctype.h>
#include <xlocale.h>
#include <wchar.h>
#include <wctype.h>

/* ------------------------------------------------------------------ ELF */
typedef struct { unsigned char e_ident[16]; uint16_t e_type, e_machine; uint32_t e_version; uint64_t e_entry, e_phoff, e_shoff; uint32_t e_flags; uint16_t e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx; } Ehdr;
typedef struct { uint32_t p_type, p_flags; uint64_t p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_align; } Phdr;
typedef struct { uint32_t sh_name, sh_type; uint64_t sh_flags, sh_addr, sh_offset, sh_size; uint32_t sh_link, sh_info; uint64_t sh_addralign, sh_entsize; } Shdr;
typedef struct { uint32_t st_name; unsigned char st_info, st_other; uint16_t st_shndx; uint64_t st_value, st_size; } Sym;
typedef struct { uint64_t r_offset, r_info; int64_t r_addend; } Rela;
typedef struct { int64_t d_tag; uint64_t d_val; } Dyn;

static uint8_t *file_data;
static size_t file_size;
static uint8_t *base;
static size_t span;
static const Sym *symtab; /* .symtab (static symbols) */
static size_t symcount;
static const char *strtab;

static uint64_t sym_value(const char *name)
{
	for (size_t i = 0; i < symcount; i++)
		if (symtab[i].st_shndx && !strcmp(strtab + symtab[i].st_name, name))
			return symtab[i].st_value;
	return 0;
}

static const char *sym_near(uint64_t off, uint64_t *delta)
{
	const Sym *best = NULL;
	for (size_t i = 0; i < symcount; i++) {
		const Sym *s = &symtab[i];
		if (!s->st_shndx || (s->st_info & 0xf) != 2 /* FUNC */)
			continue;
		if (s->st_value <= off && (!best || s->st_value > best->st_value))
			best = s;
	}
	if (!best)
		return "?";
	*delta = off - best->st_value;
	return strtab + best->st_name;
}

static int in_title(uint64_t a) { return a >= (uint64_t)base && a < (uint64_t)base + span; }

static void backtrace_from(uint64_t *fp, uint64_t first_pc)
{
	uint64_t d = 0;
	if (first_pc && in_title(first_pc))
		fprintf(stderr, "    #0 eboot+0x%llx %s+0x%llx\n", (unsigned long long)(first_pc - (uint64_t)base + 0x400000), sym_near(first_pc - (uint64_t)base, &d), (unsigned long long)d);
	for (int n = 1; fp && n < 40; n++) {
		uint64_t ret = fp[1];
		if (!ret)
			break;
		if (in_title(ret))
			fprintf(stderr, "    #%d eboot+0x%llx %s+0x%llx\n", n, (unsigned long long)(ret - (uint64_t)base + 0x400000), sym_near(ret - (uint64_t)base, &d), (unsigned long long)d);
		else
			fprintf(stderr, "    #%d host 0x%llx\n", n, (unsigned long long)ret);
		uint64_t *next = (uint64_t *)fp[0];
		if (next <= fp || (uint64_t)next - (uint64_t)fp > (1 << 24))
			break;
		fp = next;
	}
}

/* -------------------------------------------- the console's libc heap (strict) */
#define LIVE_SLOTS (1u << 22)
static struct live { void *p; size_t n; uint64_t seq; } *live;
static uint64_t alloc_seq, sys_mallocs, sys_frees;

static size_t slot_of(void *p) { return ((uintptr_t)p >> 4) * 0x9E3779B97F4A7C15ull >> 42; }
static void live_add(void *p, size_t n)
{
	size_t i = slot_of(p) & (LIVE_SLOTS - 1);
	while (live[i].p && live[i].p != (void *)1)
		i = (i + 1) & (LIVE_SLOTS - 1);
	live[i] = (struct live){p, n, ++alloc_seq};
}
static struct live *live_find(void *p)
{
	size_t i = slot_of(p) & (LIVE_SLOTS - 1);
	while (live[i].p) {
		if (live[i].p == p)
			return &live[i];
		i = (i + 1) & (LIVE_SLOTS - 1);
	}
	return NULL;
}

static uint64_t heap_sym_state, heap_sym_base, heap_sym_bytes, heap_sym_fallbacks;
static void heap_report(void)
{
	if (!heap_sym_state)
		return;
	fprintf(stderr, "    title heap: range_state=%d range_base=0x%llx range_bytes=0x%llx libc_fallbacks=%llu\n",
	        *(int *)(base + heap_sym_state), (unsigned long long)*(uint64_t *)(base + heap_sym_base),
	        (unsigned long long)*(uint64_t *)(base + heap_sym_bytes), (unsigned long long)*(uint64_t *)(base + heap_sym_fallbacks));
}

static int invalid_frees;
static void sys_bad_free(void *p, const char *what)
{
	invalid_frees++;
	fprintf(stderr, "\n*** %s(%p): not a block the console's libc handed out -> the console aborts here\n", what, p);
	heap_report();
	uint64_t rb = *(uint64_t *)(base + heap_sym_base), rn = *(uint64_t *)(base + heap_sym_bytes);
	if ((uint64_t)p - rb < rn)
		fprintf(stderr, "    the pointer IS inside the title heap's range\n");
	backtrace_from(__builtin_frame_address(0), 0);
	if (!getenv("SIM_CONTINUE"))
		_exit(3);
}

static void *sys_malloc(size_t n)
{
	void *p = NULL;
	if (posix_memalign(&p, 16, n ? n : 1))
		return NULL;
	sys_mallocs++;
	live_add(p, n);
	return p;
}
static void sys_free(void *p)
{
	if (!p)
		return;
	struct live *l = live_find(p);
	if (!l) {
		sys_bad_free(p, "free");
		return;
	}
	l->p = (void *)1; /* tombstone */
	sys_frees++;
	free(p);
}
static void *sys_calloc(size_t a, size_t b)
{
	void *p = sys_malloc(a * b);
	if (p)
		memset(p, 0, a * b);
	return p;
}
static void *sys_realloc(void *p, size_t n)
{
	if (!p)
		return sys_malloc(n);
	struct live *l = live_find(p);
	if (!l) {
		sys_bad_free(p, "realloc");
		return NULL;
	}
	void *q = sys_malloc(n);
	if (q) {
		memcpy(q, p, l->n < n ? l->n : n);
		sys_free(p);
	}
	return q;
}
static int sys_posix_memalign(void **out, size_t al, size_t n)
{
	void *p = NULL;
	int r = posix_memalign(&p, al < 16 ? 16 : al, n ? n : 1);
	if (r)
		return r;
	sys_mallocs++;
	live_add(p, n);
	*out = p;
	return 0;
}
static size_t sys_malloc_usable_size(void *p)
{
	struct live *l = p ? live_find(p) : NULL;
	return l ? l->n : 0;
}
static char *sys_strdup(const char *s)
{
	size_t n = strlen(s) + 1;
	char *p = sys_malloc(n);
	if (p)
		memcpy(p, s, n);
	return p;
}
static char *sys_strndup(const char *s, size_t m)
{
	size_t n = strnlen(s, m);
	char *p = sys_malloc(n + 1);
	if (p) {
		memcpy(p, s, n);
		p[n] = 0;
	}
	return p;
}
static int sys_vasprintf(char **out, const char *f, va_list ap)
{
	va_list c;
	va_copy(c, ap);
	int n = vsnprintf(NULL, 0, f, c);
	va_end(c);
	if (n < 0 || !(*out = sys_malloc((size_t)n + 1)))
		return -1;
	return vsnprintf(*out, (size_t)n + 1, f, ap);
}
static int sys_asprintf(char **out, const char *f, ...)
{
	va_list ap;
	va_start(ap, f);
	int r = sys_vasprintf(out, f, ap);
	va_end(ap);
	return r;
}

/* ---------------------------------------------------- the console's kernel */
#define DIRECT_SIZE ((uint64_t)12 << 30)
static uint64_t direct_next = 0x10000;

static int32_t k_reserve(void **addr, size_t len, int flags, size_t align)
{
	(void)flags;
	if (align < 0x10000)
		align = 0x10000;
	uint8_t *p = mmap(*addr, len + align, PROT_NONE, MAP_ANON | MAP_PRIVATE, -1, 0);
	if (p == MAP_FAILED)
		return (int32_t)0x8002000c; /* ENOMEM */
	uint8_t *a = (uint8_t *)(((uintptr_t)p + align - 1) & ~(uintptr_t)(align - 1));
	if (a > p)
		munmap(p, a - p);
	munmap(a + len, (p + len + align) - (a + len));
	*addr = a;
	return 0;
}
static int32_t k_munmap(void *a, size_t n) { return munmap(a, n) ? (int32_t)0x80020016 : 0; }
static int64_t k_dmem_size(void) { return (int64_t)DIRECT_SIZE; }
static int64_t k_dmem_avail_size(int64_t s, int64_t e, size_t al, int64_t *start, size_t *avail)
{
	(void)s; (void)e; (void)al;
	if (start) *start = (int64_t)direct_next;
	if (avail) *avail = DIRECT_SIZE - direct_next;
	return 0;
}
static int32_t k_alloc_direct(int64_t s, int64_t e, size_t len, size_t al, int type, int64_t *out)
{
	(void)s; (void)e; (void)type;
	if (al < 0x10000) al = 0x10000;
	uint64_t at = (direct_next + al - 1) & ~(uint64_t)(al - 1);
	if (at + len > DIRECT_SIZE)
		return (int32_t)0x8002000c;
	direct_next = at + len;
	*out = (int64_t)at;
	return 0;
}
static int32_t k_release_direct(int64_t s, size_t len) { (void)s; (void)len; return 0; }
static int32_t k_map_direct(void **addr, size_t len, int prot, int flags, int64_t start, size_t al)
{
	(void)prot; (void)start; (void)al;
	int f = MAP_ANON | MAP_PRIVATE | ((flags & 0x10) ? MAP_FIXED : 0);
	void *p = mmap(*addr, len, PROT_READ | PROT_WRITE, f, -1, 0);
	if (p == MAP_FAILED)
		return (int32_t)0x8002000c;
	*addr = p;
	return 0;
}
static int32_t k_map_flex(void **addr, size_t len, int prot, int flags, const char *name)
{
	(void)name;
	return k_map_direct(addr, len, prot, flags, 0, 0);
}
static int32_t k_release_flex(void *a, size_t n) { return k_munmap(a, n); }
static int32_t k_mprotect(void *a, size_t n, int prot) { (void)a; (void)n; (void)prot; return 0; }
static int k_fs_word_called;
static const char *k_sandbox_word(void) { k_fs_word_called = 1; return "qbRWkf4K0O"; }
static int32_t k_usleep(uint32_t us) { usleep(us); return 0; }
static int32_t k_debug_out(const char *s) { fputs(s, stderr); return 0; }
static uint64_t k_read_tsc(void) { return (uint64_t)clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
static uint64_t k_process_time(void) { return (uint64_t)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000; }
static int32_t k_zero(void) { return 0; }
static int32_t k_sw_version(void *out) { memset(out, 0, 0x28); ((uint32_t *)out)[0] = 0x28; ((uint32_t *)out)[9] = 0x13600000; return 0; }
static int32_t k_get_app_info(int pid, void *out) { (void)pid; memset(out, 0, 0x50); return 0; }

/* ------------------------------------------------------------- libthr (fake) */
/* One thread: the start runs on the caller's thread and makes none. Objects are
 * FreeBSD's sizes (pthread_mutex_t etc. are pointers); nothing dereferences them. */
static int t_ok(void) { return 0; }
static int t_once(int *once, void (*fn)(void))
{
	if (*once == 0) {
		*once = 2;
		fn();
		*once = 1;
	}
	return 0;
}
#define KEYS 1024
static void *key_vals[KEYS];
static int key_next = 1;
static int t_key_create(unsigned *key, void (*dtor)(void *)) { (void)dtor; *key = (unsigned)key_next++; return 0; }
static void *t_getspecific(unsigned key) { return key < KEYS ? key_vals[key] : NULL; }
static int t_setspecific(unsigned key, const void *v) { if (key >= KEYS) return 22; key_vals[key] = (void *)v; return 0; }
static void *t_self(void) { return (void *)0x5e1f; }
static int t_equal(void *a, void *b) { return a == b; }
static int t_create_calls;
static int t_create(void *t, void *attr, void *(*fn)(void *), void *arg)
{
	(void)t; (void)attr; (void)arg;
	uint64_t d = 0;
	t_create_calls++;
	/* As on the console the create succeeds; the thread itself never runs here. */
	fprintf(stderr, "[sim] pthread_create(%s): made, not run (one thread in the sim)\n",
	        in_title((uint64_t)fn) ? sym_near((uint64_t)fn - (uint64_t)base, &d) : "host");
	if (t)
		*(uint64_t *)t = 0x7000 + (uint64_t)t_create_calls;
	return 0;
}
static int t_threadid(void) { return 100001; }

/* -------------------------------------------------------------- misc libc */
static int c_clock_gettime(int id, struct timespec *ts)
{
	clockid_t h = id == 4 || id == 7 || id == 8 ? CLOCK_MONOTONIC : id == 0 ? CLOCK_REALTIME : CLOCK_MONOTONIC;
	return clock_gettime(h, ts);
}
static long c_sysconf(int name)
{
	switch (name) {
	case 47: return 0x4000;          /* _SC_PAGESIZE */
	case 57: case 58: return 8;      /* _SC_NPROCESSORS_CONF/ONLN */
	case 3: return 128;              /* _SC_CHILD_MAX-ish */
	case 5: return 1024;             /* _SC_OPEN_MAX */
	default:
		fprintf(stderr, "[sim] sysconf(%d) -> -1\n", name);
		errno = EINVAL;
		return -1;
	}
}
static char *c_setlocale(int cat, const char *l) { (void)cat; (void)l; return "C"; }
static int c_atexit(void (*fn)(void)) { (void)fn; return 0; }
static int c_cxa_atexit(void (*fn)(void *), void *a, void *d) { (void)fn; (void)a; (void)d; return 0; }
static void c_init_env(void *p) { (void)p; }
static const char *c_getprogname(void) { return "eboot.bin"; }
static int c_getpid(void) { return 0x11a; }
static void c_abort(void)
{
	fprintf(stderr, "\n*** abort() called by the title\n");
	backtrace_from(__builtin_frame_address(0), 0);
	_exit(4);
}
static int c_isfinite(double x) { return isfinite(x); }
static int c_isfinitef(float x) { return isfinite(x); }
static int c_isinff(float x) { return isinf(x); }
static int c_isnormal(double x) { return isnormal(x); }
static int c_isnormalf(float x) { return isnormal(x); }
static void c_sincosf(float x, float *s, float *c) { *s = sinf(x); *c = cosf(x); }
static void *c_memrchr(const void *s, int c, size_t n)
{
	const unsigned char *p = (const unsigned char *)s + n;
	while (n--)
		if (*--p == (unsigned char)c)
			return (void *)p;
	return NULL;
}
static int c_issetugid(void) { return 0; }
static char *c_getenv(const char *n)
{
	char *v = getenv(n);
	fprintf(stderr, "[sim] getenv(%s) -> %s\n", n, v ? v : "(null)");
	return v;
}
static int c_open(const char *p, int fl, int mode)
{
	fprintf(stderr, "[sim] open(%s, 0x%x) -> ENOENT\n", p, fl);
	(void)mode;
	errno = ENOENT;
	return -1;
}
static int c_stat_enoent(const char *p, void *st) { (void)st; fprintf(stderr, "[sim] stat(%s) -> ENOENT\n", p); errno = ENOENT; return -1; }
static void *c_fopen(const char *p, const char *m) { fprintf(stderr, "[sim] fopen(%s, %s) -> NULL\n", p, m); errno = ENOENT; return NULL; }
/* The klog capture's stream: the console's libc allocates it itself (never the
 * title heap); here stderr stays the Mac's. */
static void *c_fdopen(int fd, const char *m) { (void)fd; (void)m; errno = EMFILE; return NULL; }
static int c_gethostname(char *b, size_t n) { strncpy(b, "ps5", n); return 0; }
static int c_uid(void) { return 1; }
static int32_t s_hide_splash(void) { return 0; }
static void *c_dlopen(const char *p, int m) { fprintf(stderr, "[sim] dlopen(%s, %d) -> NULL\n", p ? p : "(null)", m); return NULL; }
static char *c_dlerror(void) { return "sim: no dlopen"; }
static int c_signal_ok(void) { return 0; }
static long c_time(long *t) { long v = (long)time(NULL); if (t) *t = v; return v; }
static int c_gettimeofday(struct timeval *tv, void *tz) { (void)tz; return gettimeofday(tv, NULL); }
static int c_nanosleep(const struct timespec *a, struct timespec *b) { return nanosleep(a, b); }
static int c_sched_yield(void) { return 0; }
static int c_rand(void) { return rand(); }
static int c_dup2_eperm(int a, int b) { (void)a; (void)b; errno = EPERM; return -1; } /* titles get EPERM */
static int c_fcntl(int fd, int cmd, long arg) { (void)fd; (void)cmd; (void)arg; return 0; }
static int c_fileno(FILE *f) { return fileno(f); }
static int c_setvbuf(FILE *f, char *b, int m, size_t n) { return setvbuf(f, b, m, n); }
static ssize_t c_write(int fd, const void *b, size_t n) { return write(fd, b, n); }
static ssize_t c_read(int fd, void *b, size_t n) { return read(fd, b, n); }
/* FreeBSD's PROT_* and MAP_PRIVATE/FIXED/ANON (0x2/0x10/0x1000) are macOS's. */
static void *c_mmap(void *a, size_t n, int prot, int fl, int fd, long off)
{
	void *p = mmap(a, n, prot, fl & (MAP_PRIVATE | MAP_SHARED | MAP_FIXED | MAP_ANON), fd, off);
	fprintf(stderr, "[sim] mmap(%p, %#zx, %d, %#x) -> %p (system memory, outside the title heap)\n", a, n, prot, fl, p);
	return p;
}

/* FreeBSD's _RuneLocale (runetype entries are unsigned long), filled from macOS. */
static struct {
	char magic[8], encoding[32];
	void *sgetrune, *sputrune;
	int invalid_rune;
	unsigned long runetype[256];
	int maplower[256], mapupper[256];
	char rest[256];
} rune_c;
static void *rune_ptr = &rune_c;
static int mb_cur_max = 1, mb_sb_limit = 256, isthreaded = 1;
static struct in6_addr_s { uint8_t b[16]; } in6_any;

static void fill_runes(void)
{
	memcpy(rune_c.magic, "RuneMagi", 8);
	strcpy(rune_c.encoding, "NONE");
	for (int c = 0; c < 256; c++) {
		rune_c.runetype[c] = _DefaultRuneLocale.__runetype[c];
		rune_c.maplower[c] = tolower(c);
		rune_c.mapupper[c] = toupper(c);
	}
}

/* ------------------------------------------------------------- the table */
struct imp { const char *name; void *fn; };
#define F(n) {#n, (void *)n}
#define AS(n, f) {#n, (void *)f}
static const struct imp table[] = {
	AS(malloc, sys_malloc), AS(free, sys_free), AS(calloc, sys_calloc), AS(realloc, sys_realloc),
	AS(posix_memalign, sys_posix_memalign), AS(malloc_usable_size, sys_malloc_usable_size),
	AS(strdup, sys_strdup), AS(strndup, sys_strndup), AS(asprintf, sys_asprintf), AS(vasprintf, sys_vasprintf),
	F(memchr), F(memcmp), F(memcpy), F(memmove), F(memset), AS(memrchr, c_memrchr),
	F(strcasecmp), F(strcat), F(strchr), F(strcmp), F(strcoll), F(strcpy), F(strcspn), F(strerror),
	F(strlen), F(strncasecmp), F(strncat), F(strncmp), F(strncpy), F(strnlen), F(strnstr), F(strpbrk),
	F(strrchr), F(strspn), F(strstr), F(strtod), F(strtof), F(strtok), F(strtol), F(strtold), F(strtoll),
	F(strtoul), F(strtoull), F(strxfrm), F(tolower), F(toupper), F(isalnum), F(isspace), F(isxdigit),
	F(atof), F(atoi), F(atol), F(atoll), F(bsearch), F(qsort), F(snprintf), F(sprintf), F(sscanf),
	F(vsnprintf), F(vsprintf), F(vsscanf), F(printf), F(vprintf), F(fprintf), F(vfprintf), F(fputc),
	F(fputs), F(fflush), F(fwrite), F(putchar), F(strftime), F(gmtime), F(localtime), F(mktime),
	F(acosf), F(asinf), F(atan), F(atan2f), F(atanf), F(cos), F(cosf), F(exp2), F(exp2f), F(fmodf),
	F(frexp), F(frexpf), F(hypotf), F(ldexp), F(ldexpf), F(log), F(log10), F(log10f), F(log2), F(log2f),
	F(logf), F(lround), F(lroundf), F(pow), F(powf), F(sin), F(sinf), F(tan), F(tanf),
	AS(sincosf, c_sincosf), AS(__isfinite, c_isfinite), AS(__isfinitef, c_isfinitef), AS(__isinff, c_isinff),
	AS(__isnormal, c_isnormal), AS(__isnormalf, c_isnormalf),
	F(__error), F(towlower), F(towupper), F(iswalnum), F(iswalpha), F(iswblank), F(iswcntrl), F(iswdigit),
	F(iswgraph), F(iswlower), F(iswprint), F(iswpunct), F(iswspace), F(iswupper), F(iswxdigit),
	F(btowc), F(wctob), F(wcslen), F(wmemchr), F(mbrtowc), F(mbrlen), F(mbtowc), F(wcrtomb), F(mbsrtowcs),
	AS(clock_gettime, c_clock_gettime), AS(sysconf, c_sysconf), AS(setlocale, c_setlocale),
	AS(atexit, c_atexit), AS(__cxa_atexit, c_cxa_atexit), AS(_init_env, c_init_env), AS(getprogname, c_getprogname),
	AS(getpid, c_getpid), AS(abort, c_abort), AS(issetugid, c_issetugid), AS(getenv, c_getenv),
	AS(open, c_open), AS(stat, c_stat_enoent), AS(lstat, c_stat_enoent), AS(fopen, c_fopen),
	AS(gethostname, c_gethostname), AS(getuid, c_uid), AS(geteuid, c_uid), AS(getgid, c_uid), AS(getegid, c_uid),
	AS(dlopen, c_dlopen), AS(dlerror, c_dlerror), AS(time, c_time), AS(gettimeofday, c_gettimeofday),
	AS(nanosleep, c_nanosleep), AS(sched_yield, c_sched_yield), AS(rand, c_rand),
	AS(signal, c_signal_ok), AS(sigaction, c_signal_ok), AS(sigfillset, c_signal_ok), AS(sigdelset, c_signal_ok),
	AS(pthread_sigmask, c_signal_ok), F(pipe), F(close), AS(read, c_read), AS(write, c_write),
	AS(dup2, c_dup2_eperm), AS(fcntl, c_fcntl), AS(fileno, c_fileno), AS(setvbuf, c_setvbuf),
	AS(mmap, c_mmap), F(munmap), F(mprotect), AS(fdopen, c_fdopen),
	AS(pthread_once, t_once), AS(pthread_key_create, t_key_create), AS(pthread_getspecific, t_getspecific),
	AS(pthread_setspecific, t_setspecific), AS(pthread_self, t_self), AS(pthread_equal, t_equal),
	AS(pthread_create, t_create), AS(pthread_getthreadid_np, t_threadid),
	AS(pthread_mutex_init, t_ok), AS(pthread_mutex_destroy, t_ok), AS(pthread_mutex_lock, t_ok),
	AS(pthread_mutex_unlock, t_ok), AS(pthread_mutexattr_init, t_ok), AS(pthread_mutexattr_destroy, t_ok),
	AS(pthread_mutexattr_settype, t_ok), AS(pthread_cond_init, t_ok), AS(pthread_cond_destroy, t_ok),
	AS(pthread_cond_broadcast, t_ok), AS(pthread_cond_signal, t_ok), AS(pthread_condattr_init, t_ok),
	AS(pthread_condattr_destroy, t_ok), AS(pthread_condattr_setclock, t_ok), AS(pthread_rwlock_init, t_ok),
	AS(pthread_rwlock_destroy, t_ok), AS(pthread_rwlock_rdlock, t_ok), AS(pthread_rwlock_wrlock, t_ok),
	AS(pthread_rwlock_unlock, t_ok), AS(pthread_key_delete, t_ok), AS(pthread_set_name_np, t_ok),
	AS(pthread_attr_init, t_ok), AS(pthread_attr_destroy, t_ok), AS(pthread_attr_setstacksize, t_ok),
	AS(pthread_attr_setdetachstate, t_ok), AS(pthread_attr_setstack, t_ok), AS(pthread_attr_setscope, t_ok),
	AS(pthread_attr_setschedparam, t_ok), AS(pthread_attr_setschedpolicy, t_ok), AS(pthread_attr_setinheritsched, t_ok),
	AS(pthread_detach, t_ok), AS(pthread_join, t_ok),
	AS(sceKernelReserveVirtualRange, k_reserve), AS(sceKernelMunmap, k_munmap),
	AS(sceKernelGetDirectMemorySize, k_dmem_size), AS(sceKernelAvailableDirectMemorySize, k_dmem_avail_size),
	AS(sceKernelAllocateDirectMemory, k_alloc_direct), AS(sceKernelReleaseDirectMemory, k_release_direct),
	AS(sceKernelMapDirectMemory, k_map_direct), AS(sceKernelMapNamedFlexibleMemory, k_map_flex),
	AS(sceKernelReleaseFlexibleMemory, k_release_flex), AS(sceKernelMprotect, k_mprotect),
	AS(sceKernelGetFsSandboxRandomWord, k_sandbox_word), AS(sceKernelUsleep, k_usleep),
	AS(sceKernelDebugOutText, k_debug_out), AS(sceKernelReadTsc, k_read_tsc),
	AS(sceKernelGetProcessTime, k_process_time), AS(sceKernelGetSystemSwVersion, k_sw_version),
	AS(sceKernelGetAppInfo, k_get_app_info), AS(sceSystemServiceHideSplashScreen, s_hide_splash),
	AS(sceKernelSendNotificationRequest, k_zero),
	/* data */
	AS(__stderrp, &__stderrp), AS(__stdoutp, &__stdoutp), AS(__stdinp, &__stdinp),
	AS(_CurrentRuneLocale, &rune_ptr), AS(_DefaultRuneLocale, &rune_c), AS(__mb_cur_max, &mb_cur_max),
	AS(__mb_sb_limit, &mb_sb_limit), AS(__isthreaded, &isthreaded), AS(in6addr_any, &in6_any),
};

/* Imports nothing answers: a stub per name that stops the run with it. */
static const char *unimpl_names[1024];
static int unimpl_count;
static void unimpl_hit(long idx)
{
	fprintf(stderr, "\n*** the title called %s, which the sim does not answer yet\n", unimpl_names[idx]);
	heap_report();
	backtrace_from(__builtin_frame_address(0), 0);
	_exit(5);
}
static void *make_unimpl(const char *name)
{
	static uint8_t *pool;
	static size_t used;
	if (!pool) {
		pool = mmap(NULL, 1 << 16, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_ANON | MAP_PRIVATE, -1, 0);
		if (pool == MAP_FAILED) { perror("mmap stubs"); exit(1); }
	}
	int idx = unimpl_count++;
	unimpl_names[idx] = name;
	uint8_t *s = pool + used;
	/* push rbp; mov rbp,rsp; mov rdi,idx; mov rax,unimpl_hit; call rax */
	uint8_t code[] = {0x55, 0x48, 0x89, 0xe5, 0x48, 0xbf, 0, 0, 0, 0, 0, 0, 0, 0, 0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xd0, 0xcc};
	uint64_t i64 = (uint64_t)idx, fn = (uint64_t)unimpl_hit;
	memcpy(code + 6, &i64, 8);
	memcpy(code + 16, &fn, 8);
	memcpy(s, code, sizeof code);
	used += 32;
	return s;
}

static void *resolve(const char *name)
{
	for (size_t i = 0; i < sizeof table / sizeof table[0]; i++)
		if (!strcmp(table[i].name, name))
			return table[i].fn;
	return make_unimpl(name);
}

static void on_fault(int sig, siginfo_t *si, void *ctx)
{
	ucontext_t *uc = ctx;
	uint64_t rip = uc->uc_mcontext->__ss.__rip, rbp = uc->uc_mcontext->__ss.__rbp;
	fprintf(stderr, "\n*** signal %d at rip=%#llx addr=%p\n", sig, (unsigned long long)rip, si->si_addr);
	heap_report();
	backtrace_from((uint64_t *)rbp, rip);
	_exit(6);
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: %s <llvm-pie.elf> [--main]\n", argv[0]);
		return 2;
	}
	FILE *f = fopen(argv[1], "rb");
	if (!f) { perror(argv[1]); return 2; }
	fseek(f, 0, SEEK_END);
	file_size = (size_t)ftell(f);
	fseek(f, 0, SEEK_SET);
	file_data = malloc(file_size);
	if (fread(file_data, 1, file_size, f) != file_size) { perror("read"); return 2; }
	fclose(f);
	live = calloc(LIVE_SLOTS, sizeof *live);
	fill_runes();

	const Ehdr *eh = (const Ehdr *)file_data;
	const Phdr *ph = (const Phdr *)(file_data + eh->e_phoff);
	for (int i = 0; i < eh->e_phnum; i++)
		if (ph[i].p_type == 1 && ph[i].p_vaddr + ph[i].p_memsz > span)
			span = ph[i].p_vaddr + ph[i].p_memsz;
	span = (span + 0xffff) & ~(size_t)0xffff;
	base = mmap(NULL, span, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_ANON | MAP_PRIVATE, -1, 0);
	if (base == MAP_FAILED) { perror("mmap title"); return 1; }
	const Dyn *dyn = NULL;
	for (int i = 0; i < eh->e_phnum; i++) {
		if (ph[i].p_type == 1)
			memcpy(base + ph[i].p_vaddr, file_data + ph[i].p_offset, ph[i].p_filesz);
		if (ph[i].p_type == 2)
			dyn = (const Dyn *)(base + ph[i].p_vaddr);
	}
	const Shdr *sh = (const Shdr *)(file_data + eh->e_shoff);
	for (int i = 0; i < eh->e_shnum; i++)
		if (sh[i].sh_type == 2 /* SYMTAB */) {
			symtab = (const Sym *)(file_data + sh[i].sh_offset);
			symcount = sh[i].sh_size / sizeof(Sym);
			strtab = (const char *)(file_data + sh[sh[i].sh_link].sh_offset);
		}

	uint64_t rela = 0, relasz = 0, jmprel = 0, pltsz = 0, dsym = 0, dstr = 0;
	for (; dyn && dyn->d_tag; dyn++) {
		switch (dyn->d_tag) {
		case 7: rela = dyn->d_val; break;
		case 8: relasz = dyn->d_val; break;
		case 23: jmprel = dyn->d_val; break;
		case 2: pltsz = dyn->d_val; break;
		case 6: dsym = dyn->d_val; break;
		case 5: dstr = dyn->d_val; break;
		}
	}
	const Sym *ds = (const Sym *)(base + dsym);
	const char *dst = (const char *)(base + dstr);
	int imports = 0;
	for (int pass = 0; pass < 2; pass++) {
		const Rela *r = (const Rela *)(base + (pass ? jmprel : rela));
		size_t n = (pass ? pltsz : relasz) / sizeof(Rela);
		for (size_t i = 0; r && i < n; i++) {
			uint32_t type = (uint32_t)r[i].r_info, si = (uint32_t)(r[i].r_info >> 32);
			uint64_t *at = (uint64_t *)(base + r[i].r_offset);
			if (type == 8) {
				*at = (uint64_t)base + (uint64_t)r[i].r_addend;
			} else if (type == 6 || type == 7 || type == 1) {
				const Sym *s = &ds[si];
				uint64_t v;
				if (s->st_shndx)
					v = (uint64_t)base + s->st_value;
				else {
					v = (uint64_t)resolve(dst + s->st_name);
					imports++;
				}
				*at = v + (type == 1 ? (uint64_t)r[i].r_addend : 0);
			} else {
				fprintf(stderr, "relocation type %u not handled\n", type);
				return 1;
			}
		}
	}
	heap_sym_state = sym_value("range_state");
	heap_sym_base = sym_value("range_base");
	heap_sym_bytes = sym_value("range_bytes");
	heap_sym_fallbacks = sym_value("libc_fallbacks");
	fprintf(stderr, "[sim] title mapped at %p (%#zx bytes), %d imports, %d not answered by the sim\n", base, span, imports, unimpl_count);

	struct sigaction sa = {0};
	sa.sa_sigaction = on_fault;
	sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
	static uint8_t altstack[1 << 16];
	stack_t ss = {.ss_sp = altstack, .ss_size = sizeof altstack};
	sigaltstack(&ss, NULL);
	sigaction(SIGSEGV, &sa, NULL);
	sigaction(SIGBUS, &sa, NULL);
	sigaction(SIGILL, &sa, NULL);
	sigaction(SIGTRAP, &sa, NULL);
	sigaction(SIGFPE, &sa, NULL);

	uint64_t fp_ieee = sym_value("ps5_fp_ieee"), init = sym_value("_init"), mainf = sym_value("main");
	if (fp_ieee)
		((void (*)(void))(base + fp_ieee))();
	fprintf(stderr, "[sim] running _init (%#llx): every static constructor\n", (unsigned long long)init);
	((void (*)(void))(base + init))();
	fprintf(stderr, "[sim] _init returned: static constructors done. system mallocs=%llu frees=%llu, invalid frees=%d\n",
	        (unsigned long long)sys_mallocs, (unsigned long long)sys_frees, invalid_frees);
	heap_report();
	if (argc > 2 && !strcmp(argv[2], "--main") && mainf) {
		char *av[] = {"/app0/eboot.bin", NULL};
		fprintf(stderr, "[sim] calling main\n");
		int st = ((int (*)(int, char **, char **))(base + mainf))(1, av, NULL);
		fprintf(stderr, "[sim] main returned %d\n", st);
	}
	return invalid_frees ? 3 : 0;
}
