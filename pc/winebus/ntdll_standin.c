/* Stand-in for ntdll.prx's exports that winebus's Unix side imports, so the
 * module links as prospero-win's link_prx links it against ntdll.shared.elf:
 * the PS5 loader binds these names to the real ntdll.prx at load. */
#include <stddef.h>
void *malloc(size_t n) { return 0; }
void *calloc(size_t n, size_t s) { return 0; }
void *realloc(void *p, size_t n) { return 0; }
void free(void *p) {}
int __wine_dbg_header(int cls, void *channel, const char *function) { return 0; }
int __wine_dbg_output(const char *str) { return 0; }
void *dlsym(void *handle, const char *name) { return 0; }
void __assert(const char *f, const char *file, int line, const char *e) {}
