/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * Link stub for libSceVideodec2.prx (the SDK has none): names only, the title
 * imports them from the system module. Only what remote/client/ps5 calls: an
 * unused stub would still be a DT_NEEDED the loader checks.
 */
int sceVideodec2AllocateComputeQueue(void) { return 0; }
int sceVideodec2CreateDecoder(void) { return 0; }
int sceVideodec2Decode(void) { return 0; }
int sceVideodec2DeleteDecoder(void) { return 0; }
int sceVideodec2Flush(void) { return 0; }
int sceVideodec2QueryComputeMemoryInfo(void) { return 0; }
int sceVideodec2QueryDecoderMemoryInfo(void) { return 0; }
int sceVideodec2Reset(void) { return 0; }
int sceVideodec2ReleaseComputeQueue(void) { return 0; }
int sceVideodec2MapDirectMemory(void) { return 0; }
