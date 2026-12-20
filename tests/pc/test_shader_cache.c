/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Saved shaders that crash the driver are made new at the next start (pc/vrtitle/patches/0015, pw_shader_cache.h taken out
 * of it by tests/run.sh): Resident Evil 3 648 ended in vkCreateComputePipelines at every start. */
#include <stdlib.h>
#include "pw_shader_cache.h"
static int fails;
static char root[PATH_MAX], path[PATH_MAX];
#define EXPECT(what, cond) do { if (!(cond)) { printf("FAIL %s\n", what); fails++; } else printf("ok   %s\n", what); } while (0)
static const char *at(const char *rel) { snprintf(path, sizeof(path), "%s/%s", root, rel); return path; }
static void put(const char *rel) { FILE *f = fopen(at(rel), "w"); if (f) { fputs("x", f); fclose(f); } else fails++; }
static int there(const char *rel) { struct stat st; return lstat(at(rel), &st) == 0; }
int main(void)
{
    char mark[PATH_MAX], driver[PATH_MAX], game[PATH_MAX], outside[PATH_MAX], link_path[PATH_MAX];
    snprintf(root, sizeof(root), "%s/gv-shaders.XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(root)) return 2;
    EXPECT("648's own line is the crash", pw_shader_cache_crashed("0058:err:vulkan:vkCreateComputePipelines Exception 0xc0000005 in Unix call."));
    EXPECT("a graphics pipeline's too", pw_shader_cache_crashed("0058:err:vulkan:vkCreateGraphicsPipelines Exception 0xc0000005 in Unix call."));
    EXPECT("another call's crash isn't", !pw_shader_cache_crashed("0058:err:vulkan:vkCreateInstance Exception 0xc0000005 in Unix call."));
    EXPECT("nor a pipeline the driver refused", !pw_shader_cache_crashed("err:   DxvkGraphicsPipeline: vkCreateGraphicsPipelines failed"));
    mkdir(at("cache"), 0777); mkdir(at("cache/radv"), 0777); mkdir(at("cache/radv/ab"), 0777); put("cache/radv/ab/one"); put("cache/radv/index");
    put("cache/keep");
    mkdir(at("game"), 0777); mkdir(at("game/bin"), 0777); mkdir(at("other"), 0777); put("other/save");
    put("game/vkd3d-proton.cache"); put("game/vkd3d-proton.cache.write"); put("game/bin/re3.dxvk-cache"); put("game/bin/vkd3d-proton.cache");
    put("game/re3.exe"); put("game/save.cache"); put("game/bin/re3.exe");
    snprintf(outside, sizeof(outside), "%s/other", root); snprintf(link_path, sizeof(link_path), "%s/cache/radv/link", root);
    if (symlink(outside, link_path)) fails++;
    snprintf(mark, sizeof(mark), "%s/shader-cache.bad", root); snprintf(driver, sizeof(driver), "%s/cache/radv", root); snprintf(game, sizeof(game), "%s/game", root);
    EXPECT("no mark: nothing is touched", pw_shader_cache_renew(mark, driver, game, "bin/re3.exe") == -1 && there("cache/radv/ab/one") && there("game/vkd3d-proton.cache"));
    pw_shader_cache_mark(mark);
    EXPECT("with one: the driver's and the game's go", pw_shader_cache_renew(mark, driver, game, "bin/re3.exe") == 7 && !there("cache/radv/ab") &&
           !there("cache/radv/index") && !there("game/vkd3d-proton.cache") && !there("game/vkd3d-proton.cache.write") && !there("game/bin/vkd3d-proton.cache") && !there("game/bin/re3.dxvk-cache"));
    EXPECT("the game, its saves and whatever a link leads to stay", there("game/re3.exe") && there("game/save.cache") && there("game/bin/re3.exe") && there("other/save") && there("cache/keep") && there("cache/radv"));
    EXPECT("once", !there("shader-cache.bad") && pw_shader_cache_renew(mark, driver, game, "re3.exe") == -1);
    pw_shader_cache_mark(mark);
    EXPECT("no cache there yet: the mark goes", pw_shader_cache_renew(mark, "/nonexistent/radv", game, "re3.exe") == 0 && !there("shader-cache.bad"));
    printf("%s: test_shader_cache\n", fails ? "FAIL" : "ok");
    return fails != 0;
}
