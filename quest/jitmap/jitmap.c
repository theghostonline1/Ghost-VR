/* ghostvr_jitmap.dll: Venture's JIT memory on prospero-win.
 *
 * Venture gives every guest thread its own Dynarmic JIT. Each JIT keeps its
 * code in a pagefile section (PAGE_EXECUTE_READWRITE | SEC_RESERVE, 256 MiB)
 * mapped twice, executable and writable, and reserves a Windows unwind table
 * sized for the worst case (code size / 4 entries of 12 bytes: 768 MiB). Both
 * are reservations committed page by page as code is emitted.
 *
 * On the console that doesn't fit:
 * - prospero-win backs an anonymous section with console shared memory, which
 *   every view charges in full to the title's ~440 MiB of flexible memory, so
 *   the second view fails.
 * - Committed memory has to be direct memory. Wine's reserved area (16 GiB at
 *   0x1000000000) is backed by it; a reservation anywhere else takes one of 64
 *   direct-memory regions (wine/ps5/pw_wine_dmem.h), and past those a commit
 *   succeeds but its pages fault on first use. At 1 GiB a thread, a Unity game's
 *   threads use up the reserved area after about 14 of them (resprobe, 11-08:
 *   21 reservations of 768 MiB, then ERROR_NOT_ENOUGH_MEMORY) and the next
 *   thread can't start (Open Brush, "guest thread could not start").
 *
 * So all JIT memory comes from one pool, reserved once from the top of the
 * address space (one region, however many threads), and handed out in slots:
 * - a code section: both views are the same slot, and a commit through either
 *   commits it executable. The views alias exactly as on Windows, at one
 *   address instead of two.
 * - an unwind table: a slot of at most UNWIND_CAP. A commit past its end is
 *   refused, which Dynarmic treats like a refused code page (it clears that
 *   thread's cache); real tables stay far below the cap.
 * Commits into the pool are kept inside their slot. Every other section and
 * allocation goes to Wine unchanged. If the pool can't be reserved, slots come
 * from Wine one by one, as before.
 *
 * Venture also reads the console's commit charge (GlobalMemoryStatusEx), which
 * prospero-win reports as zero or a few hundred MiB: every run started at
 * "Memory pressure critical" and stored textures at quarter size. The exe gets
 * a fixed 8 GiB system with 6 GiB free instead; real allocation failures still
 * reach Venture as failures.
 *
 * Loaded through an import added to venture-runtime.exe (add_import.py); its
 * DllMain points the exe's own imports at these functions before the exe's
 * code runs. Nothing else in the process is touched.
 */
#include <windows.h>
#include <wincrypt.h>
#include <string.h>

#define SLOTS 2048
#define POOL_ALIGN ((SIZE_T)64 << 10)
#define UNWIND_MIN ((SIZE_T)256 << 20)   /* a reserve this big from the exe is an unwind table */
#define UNWIND_CAP ((SIZE_T)64 << 20)
/* Commit granules. prospero-win records each committed range of direct memory
 * as a run (32768 at most) and merges two only when both their addresses and
 * their direct memory are adjacent. Dynarmic commits 4 KiB at a time on every
 * thread, so interleaved threads made one run per page: Open Brush filled the
 * table in 40 s and the next code page was refused. Whole granules keep that to
 * a run per MiB of code. */
#define CODE_CHUNK ((SIZE_T)1 << 20)
#define UNWIND_CHUNK ((SIZE_T)256 << 10)

enum kind { FREE, CODE, UNWIND };

struct slot {
    BYTE *base;        /* NULL until a code section is first mapped */
    SIZE_T size;       /* what the caller asked for */
    SIZE_T span;       /* what it holds in the pool (size rounded up), 0 if not from the pool */
    enum kind kind;
    HANDLE section;    /* code: until the section handle is closed */
    LONG views;
    SIZE_T chunk;      /* commit granule */
    ULONG64 committed[4]; /* one bit per chunk committed through us */
};

static struct slot slots[SLOTS];
static SRWLOCK lock = SRWLOCK_INIT;
static unsigned created, failed, unwind_tables, refused_commits;

/* The pool: [pool, pool + pool_size), handed out from pool_next; freed spans
 * go to a first-fit list (SLOTS entries are plenty: one per live slot). */
static BYTE *pool;
static SIZE_T pool_size, pool_next, pool_peak;
static struct { SIZE_T at, span; } holes[SLOTS];
static unsigned hole_count;
static int pool_tried;

static HANDLE (WINAPI *real_CreateFileMappingW)(HANDLE, LPSECURITY_ATTRIBUTES, DWORD, DWORD, DWORD, LPCWSTR);
static LPVOID (WINAPI *real_MapViewOfFile)(HANDLE, DWORD, DWORD, DWORD, SIZE_T);
static BOOL (WINAPI *real_UnmapViewOfFile)(LPCVOID);
static LPVOID (WINAPI *real_VirtualAlloc)(LPVOID, SIZE_T, DWORD, DWORD);
static BOOL (WINAPI *real_VirtualFree)(LPVOID, SIZE_T, DWORD);
static BOOL (WINAPI *real_VirtualProtect)(LPVOID, SIZE_T, DWORD, PDWORD);
static BOOL (WINAPI *real_CloseHandle)(HANDLE);
static BOOL (WINAPI *real_GlobalMemoryStatusEx)(LPMEMORYSTATUSEX);
static PVOID (WINAPI *real_AddVectoredExceptionHandler)(ULONG, PVECTORED_EXCEPTION_HANDLER);
static PVOID fault_watch;
static BOOL (WINAPI *real_WriteProcessMemory)(HANDLE, LPVOID, LPCVOID, SIZE_T, SIZE_T *);
static unsigned self_writes;

