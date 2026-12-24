// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// A 14.23 console's file answers on the Mac, put in front of session_storage_test with
// DYLD_INSERT_LIBRARIES. GV_SIM_UID0=1: fstat() reports owner 0 for a regular file, as the console
// reports to Ghost VR for the file it has just made (steam.log 12-23: "owner 0 is not the app user 1";
// its FTP lists the same files as user 1's). GV_SIM_ROOTFILE=1: and the .tmp file really is root's, so
// this user can't open it for reading and writing (EACCES). GV_SIM_FCHMOD=1: fchmod() is refused (EPERM).
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int on(const char* name) {
  const char* value = getenv(name);
  return value && value[0] == '1';
}

static int console_open(const char* path, int flags, ...) {
  int mode = 0;
  if (flags & O_CREAT) {
    va_list arguments;
    va_start(arguments, flags);
    mode = va_arg(arguments, int);
    va_end(arguments);
  }
  const size_t length = strlen(path);
  if (on("GV_SIM_ROOTFILE") && (flags & O_ACCMODE) == O_RDWR && length > 4 && strcmp(path + length - 4, ".tmp") == 0) {
    errno = EACCES;
    return -1;
  }
  return open(path, flags, mode);
}

static int console_fstat(int fd, struct stat* info) {
  const int result = fstat(fd, info);
  if (result == 0 && S_ISREG(info->st_mode) && on("GV_SIM_UID0")) info->st_uid = 0;
  return result;
}

static int console_fchmod(int fd, mode_t mode) {
  if (on("GV_SIM_FCHMOD")) {
    errno = EPERM;
    return -1;
  }
  return fchmod(fd, mode);
}

__attribute__((used)) static struct { const void* replacement; const void* replacee; } interposers[]
    __attribute__((section("__DATA,__interpose"))) = {
        {(const void*)console_open, (const void*)open},
        {(const void*)console_fstat, (const void*)fstat},
        {(const void*)console_fchmod, (const void*)fchmod},
};
