/* Mac stand-in client: WiVRn's crash backtrace lists loaded modules with
 * dl_iterate_phdr, which macOS lacks. Report none; the backtrace still prints
 * addresses. */
#pragma once
#include <stddef.h>
#include <stdint.h>
typedef struct
{
	uint32_t p_type, p_flags;
	uint64_t p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_align;
} Elf64_Phdr;
struct dl_phdr_info
{
	uintptr_t dlpi_addr;
	const char * dlpi_name;
	const Elf64_Phdr * dlpi_phdr;
	uint16_t dlpi_phnum;
};
static inline int dl_iterate_phdr(int (*cb)(struct dl_phdr_info *, size_t, void *), void * data)
{
	(void)cb;
	(void)data;
	return 0;
}