void log_line(const char *text)
{
    HANDLE f = CreateFileA("jitmap.log", FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD n;
    if (f == INVALID_HANDLE_VALUE) return;
    WriteFile(f, text, lstrlenA(text), &n, NULL);
    WriteFile(f, "\r\n", 2, &n, NULL);
    real_CloseHandle(f);
}

/* Called with the lock held. */
static void reserve_pool(void)
{
    static const unsigned gib[] = { 64, 48, 32, 24, 16 };
    char text[128];
    unsigned i;

    pool_tried = 1;
    for (i = 0; i < sizeof(gib) / sizeof(*gib) && !pool; i++) {
        pool_size = (SIZE_T)gib[i] << 30;
        pool = real_VirtualAlloc(NULL, pool_size, MEM_RESERVE | MEM_TOP_DOWN, PAGE_EXECUTE_READWRITE);
    }
    if (!pool) pool_size = 0;
    wsprintfA(text, "jitmap: pool %u GiB at %p", (unsigned)(pool_size >> 30), pool);
    log_line(text);
}

/* A span of the pool, or NULL. Called with the lock held. */
static BYTE *pool_take(SIZE_T span)
{
    unsigned i;

    if (!pool_tried) reserve_pool();
    if (!pool) return NULL;
    for (i = 0; i < hole_count; i++) {
        if (holes[i].span < span) continue;
        BYTE *p = pool + holes[i].at;
        holes[i].at += span;
        holes[i].span -= span;
        if (!holes[i].span) holes[i] = holes[--hole_count];
        return p;
    }
    if (span > pool_size - pool_next) return NULL;
    pool_next += span;
    if (pool_next > pool_peak) pool_peak = pool_next;
    return pool + pool_next - span;
}

/* Gives a span back, decommitted. Called with the lock held. */
static void pool_give(BYTE *p, SIZE_T span)
{
    SIZE_T at = (SIZE_T)(p - pool);
    unsigned i;

    real_VirtualFree(p, span, MEM_DECOMMIT);
    if (at + span == pool_next) {
        pool_next = at;
        /* a hole now at the end shrinks it further */
        for (i = 0; i < hole_count; i++)
            if (holes[i].at + holes[i].span == pool_next) {
                pool_next = holes[i].at;
                holes[i] = holes[--hole_count];
                i = (unsigned)-1;
            }
        return;
    }
    for (i = 0; i < hole_count; i++) {
        if (holes[i].at + holes[i].span == at) { holes[i].span += span; return; }
        if (at + span == holes[i].at) { holes[i].at = at; holes[i].span += span; return; }
    }
    if (hole_count < SLOTS) holes[hole_count++].at = at, holes[hole_count - 1].span = span;
}

/* Memory for a slot: from the pool, else its own reservation. Lock held. */
static BYTE *slot_memory(struct slot *s, SIZE_T size, DWORD protect)
{
    SIZE_T span = (size + POOL_ALIGN - 1) & ~(POOL_ALIGN - 1);
    BYTE *p = pool_take(span);

    s->span = p ? span : 0;
    s->chunk = s->kind == CODE ? CODE_CHUNK : UNWIND_CHUNK;
    ZeroMemory(s->committed, sizeof(s->committed));
    if (!p) p = real_VirtualAlloc(NULL, size, MEM_RESERVE, protect);
    return p;
}

static void slot_release(struct slot *s)
{
    if (s->span) pool_give(s->base, s->span);
    else real_VirtualFree(s->base, 0, MEM_RELEASE);
    s->base = NULL;
    s->span = 0;
}

static struct slot *by_section(HANDLE h)
{
    for (unsigned i = 0; i < SLOTS; i++)
        if (slots[i].kind == CODE && slots[i].section == h) return &slots[i];
    return NULL;
}

static struct slot *free_slot(void)
{
    for (unsigned i = 0; i < SLOTS; i++)
        if (slots[i].kind == FREE) return &slots[i];
    return NULL;
}

/* The slot whose memory holds p (within its span when it came from the pool). */
static struct slot *by_address(const void *p)
{
    for (unsigned i = 0; i < SLOTS; i++) {
        SIZE_T extent = slots[i].span ? slots[i].span : slots[i].size;
        if (slots[i].kind != FREE && slots[i].base && (const BYTE *)p >= slots[i].base &&
            (const BYTE *)p < slots[i].base + extent)
            return &slots[i];
    }
    return NULL;
}

static int in_pool(const void *p)
{
    return pool && (const BYTE *)p >= pool && (const BYTE *)p < pool + pool_size;
}


/* Venture expects its guest memory inside one 1 TiB arena reservation. The
 * console has no room for one, so Venture falls back to many reservations,
 * and a guest mapping can span two of them. Windows refuses a commit, protect
 * or decommit across a reservation boundary (ERROR_INVALID_ADDRESS) where
 * Linux and the arena don't care: Unity's first 256 KiB mapping failed that
 * way. When Wine refuses a range for that reason, it is done again piece by
 * piece, each piece a run VirtualQuery reports inside one reservation. A piece
 * that isn't reserved at all still fails the call. */
static unsigned seams;
/* diagnostics: the exe's commits and decommits outside the pool, by where they land */
static volatile LONG n_commit[3], n_decommit[3], n_pool_commit;
/* Commits and decommits outside Wine's area (the guest arena): how big, and the time they take. */
static volatile LONG n_size[2][4];
static volatile LONG64 t_other[2];
static int size_bucket(SIZE_T b) { return b <= 0x1000 ? 0 : b <= 0x10000 ? 1 : b <= 0x100000 ? 2 : 3; }
static LONG64 ticks(void) { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
static int where(const void *p) { ULONG_PTR a = (ULONG_PTR)p; return a >= 0xf000000000ull && a < 0x10000000000ull ? 1 : a >= 0x1000000000ull && a < 0x1400000000ull ? 0 : 2; }

enum op { COMMIT, PROTECT, DECOMMIT };

static BOOL by_pieces(enum op op, BYTE *p, SIZE_T bytes, DWORD protect, PDWORD old)
{
    BYTE *at = (BYTE *)((ULONG_PTR)p & ~(ULONG_PTR)0xfff), *end = p + bytes;
    int first = 1;

    while (at < end) {
        MEMORY_BASIC_INFORMATION info;
        SIZE_T piece;
        DWORD was;

        if (!VirtualQuery(at, &info, sizeof(info)) || info.State == MEM_FREE) {
            SetLastError(ERROR_INVALID_ADDRESS);
            return FALSE;
        }
        piece = (BYTE *)info.BaseAddress + info.RegionSize - at;
        if (piece > (SIZE_T)(end - at)) piece = end - at;
        if (op == COMMIT ? !real_VirtualAlloc(at, piece, MEM_COMMIT, protect)
            : op == PROTECT ? !real_VirtualProtect(at, piece, protect, &was)
            : !real_VirtualFree(at, piece, MEM_DECOMMIT))
            return FALSE;
        if (op == PROTECT && first && old) *old = was;
        first = 0;
        at += piece;
    }
    InterlockedIncrement((LONG *)&seams);
    return TRUE;
}

static BOOL WINAPI hook_VirtualProtect(LPVOID p, SIZE_T bytes, DWORD protect, PDWORD old)
{
    if (real_VirtualProtect(p, bytes, protect, old)) return TRUE;
    if (GetLastError() != ERROR_INVALID_ADDRESS || !p || !bytes) return FALSE;
    return by_pieces(PROTECT, p, bytes, protect, old);
}

static HANDLE WINAPI hook_CreateFileMappingW(HANDLE file, LPSECURITY_ATTRIBUTES sa, DWORD protect,
                                             DWORD high, DWORD low, LPCWSTR name)
{
    SIZE_T size = (SIZE_T)high << 32 | low;
    struct slot *s;
    HANDLE h;

    if (file != INVALID_HANDLE_VALUE || name || (protect & 0xff) != PAGE_EXECUTE_READWRITE ||
        !(protect & SEC_RESERVE) || !size)
        return real_CreateFileMappingW(file, sa, protect, high, low, name);
    /* any real handle will do: it only names the section until it's closed */
    if (!(h = CreateEventW(NULL, FALSE, FALSE, NULL))) return NULL;
    AcquireSRWLockExclusive(&lock);
    if ((s = free_slot())) {
        s->kind = CODE;
        s->size = size;
        s->span = 0;
        s->section = h;
        s->base = NULL;
        s->views = 0;
        created++;
    }
    ReleaseSRWLockExclusive(&lock);
    if (!s) {
        real_CloseHandle(h);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    return h;
}

static LPVOID WINAPI hook_MapViewOfFile(HANDLE h, DWORD access, DWORD high, DWORD low, SIZE_T bytes)
{
    SIZE_T offset = (SIZE_T)high << 32 | low;
    struct slot *s;
    BYTE *view = NULL;

    AcquireSRWLockExclusive(&lock);
    if (!(s = by_section(h))) {
        ReleaseSRWLockExclusive(&lock);
        return real_MapViewOfFile(h, access, high, low, bytes);
    }
    if (offset > s->size || bytes > s->size - offset) {
        SetLastError(ERROR_INVALID_PARAMETER);
    } else {
        if (!s->base) s->base = slot_memory(s, s->size, PAGE_EXECUTE_READWRITE);
        if (s->base) {
            s->views++;
            view = s->base + offset;
        } else {
            failed++;
            SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        }
    }
    ReleaseSRWLockExclusive(&lock);
    return view;
}

static BOOL WINAPI hook_UnmapViewOfFile(LPCVOID p)
{
    struct slot *s;

    AcquireSRWLockExclusive(&lock);
    if (!(s = by_address(p)) || s->kind != CODE) {
        ReleaseSRWLockExclusive(&lock);
        return real_UnmapViewOfFile(p);
    }
    if (--s->views <= 0) {
        slot_release(s);
        if (!s->section) s->kind = FREE;
    }
    ReleaseSRWLockExclusive(&lock);
    return TRUE;
}

static BOOL WINAPI hook_CloseHandle(HANDLE h)
{
    struct slot *s;

    AcquireSRWLockExclusive(&lock);
    if ((s = by_section(h))) {
        s->section = NULL;
        if (!s->base) s->kind = FREE;
    }
    ReleaseSRWLockExclusive(&lock);
    return real_CloseHandle(h);
}


static int chunk_bit(const struct slot *s, SIZE_T c) { return (int)((s->committed[c / 64] >> (c % 64)) & 1); }

/* Commits whole granules around [p, +bytes) of a slot, once each; NULL if
 * that failed (the caller then commits just the range). */
static LPVOID commit_chunks(struct slot *s, LPVOID p, SIZE_T bytes, DWORD protect)
{
    SIZE_T first, last, c, extent;
    BYTE *from, *to;
    int all = 1;

    AcquireSRWLockExclusive(&lock);
    if (s->kind == FREE || !s->base || !s->chunk) {
        ReleaseSRWLockExclusive(&lock);
        return NULL;
    }
    first = ((BYTE *)p - s->base) / s->chunk;
    last = ((BYTE *)p + bytes - 1 - s->base) / s->chunk;
    if (last >= sizeof(s->committed) * 8) {
        ReleaseSRWLockExclusive(&lock);
        return NULL;
    }
    for (c = first; c <= last && all; c++) all = chunk_bit(s, c);
    if (all) {
        ReleaseSRWLockExclusive(&lock);
        return p;
    }
    extent = s->size;
    from = s->base + first * s->chunk;
    to = s->base + (last + 1) * s->chunk;
    if (to > s->base + extent) to = s->base + extent;
    InterlockedIncrement(&n_pool_commit);
    if (!real_VirtualAlloc(from, to - from, MEM_COMMIT, protect)) {
        ReleaseSRWLockExclusive(&lock);
        return NULL;
    }
    for (c = first; c <= last; c++) s->committed[c / 64] |= 1ull << (c % 64);
    ReleaseSRWLockExclusive(&lock);
    return p;
}

/* A decommit inside a slot: its granules are no longer known committed. */
static void forget_chunks(struct slot *s, const BYTE *p, SIZE_T bytes)
{
    SIZE_T first, last, c;

    if (!s->chunk || !bytes) return;
    first = (SIZE_T)(p - s->base) / s->chunk;
    last = (SIZE_T)(p + bytes - 1 - s->base) / s->chunk;
    for (c = first; c <= last && c < sizeof(s->committed) * 8; c++) s->committed[c / 64] &= ~(1ull << (c % 64));
}

/* Once, when a huge reservation fails (Venture's guest arena): the address space's big pieces. */
static void log_map(SIZE_T wanted, DWORD type)
{
    static LONG once;
    BYTE *at = (BYTE *)0x10000;
    char text[200];

    if (InterlockedIncrement(&once) != 1) return;
    wsprintfA(text, "jitmap: a %u GiB reservation failed (type %#x); regions of 1 GiB and more:", (unsigned)(wanted >> 30),
              (unsigned)type);
    log_line(text);
    while ((ULONG_PTR)at < 0x7ffffffe0000ull) {
        MEMORY_BASIC_INFORMATION info;
        BYTE *start = at;
        DWORD state;
        PVOID base;

        if (!VirtualQuery(at, &info, sizeof(info))) break;
        state = info.State;
        base = info.AllocationBase;
        at = (BYTE *)info.BaseAddress + info.RegionSize;
        /* one line per allocation (reserved/committed) or per free gap */
        while ((ULONG_PTR)at < 0x7ffffffe0000ull && VirtualQuery(at, &info, sizeof(info)) &&
               (state == MEM_FREE ? info.State == MEM_FREE : info.State != MEM_FREE && info.AllocationBase == base))
            at = (BYTE *)info.BaseAddress + info.RegionSize;
        if ((SIZE_T)(at - start) >= ((SIZE_T)1 << 30)) {
            wsprintfA(text, "jitmap:   %p-%p %u GiB %s", start, at, (unsigned)((SIZE_T)(at - start) >> 30),
                      state == MEM_FREE ? "free" : "used");
            log_line(text);
        }
    }
}

static LPVOID WINAPI hook_VirtualAlloc(LPVOID p, SIZE_T bytes, DWORD type, DWORD protect)
{
    struct slot *s;
    LPVOID result;

    /* Dynarmic's unwind table: a plain read-write reservation this size comes
     * from nothing else in the exe (Venture's own reservations are no-access). */
    if (!p && type == MEM_RESERVE && protect == PAGE_READWRITE && bytes >= UNWIND_MIN) {
        SIZE_T size = bytes < UNWIND_CAP ? bytes : UNWIND_CAP;

        AcquireSRWLockExclusive(&lock);
        if ((s = free_slot())) {
            s->kind = UNWIND;
            s->size = size;
            s->section = NULL;
            s->views = 0;
            s->base = slot_memory(s, size, PAGE_READWRITE);
            if (s->base) unwind_tables++;
            else s->kind = FREE;
        }
        result = s ? s->base : NULL;
        ReleaseSRWLockExclusive(&lock);
        if (!result) SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return result;
    }
    if (p && (type & MEM_COMMIT)) {
        int code = 0, refuse = 0;

        AcquireSRWLockShared(&lock);
        if ((s = by_address(p))) {
            code = s->kind == CODE;
            /* a commit stays inside its slot: past it lies another thread's memory */
            refuse = (const BYTE *)p + bytes > s->base + s->size || (const BYTE *)p + bytes < (const BYTE *)p;
        } else if (in_pool(p)) {
            refuse = 1;
        }
        ReleaseSRWLockShared(&lock);
        if (refuse) {
            if (InterlockedIncrement((LONG *)&refused_commits) <= 16) {
                char text[160];
                wsprintfA(text, "jitmap: commit refused at %p, %u bytes (%s slot at %p, %u bytes)", p, (unsigned)bytes,
                          !s ? "no" : s->kind == CODE ? "code" : "unwind", s ? s->base : NULL, s ? (unsigned)s->size : 0);
                log_line(text);
            }
            SetLastError(ERROR_INVALID_ADDRESS);
            return NULL;
        }
        /* a commit through either view is a commit of the one reservation, executable */
        if (code) protect = PAGE_EXECUTE_READWRITE;
        if (s && type == MEM_COMMIT && bytes && (result = commit_chunks(s, p, bytes, protect)))
            return result;
    }
    if ((type & MEM_RESERVE) && bytes >= ((SIZE_T)256 << 30)) {
        result = real_VirtualAlloc(p, bytes, type, protect);
        if (!result) {
            DWORD error = GetLastError();
            log_map(bytes, type);
            SetLastError(error);
        }
        return result;
    }
    if (p && (type & MEM_COMMIT)) InterlockedIncrement(&n_commit[where(p)]);
    if (p && (type & MEM_COMMIT) && where(p) == 2) {
        LONG64 began = ticks();
        result = real_VirtualAlloc(p, bytes, type, protect);
        InterlockedExchangeAdd64(&t_other[0], ticks() - began);
        InterlockedIncrement(&n_size[0][size_bucket(bytes)]);
    } else
        result = real_VirtualAlloc(p, bytes, type, protect);
    if (!result && p && type == MEM_COMMIT && bytes && GetLastError() == ERROR_INVALID_ADDRESS &&
        by_pieces(COMMIT, p, bytes, protect, NULL))
        return p;
    if (!result && (type & MEM_COMMIT)) {
        static LONG logged;
        if (InterlockedIncrement(&logged) <= 16) {
            DWORD error = GetLastError();
            MEMORY_BASIC_INFORMATION info = { 0 };
            char text[240];

            if (p) VirtualQuery(p, &info, sizeof(info));
            wsprintfA(text, "jitmap: commit failed at %p, %u bytes, type %#x, protect %#x: error %u "
                      "(there: base %p alloc %p size %u state %#x protect %#x)", p, (unsigned)bytes, (unsigned)type,
                      (unsigned)protect, (unsigned)error, info.BaseAddress, info.AllocationBase,
                      (unsigned)info.RegionSize, (unsigned)info.State, (unsigned)info.Protect);
            log_line(text);
            SetLastError(error);
        }
    }
    return result;
}

static BOOL WINAPI hook_VirtualFree(LPVOID p, SIZE_T bytes, DWORD type)
{
    struct slot *s;

    AcquireSRWLockExclusive(&lock);
    s = p ? by_address(p) : NULL;
    if (s && s->kind == UNWIND && (type & MEM_RELEASE)) {
        if ((BYTE *)p != s->base) {
            ReleaseSRWLockExclusive(&lock);
            SetLastError(ERROR_INVALID_ADDRESS);
            return FALSE;
        }
        slot_release(s);
        s->kind = FREE;
        ReleaseSRWLockExclusive(&lock);
        return TRUE;
    }
    if (s && type == MEM_DECOMMIT) forget_chunks(s, p, bytes ? bytes : s->size);
    if (s && (type & MEM_RELEASE)) {
        /* code memory goes with its views, not by VirtualFree */
        ReleaseSRWLockExclusive(&lock);
        SetLastError(ERROR_INVALID_ADDRESS);
        return FALSE;
    }
    ReleaseSRWLockExclusive(&lock);
    if (type == MEM_DECOMMIT && p) InterlockedIncrement(&n_decommit[where(p)]);
    if (type == MEM_DECOMMIT && p && where(p) == 2) {
        LONG64 began = ticks();
        BOOL ok = real_VirtualFree(p, bytes, type);
        InterlockedExchangeAdd64(&t_other[1], ticks() - began);
        InterlockedIncrement(&n_size[1][size_bucket(bytes)]);
        if (ok) return TRUE;
    } else if (real_VirtualFree(p, bytes, type)) return TRUE;
    if (type != MEM_DECOMMIT || !p || !bytes || GetLastError() != ERROR_INVALID_ADDRESS) return FALSE;
    return by_pieces(DECOMMIT, p, bytes, 0, NULL);
}

static BOOL WINAPI hook_GlobalMemoryStatusEx(LPMEMORYSTATUSEX status)
{
    const DWORDLONG total = (DWORDLONG)8 << 30, avail = (DWORDLONG)6 << 30;

    if (!real_GlobalMemoryStatusEx(status)) return FALSE;
    if (status->ullTotalPageFile < total || status->ullAvailPageFile < avail) {
        status->ullTotalPhys = status->ullTotalPageFile = total;
        status->ullAvailPhys = status->ullAvailPageFile = avail;
        status->dwMemoryLoad = 25;
    }
    return TRUE;
}


/* Diagnostics: the first access violations in the process, with what Wine
 * says is at the address. Venture's own handlers still get every one. */
static LONG WINAPI watch_faults(EXCEPTION_POINTERS *e)
{
    static LONG logged;
    EXCEPTION_RECORD *r = e->ExceptionRecord;

    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2 &&
        InterlockedIncrement(&logged) <= 24) {
        MEMORY_BASIC_INFORMATION info = { 0 };
        void *at = (void *)r->ExceptionInformation[1];
        char text[240];

        VirtualQuery(at, &info, sizeof(info));
        wsprintfA(text, "jitmap: fault %s %p at rip %p (there: base %p alloc %p size %u state %#x protect %#x)",
                  r->ExceptionInformation[0] == 1 ? "writing" : r->ExceptionInformation[0] == 8 ? "running" : "reading",
                  at, r->ExceptionAddress, info.BaseAddress, info.AllocationBase, (unsigned)info.RegionSize,
                  (unsigned)info.State, (unsigned)info.Protect);
        log_line(text);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

/* Keeps the fault log ahead of handlers the exe adds first. */
static PVOID WINAPI hook_AddVectoredExceptionHandler(ULONG first, PVECTORED_EXCEPTION_HANDLER handler)
{
    PVOID added = real_AddVectoredExceptionHandler(first, handler);

    if (first && fault_watch) {
        RemoveVectoredExceptionHandler(fault_watch);
        fault_watch = AddVectoredExceptionHandler(1, watch_faults);
    }
    return added;
}


/* Venture writes guest signal frames (il2cpp's GC stops its threads with
 * signals) through WriteProcessMemory on its own process. prospero-win sends
 * that to its in-title wineserver, which can't write process memory, so every
 * guest signal killed the game ("signal 11" at the frame address). Same-process
 * writes are a plain copy here, after the check Venture itself makes: committed
 * and writable. */
static BOOL writable(const BYTE *p, SIZE_T bytes)
{
    const BYTE *end = p + bytes;

    if (end < p) return FALSE;
    while (p < end) {
        MEMORY_BASIC_INFORMATION info;
        if (!VirtualQuery(p, &info, sizeof(info)) || info.State != MEM_COMMIT ||
            (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) ||
            !(info.Protect & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
            return FALSE;
        p = (const BYTE *)info.BaseAddress + info.RegionSize;
    }
    return TRUE;
}

static BOOL WINAPI hook_WriteProcessMemory(HANDLE process, LPVOID to, LPCVOID from, SIZE_T bytes, SIZE_T *written)
{
    if (process == GetCurrentProcess() || GetProcessId(process) == GetCurrentProcessId()) {
        if (written) *written = 0;
        if (!writable(to, bytes)) {
            SetLastError(ERROR_NOACCESS);
            return FALSE;
        }
        CopyMemory(to, from, bytes);
        if (written) *written = bytes;
        if (!self_writes++) log_line("jitmap: same-process WriteProcessMemory copies directly");
        return TRUE;
    }
    return real_WriteProcessMemory(process, to, from, bytes, written);
}

/* Venture's log. With its guest arena below 15 TiB (the console's address
 * space), the JIT's block cache statistics name every raw address one by one:
 * lines of tens of MB, again and again, 2 GB of log in 5 minutes of Open Brush.
 * Its log file (written in append mode: offset all ones) and stderr (the tile's
 * session log) get lines of at most LOG_LINE bytes, and the file stops at
 * LOG_CAP with a last line saying so. */
#define LOG_LINE 2048
#define LOG_CAP ((LONG64)64 << 20)
static BOOL (WINAPI *real_WriteFile)(HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED);
static volatile LONG64 log_bytes;
static HANDLE venture_log_file;       /* the file of Venture's --log, once it writes there */
void jitmap_watch(const char *text, DWORD n);
BOOL WINAPI hook_K32QueryWorkingSet(HANDLE process, PVOID buffer, DWORD size);
extern BOOL (WINAPI *real_K32QueryWorkingSet)(HANDLE, PVOID, DWORD);

/* Is this append-mode write to the file Venture was told to log to (--log "<path>")? Its name decides, once. */
static int is_venture_log(HANDLE file)
{
    static HANDLE checked;
    static WCHAR name[MAX_PATH];
    WCHAR path[1024];
    const WCHAR *line, *at, *base;
    DWORD got;
    int n = 0, length;

    if (file == venture_log_file) return 1;
    if (venture_log_file || file == checked) return 0;
    checked = file;
    if (!name[0]) {
        line = GetCommandLineW();
        if (!line || !(at = wcsstr(line, L"--log"))) return 0;
        for (at += 5; *at == L' ' || *at == L'='; at++) {}
        if (*at == L'"') for (at++; *at && *at != L'"' && n < MAX_PATH - 1; at++) name[n++] = *at;
        else for (; *at && *at != L' ' && n < MAX_PATH - 1; at++) name[n++] = *at;
        name[n] = 0;
        for (base = name, at = name; *at; at++) if (*at == L'\\' || *at == L'/') base = at + 1;
        if (base != name) MoveMemory(name, base, (lstrlenW(base) + 1) * sizeof(WCHAR));
    }
    got = GetFinalPathNameByHandleW(file, path, 1024, 0);
    length = lstrlenW(name);
    if (!length || !got || got >= 1024 || (int)got < length || lstrcmpiW(path + got - length, name) ||
        (got > (DWORD)length && path[got - length - 1] != L'\\' && path[got - length - 1] != L'/'))
        return 0;
    venture_log_file = file;
    return 1;
}

/* A line of ours in Venture's log, beside the lines it answers (jitmap.log when Venture's log isn't known yet) */
void venture_log(const char *text)
{
    static const char head[] = "ghostvr_jitmap: ";
    char line[LOG_LINE + 32];
    int n = lstrlenA(text);
    OVERLAPPED end = { 0 };
    DWORD put;

    if (!strncmp(text, "jitmap: ", 8)) text += 8, n -= 8;
    if (!venture_log_file || !real_WriteFile) {
        log_line(text);
        return;
    }
    if (n > LOG_LINE) n = LOG_LINE;
    CopyMemory(line, head, sizeof(head) - 1);
    CopyMemory(line + sizeof(head) - 1, text, n);
    n += sizeof(head) - 1;
    line[n++] = '\n';
    if (InterlockedExchangeAdd64(&log_bytes, n) >= LOG_CAP) return;
    end.Offset = end.OffsetHigh = MAXDWORD;
    real_WriteFile(venture_log_file, line, n, &put, &end);
}

static BOOL WINAPI hook_WriteFile(HANDLE file, LPCVOID data, DWORD bytes, LPDWORD written, LPOVERLAPPED overlapped)
{
    int log_file = overlapped && overlapped->Offset == MAXDWORD && overlapped->OffsetHigh == MAXDWORD;
    static const char cut[] = " [cut by ghostvr_jitmap]\n";
    char line[LOG_LINE + sizeof(cut)];

    if (!log_file && (bytes <= LOG_LINE || file != GetStdHandle(STD_ERROR_HANDLE)))
        return real_WriteFile(file, data, bytes, written, overlapped);
    if (log_file) {
        LONG64 before = InterlockedExchangeAdd64(&log_bytes, bytes > LOG_LINE ? LOG_LINE : bytes);
        if (before >= LOG_CAP) {
            if (written) *written = bytes;
            return TRUE;
        }
        if (before + (bytes > LOG_LINE ? LOG_LINE : bytes) >= LOG_CAP) {
            static const char full[] = "ghostvr_jitmap: log reached 64 MB, nothing more is written\n";
            DWORD n;
            real_WriteFile(file, full, sizeof(full) - 1, &n, overlapped);
            if (written) *written = bytes;
            return TRUE;
        }
    }
    if (log_file) log_file = 1 + is_venture_log(file);   /* 2: Venture's own log */
    if (bytes > LOG_LINE) {
        DWORD n;
        CopyMemory(line, data, LOG_LINE);
        CopyMemory(line + LOG_LINE, cut, sizeof(cut) - 1);
        if (!real_WriteFile(file, line, LOG_LINE + sizeof(cut) - 1, &n, overlapped)) return FALSE;
        if (written) *written = bytes;
        if (log_file == 2) jitmap_watch(data, LOG_LINE);
        return TRUE;
    }
    {
        BOOL ok = real_WriteFile(file, data, bytes, written, overlapped);
        DWORD error = GetLastError();
        if (log_file == 2) jitmap_watch(data, bytes);
        SetLastError(error);
        return ok;
    }
}

/* A game's expansion and asset files. Venture gives each to the game as a hard link, which a PS5 title can't make, and
 * then copies it (saves_migration.cpp publish_obb_file_locked) with libstdc++'s copy_file: 4096 bytes at a time, 4.4 MB
 * a second on a PS5. The Thrill of the Fight 2's 2.1 GB took 8 minutes behind a black screen (reports 616 and 671), and
 * a start that was closed began again. The app lays links Wine understands for the big ones (data/queststorage.js);
 * this copies the rest, and everything where those don't hold, in pieces of COPY_PIECE: after a refused hard link the
 * same thread opens the file and then its copy, and by the time the second open returns all but the last bytes are
 * there. Those are left to copy_file, which takes a copy of nothing for an error. */
#define COPY_PIECE ((DWORD)4 << 20)
#define COPY_WORTH ((LONG64)1 << 20)
static BOOL (WINAPI *real_CreateHardLinkW)(LPCWSTR, LPCWSTR, LPSECURITY_ATTRIBUTES);
static int (__cdecl *real_wopen)(const WCHAR *, int, ...);
static struct { DWORD thread; int in; WCHAR from[1024], to[1024]; } refused;

static BOOL WINAPI hook_CreateHardLinkW(LPCWSTR name, LPCWSTR existing, LPSECURITY_ATTRIBUTES sa)
{
    BOOL made = real_CreateHardLinkW(name, existing, sa);
    DWORD error = GetLastError();

    refused.thread = 0;
    if (!made && name && existing && lstrlenW(name) < 1024 && lstrlenW(existing) < 1024) {
        lstrcpyW(refused.from, existing);
        lstrcpyW(refused.to, name);
        refused.in = -1;
        refused.thread = GetCurrentThreadId();
    }
    SetLastError(error);
    return made;
}

static HANDLE handle_of(int fd)
{
    static intptr_t (__cdecl *of)(int);
    if (!of) of = (void *)GetProcAddress(GetModuleHandleW(L"ucrtbase.dll"), "_get_osfhandle");
    return of ? (HANDLE)of(fd) : INVALID_HANDLE_VALUE;
}

static void copy_ahead(HANDLE in, HANDLE out)
{
    LARGE_INTEGER size, zero = {0}, from, to;
    LONG64 left, all;
    DWORD start = GetTickCount();
    BYTE *piece;
    char text[160];

    if (in == INVALID_HANDLE_VALUE || out == INVALID_HANDLE_VALUE || !GetFileSizeEx(in, &size) || size.QuadPart < COPY_WORTH) return;
    if (!(piece = real_VirtualAlloc(NULL, COPY_PIECE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE))) return;
    all = left = (size.QuadPart - 1) & ~(LONG64)4095;
    while (left > 0) {
        DWORD want = left < COPY_PIECE ? (DWORD)left : COPY_PIECE, got = 0, put = 0;
        if (!ReadFile(in, piece, want, &got, NULL) || !got || !real_WriteFile(out, piece, got, &put, NULL) || put != got) break;
        left -= got;
    }
    real_VirtualFree(piece, 0, MEM_RELEASE);
    if (left || !SetFilePointerEx(in, zero, &from, FILE_CURRENT) || !SetFilePointerEx(out, zero, &to, FILE_CURRENT) ||
        from.QuadPart != all || to.QuadPart != all) {
        /* copy_file does all of it, as without us */
        SetFilePointerEx(in, zero, NULL, FILE_BEGIN);
        SetFilePointerEx(out, zero, NULL, FILE_BEGIN);
        SetEndOfFile(out);
        log_line("jitmap: an expansion file couldn't be copied in big pieces");
        return;
    }
    wsprintfA(text, "jitmap: copied an expansion file of %u MB in %u ms", (unsigned)(size.QuadPart >> 20), (unsigned)(GetTickCount() - start));
    log_line(text);
}

static int __cdecl hook_wopen(const WCHAR *path, int flags, int mode)
{
    int fd = real_wopen(path, flags, mode);

    if (fd < 0 || !path || !refused.thread || refused.thread != GetCurrentThreadId()) return fd;
    if ((flags & 3) == 0 && !lstrcmpW(path, refused.from)) refused.in = fd;
    else if ((flags & 3) == 1 && refused.in >= 0 && !lstrcmpW(path, refused.to)) {
        refused.thread = 0;
        copy_ahead(handle_of(refused.in), handle_of(fd));
    }
    return fd;
}

/* Ghost VR's Meta sign-in (app data/meta.js) in this tile's Venture data. Store games start Meta's platform,
 * which in Venture needs a signed-in account (without one its init fails "unauthenticated" and Batman: Arkham
 * Shadow stops at its terms page). The app keeps one sign-in in <data>/meta: `account` (the key), session.json
 * (Venture's SecretStore v2 contents) and index.json (its account index). At every start this copies them into
 * %LOCALAPPDATA%\Venture\accounts, so every Quest tile has the account; with no sign-in, the accounts there go
 * (Venture would adopt a session file left without an index). The session file is the contents behind
 * META_MAGIC: Venture reads it through CryptUnprotectData, which hook_CryptUnprotectData answers for that
 * marker (DPAPI under Wine is a key made from the user name; nothing to call from DllMain). */
#define META_MAGIC "GVMETA1\n"
#define META_DIR L"Z:\\data\\ghostvr\\meta"
static BOOL (WINAPI *real_CryptUnprotectData)(DATA_BLOB *, LPWSTR *, DATA_BLOB *, PVOID, CRYPTPROTECT_PROMPTSTRUCT *, DWORD, DATA_BLOB *);

static BOOL WINAPI hook_CryptUnprotectData(DATA_BLOB *in, LPWSTR *description, DATA_BLOB *entropy, PVOID reserved,
                                           CRYPTPROTECT_PROMPTSTRUCT *prompt, DWORD flags, DATA_BLOB *out)
{
    const DWORD magic = sizeof(META_MAGIC) - 1;
    if (in && out && in->pbData && in->cbData > magic && !memcmp(in->pbData, META_MAGIC, magic)) {
        DWORD n = in->cbData - magic;
        out->pbData = LocalAlloc(LMEM_FIXED, n);
        if (!out->pbData) return FALSE;
        CopyMemory(out->pbData, in->pbData + magic, n);
        out->cbData = n;
        if (description) *description = NULL;
        return TRUE;
    }
    return real_CryptUnprotectData ? real_CryptUnprotectData(in, description, entropy, reserved, prompt, flags, out) : FALSE;
}

static DWORD meta_read(const WCHAR *path, char *buffer, DWORD capacity)
{
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD got = 0;
    if (file == INVALID_HANDLE_VALUE) return 0;
    if (!ReadFile(file, buffer, capacity, &got, NULL)) got = 0;
    real_CloseHandle(file);
    return got < capacity ? got : 0;
}

static BOOL meta_write(const WCHAR *path, const void *head, DWORD head_size, const void *body, DWORD body_size)
{
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD n;
    BOOL ok;
    if (file == INVALID_HANDLE_VALUE) return FALSE;
    ok = (!head_size || (WriteFile(file, head, head_size, &n, NULL) && n == head_size)) &&
         WriteFile(file, body, body_size, &n, NULL) && n == body_size;
    real_CloseHandle(file);
    return ok;
}

static BOOL meta_key(const WCHAR *name)
{
    int i;
    for (i = 0; i < 12; i++)
        if (!((name[i] >= L'0' && name[i] <= L'9') || (name[i] >= L'a' && name[i] <= L'f'))) return FALSE;
    return name[12] == 0;
}

/* Venture copies a game's expansion and asset files into <game>\.obb\<account> when the console can't
 * hard-link them (prospero-win can't: 26 GB, half an hour, for Arkham Shadow), and keys the view and its
 * records by account. Signing in or out would copy it all again, so the view another account made moves
 * to this one: same files, same file ids, so Venture's copy records still match. */
static void meta_view(const WCHAR *account)
{
    const WCHAR *line = GetCommandLineW(), *at = line ? wcsstr(line, L"--game") : NULL;
    WCHAR game[MAX_PATH], views[MAX_PATH + 16], from[MAX_PATH + 64], to[MAX_PATH + 64];
    WIN32_FIND_DATAW found;
    HANDLE search;
    int n = 0;
    DWORD attributes;
    char text[160];

    if (!at) return;
    for (at += 6; *at == L' ' || *at == L'='; at++) {}
    if (*at == L'"') for (at++; *at && *at != L'"' && n < MAX_PATH - 1; at++) game[n++] = *at;
    else for (; *at && *at != L' ' && n < MAX_PATH - 1; at++) game[n++] = *at;
    game[n] = 0;
    if (!n) return;
    wsprintfW(views, L"%s\\.obb", game);
    wsprintfW(to, L"%s\\%s", views, account);
    attributes = GetFileAttributesW(to);
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY)) return;
    wsprintfW(from, L"%s\\*", views);
    search = FindFirstFileW(from, &found);
    if (search == INVALID_HANDLE_VALUE) return;
    do {
        static const WCHAR *const sidecars[] = { L".copies.json", L".published.json" };
        unsigned i;
        if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !lstrcmpW(found.cFileName, account) ||
            (lstrcmpW(found.cFileName, L"local") && !meta_key(found.cFileName))) continue;
        wsprintfW(from, L"%s\\%s", views, found.cFileName);
        if (!MoveFileW(from, to)) break;
        for (i = 0; i < 2; i++) {
            WCHAR a[MAX_PATH + 64], b[MAX_PATH + 64];
            wsprintfW(a, L"%s\\%s%s", views, found.cFileName, sidecars[i]);
            wsprintfW(b, L"%s\\%s%s", views, account, sidecars[i]);
            DeleteFileW(b);
            MoveFileW(a, b);
        }
        wsprintfA(text, "jitmap: expansion-file copy moved from %ls to %ls", found.cFileName, account);
        log_line(text);
        break;
    } while (FindNextFileW(search, &found));
    FindClose(search);
}

static void meta_sync(void)
{
    static char session[65536], index[16384];
    char key_text[32], text[160];
    WCHAR local[MAX_PATH], accounts[MAX_PATH + 32], path[MAX_PATH + 96], key[16];
    DWORD key_size = meta_read(META_DIR L"\\account", key_text, sizeof key_text), session_size, index_size;
    int i;

    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) return;
    wsprintfW(accounts, L"%s\\Venture\\accounts", local);
    for (i = 0; i < 12 && i < (int)key_size; i++) key[i] = (WCHAR)(unsigned char)key_text[i];
    key[i] = 0;
    session_size = meta_read(META_DIR L"\\session.json", session, sizeof session);
    index_size = meta_read(META_DIR L"\\index.json", index, sizeof index);
    if (key_size >= 12 && meta_key(key) && session_size && index_size) {
        wsprintfW(path, L"%s\\Venture", local);
        CreateDirectoryW(path, NULL);
        CreateDirectoryW(accounts, NULL);
        wsprintfW(path, L"%s\\%s", accounts, key);
        CreateDirectoryW(path, NULL);
        wsprintfW(path, L"%s\\%s\\session.dpapi", accounts, key);
        if (meta_write(path, META_MAGIC, sizeof(META_MAGIC) - 1, session, session_size)) {
            wsprintfW(path, L"%s\\index.json", accounts);
            meta_write(path, NULL, 0, index, index_size);
            wsprintfA(text, "jitmap: Meta account %ls from Ghost VR's sign-in", key);
        } else {
            wsprintfA(text, "jitmap: Meta account %ls could not be written (%lu)", key, GetLastError());
        }
        log_line(text);
        meta_view(key);
        SecureZeroMemory(session, sizeof session);
        return;
    }
    /* Signed out: the accounts Ghost VR put here go, and Venture runs with none ("local"). */
    {
        WIN32_FIND_DATAW found;
        HANDLE search;
        unsigned removed = 0;
        wsprintfW(path, L"%s\\*", accounts);
        search = FindFirstFileW(path, &found);
        if (search != INVALID_HANDLE_VALUE) {
            do {
                if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !meta_key(found.cFileName)) continue;
                wsprintfW(path, L"%s\\%s\\session.dpapi", accounts, found.cFileName);
                DeleteFileW(path);
                wsprintfW(path, L"%s\\%s", accounts, found.cFileName);
                removed += RemoveDirectoryW(path) != 0;
            } while (FindNextFileW(search, &found));
            FindClose(search);
        }
        wsprintfW(path, L"%s\\index.json", accounts);
        DeleteFileW(path);
        if (removed) {
            wsprintfA(text, "jitmap: no Meta sign-in in Ghost VR; %u account(s) removed", removed);
            log_line(text);
        }
    }
    meta_view(L"local");
}

static const struct {
    const char *name;
    void *hook;
    void **real;
} hooks[] = {
    { "CreateFileMappingW", hook_CreateFileMappingW, (void **)&real_CreateFileMappingW },
    { "MapViewOfFile", hook_MapViewOfFile, (void **)&real_MapViewOfFile },
    { "UnmapViewOfFile", hook_UnmapViewOfFile, (void **)&real_UnmapViewOfFile },
    { "VirtualAlloc", hook_VirtualAlloc, (void **)&real_VirtualAlloc },
    { "VirtualFree", hook_VirtualFree, (void **)&real_VirtualFree },
    { "VirtualProtect", hook_VirtualProtect, (void **)&real_VirtualProtect },
    { "CloseHandle", hook_CloseHandle, (void **)&real_CloseHandle },
    { "GlobalMemoryStatusEx", hook_GlobalMemoryStatusEx, (void **)&real_GlobalMemoryStatusEx },
    { "WriteProcessMemory", hook_WriteProcessMemory, (void **)&real_WriteProcessMemory },
    { "AddVectoredExceptionHandler", hook_AddVectoredExceptionHandler, (void **)&real_AddVectoredExceptionHandler },
    { "WriteFile", hook_WriteFile, (void **)&real_WriteFile },
    { "CryptUnprotectData", hook_CryptUnprotectData, (void **)&real_CryptUnprotectData },
    { "CreateHardLinkW", hook_CreateHardLinkW, (void **)&real_CreateHardLinkW },
    { "_wopen", hook_wopen, (void **)&real_wopen },
    { "K32QueryWorkingSet", hook_K32QueryWorkingSet, (void **)&real_K32QueryWorkingSet },
};
#define HOOKS (sizeof(hooks) / sizeof(*hooks))

void *convert_hook(const char *name, void ***real);
void convert_defaults(void);
void obbview_start(void);

/* Point the exe's imports of the hooked functions here. Its import table is
 * resolved before any DllMain runs; its own code runs after. */
static unsigned patch_exe(void)
{
    BYTE *exe = (BYTE *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(exe + ((IMAGE_DOS_HEADER *)exe)->e_lfanew);
    IMAGE_DATA_DIRECTORY *dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    IMAGE_IMPORT_DESCRIPTOR *d;
    unsigned patched = 0;

    for (d = (IMAGE_IMPORT_DESCRIPTOR *)(exe + dir->VirtualAddress); d->Name; d++) {
        IMAGE_THUNK_DATA64 *names = (IMAGE_THUNK_DATA64 *)(exe + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        IMAGE_THUNK_DATA64 *iat = (IMAGE_THUNK_DATA64 *)(exe + d->FirstThunk);

        for (; names->u1.AddressOfData; names++, iat++) {
            const char *name;
            unsigned i;

            if (IMAGE_SNAP_BY_ORDINAL64(names->u1.Ordinal)) continue;
            name = (const char *)((IMAGE_IMPORT_BY_NAME *)(exe + names->u1.AddressOfData))->Name;
            for (i = 0; i < HOOKS; i++) {
                DWORD old;
                if (lstrcmpA(name, hooks[i].name)) continue;
                if (!*hooks[i].real) *hooks[i].real = (void *)iat->u1.Function;
                if (!VirtualProtect(&iat->u1.Function, sizeof(iat->u1.Function), PAGE_READWRITE, &old)) continue;
                iat->u1.Function = (ULONGLONG)hooks[i].hook;
                VirtualProtect(&iat->u1.Function, sizeof(iat->u1.Function), old, &old);
                patched++;
            }
            {
                /* convert.c: the converter, run in the game's JVM */
                void **real, *hook = convert_hook(name, &real);
                DWORD old;
                if (hook && VirtualProtect(&iat->u1.Function, sizeof(iat->u1.Function), PAGE_READWRITE, &old)) {
                    if (!*real) *real = (void *)iat->u1.Function;
                    iat->u1.Function = (ULONGLONG)hook;
                    VirtualProtect(&iat->u1.Function, sizeof(iat->u1.Function), old, &old);
                    patched++;
                }
            }
        }
    }
    return patched;
}


static DWORD WINAPI report_counts(LPVOID unused)
{
    for (unsigned t = 10;; t += 10) {
        char text[220];
        Sleep(10000);
        LARGE_INTEGER hz;
        QueryPerformanceFrequency(&hz);
        wsprintfA(text, "jitmap: %us commits area %ld heap %ld other %ld pool %ld; decommits area %ld heap %ld other %ld",
                  t, n_commit[0], n_commit[1], n_commit[2], n_pool_commit, n_decommit[0], n_decommit[1], n_decommit[2]);
        log_line(text);
        wsprintfA(text, "jitmap: %us other commits %ld/%ld/%ld/%ld (<=4K/64K/1M/more) %u ms; decommits %ld/%ld/%ld/%ld %u ms",
                  t, n_size[0][0], n_size[0][1], n_size[0][2], n_size[0][3], (unsigned)(t_other[0] * 1000 / hz.QuadPart),
                  n_size[1][0], n_size[1][1], n_size[1][2], n_size[1][3], (unsigned)(t_other[1] * 1000 / hz.QuadPart));
        log_line(text);
    }
    return 0;
}

__declspec(dllexport) unsigned ghostvr_jitmap_sections(void)
{
    return created;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    char text[200];
    unsigned i, patched, missing = 0;

    if (reason == DLL_PROCESS_DETACH && (created || unwind_tables)) {
        wsprintfA(text, "jitmap: %u code sections, %u unwind tables, %u reservations failed, %u commits refused, "
                  "pool peak %u MiB, %u calls split at reservation seams", created, unwind_tables, failed, refused_commits,
                  (unsigned)(pool_peak >> 20), seams);
        log_line(text);
    }
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(instance);
    fault_watch = AddVectoredExceptionHandler(1, watch_faults);
    CloseHandle(CreateThread(NULL, 0, report_counts, NULL, 0, NULL));
    patched = patch_exe();
    for (i = 0; i < HOOKS; i++) missing += !*hooks[i].real;
    /* the hooks call the real functions, so every one must be known */
    if (!real_CloseHandle) real_CloseHandle = CloseHandle;
    if (!real_VirtualAlloc) real_VirtualAlloc = VirtualAlloc;
    if (!real_VirtualFree) real_VirtualFree = VirtualFree;
    if (!real_VirtualProtect) real_VirtualProtect = VirtualProtect;
    if (!real_MapViewOfFile) real_MapViewOfFile = MapViewOfFile;
    if (!real_UnmapViewOfFile) real_UnmapViewOfFile = UnmapViewOfFile;
    if (!real_CreateFileMappingW) real_CreateFileMappingW = CreateFileMappingW;
    if (!real_GlobalMemoryStatusEx) real_GlobalMemoryStatusEx = GlobalMemoryStatusEx;
    if (!real_WriteProcessMemory) real_WriteProcessMemory = WriteProcessMemory;
    if (!real_WriteFile) real_WriteFile = WriteFile;
    convert_defaults();
    if (!real_AddVectoredExceptionHandler) real_AddVectoredExceptionHandler = AddVectoredExceptionHandler;
    /* Venture's portable block cache (an ~800 MB .vpc per game, read at start and used all run)
     * fills the console's file cache until the kernel drops ShellCore code pages; a page holding
     * ShadowMountPlus's launchApp hook comes back without it, and every folder app then fails to
     * start (LNC 0x80940033) until SMP is reloaded. Measured 11-08: with the cache, the hooks went
     * within 37 s and 216 s; without it, none in 5 minutes, at the same 40 fps (research/09-smp-launch-hook.md).
     * DllMain runs before the exe's CRT reads its environment. A value already set wins.
     * After the real_* pointers: log_line closes through real_CloseHandle. */
    if (!GetEnvironmentVariableA("VENTURE_JIT_PTC", text, sizeof text)) {
        SetEnvironmentVariableA("VENTURE_JIT_PTC", "0");
        log_line("jitmap: VENTURE_JIT_PTC=0 (portable block cache off)");
    }
    /* The guest is a Quest 3 (Venture's device identity), so it gets a Quest 3's eye size. By default
     * Venture hands games the host's recommendation, and PS5XR's is 3400x3468 (the 2000x2040 panel x1.7
     * for the lenses): 2.6x the pixels the game was tuned for, with Meta's foveated (subsampled) images
     * given back full size. Batman: Arkham Shadow's loading screen ran 17-20 fps GPU-bound (23 ms) at it.
     * 2064x2208 is Quest 3's own recommended eye buffer (display_override.h: per-eye size). */
    if (!GetEnvironmentVariableA("VENTURE_RESOLUTION", text, sizeof text)) {
        SetEnvironmentVariableA("VENTURE_RESOLUTION", "2064x2208");
        log_line("jitmap: VENTURE_RESOLUTION=2064x2208 (Quest 3 eye size)");
    }
    /* Venture 0.2.2 on divides the size it tells a game by the game's own multiplier (xr/eye_scale.h), because a
     * PC headset's recommendation has supersampling in it. Ours is what a Quest 3 tells games, so a game that asks
     * for 1.3x means 1.3x of it: told less, it would draw fewer pixels than on a Quest. */
    if (!GetEnvironmentVariableA("VENTURE_EYE_SCALE", text, sizeof text)) SetEnvironmentVariableA("VENTURE_EYE_SCALE", "off");
    meta_sync();
    obbview_start();
    wsprintfA(text, "jitmap: %u imports patched, %u hooked functions not imported", patched, missing);
    log_line(text);
    return TRUE;
}
