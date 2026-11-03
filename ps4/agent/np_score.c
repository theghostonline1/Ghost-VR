/* PSN leaderboards (libSceNpScore) on a console without PSN: the console's own call goes first; when
 * a title context can't be made (Farpoint: sceNpScoreCreateNpTitleCtxA -> 0x80559b0a, which its UE4
 * online code treats as fatal, so the game aborted at start), a local one is handed back, as an
 * offline PS4 would let the game carry on. Requests on it get local ids; every ranking, record and
 * board call on those answers "signed out" (0x80550006), which games handle as being offline.
 * shadPS4 does the same for its offline mode (np_score.cpp). Real contexts are left alone.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "vr2.h"
#include "hooks_decl.h"

#define NP_SIGNED_OUT ((s32)0x80550006)
#define LOCAL_CTX 0x4e500000 /* local ids: far above the console's own (1..32) */
#define LOCAL_REQ 0x4e510000
static volatile u32 g_ctx_n, g_req_n;

static int local_ctx(s32 id) { return id >= LOCAL_CTX && id < LOCAL_CTX + 0x10000; }
static int local_req(s32 id) { return id >= LOCAL_REQ && id < LOCAL_REQ + 0x10000; }

static s32 ctx_or_local(s32 rc, const char *what) {
  if (rc >= 0)
    return rc;
  u32 n = __atomic_fetch_add(&g_ctx_n, 1, __ATOMIC_RELAXED);
  static u32 logged;
  LOG_FIRST(logged, 4, "np: %s -> 0x%x: no PSN here, the game gets local leaderboards (context 0x%x)",
            what, rc, LOCAL_CTX + n);
  return LOCAL_CTX + (s32)n;
}

s32 h_sceNpScoreCreateNpTitleCtx(u32 label, const void *npid) {
  return ctx_or_local(CALL_ORIG(s32(*)(u32, const void *), sceNpScoreCreateNpTitleCtx, label, npid),
                      "CreateNpTitleCtx");
}
s32 h_sceNpScoreCreateNpTitleCtxA(u32 label, s32 user) {
  return ctx_or_local(CALL_ORIG(s32(*)(u32, s32), sceNpScoreCreateNpTitleCtxA, label, user),
                      "CreateNpTitleCtxA");
}
s32 h_sceNpScoreDeleteNpTitleCtx(s32 ctx) {
  return local_ctx(ctx) ? 0 : CALL_ORIG(s32(*)(s32), sceNpScoreDeleteNpTitleCtx, ctx);
}
s32 h_sceNpScoreSetPlayerCharacterId(s32 ctx, s32 pc) {
  return local_ctx(ctx) ? 0 : CALL_ORIG(s32(*)(s32, s32), sceNpScoreSetPlayerCharacterId, ctx, pc);
}
s32 h_sceNpScoreCreateRequest(s32 ctx) {
  if (local_ctx(ctx))
    return LOCAL_REQ + (s32)__atomic_fetch_add(&g_req_n, 1, __ATOMIC_RELAXED);
  return CALL_ORIG(s32(*)(s32), sceNpScoreCreateRequest, ctx);
}
s32 h_sceNpScoreDeleteRequest(s32 req) {
  return local_req(req) ? 0 : CALL_ORIG(s32(*)(s32), sceNpScoreDeleteRequest, req);
}
s32 h_sceNpScoreAbortRequest(s32 req) {
  return local_req(req) ? 0 : CALL_ORIG(s32(*)(s32), sceNpScoreAbortRequest, req);
}
/* 0 = done, the request's result in *result */
s32 h_sceNpScorePollAsync(s32 req, s32 *result) {
  if (!local_req(req))
    return CALL_ORIG(s32(*)(s32, s32 *), sceNpScorePollAsync, req, result);
  if (result)
    *result = NP_SIGNED_OUT;
  return 0;
}

/* Every other call takes the request first: on a local one it answers "signed out"; otherwise all
 * arguments go on as they came (six in registers, up to eight more on the stack). */
typedef s32 (*np_fn)(s32, u64, u64, u64, u64, u64, u64, u64, u64, u64, u64, u64, u64, u64);
#define ON_REQUEST(name)                                                                           \
  s32 h_##name(s32 req, u64 a, u64 b, u64 c, u64 d, u64 e, u64 s1, u64 s2, u64 s3, u64 s4, u64 s5,  \
               u64 s6, u64 s7, u64 s8) {                                                           \
    if (local_req(req))                                                                             \
      return NP_SIGNED_OUT;                                                                         \
    return ((np_fn)orig_##name)(req, a, b, c, d, e, s1, s2, s3, s4, s5, s6, s7, s8);                \
  }
ON_REQUEST(sceNpScoreGetBoardInfo)
ON_REQUEST(sceNpScoreGetFriendsRanking)
ON_REQUEST(sceNpScoreGetFriendsRankingA)
ON_REQUEST(sceNpScoreGetFriendsRankingAAsync)
ON_REQUEST(sceNpScoreGetFriendsRankingForCrossSave)
ON_REQUEST(sceNpScoreGetGameDataByAccountId)
ON_REQUEST(sceNpScoreGetRankingByAccountId)
ON_REQUEST(sceNpScoreGetRankingByAccountIdAsync)
ON_REQUEST(sceNpScoreGetRankingByAccountIdForCrossSave)
ON_REQUEST(sceNpScoreGetRankingByAccountIdPcId)
ON_REQUEST(sceNpScoreGetRankingByAccountIdPcIdForCrossSave)
ON_REQUEST(sceNpScoreGetRankingByNpId)
ON_REQUEST(sceNpScoreGetRankingByRange)
ON_REQUEST(sceNpScoreGetRankingByRangeA)
ON_REQUEST(sceNpScoreGetRankingByRangeAAsync)
ON_REQUEST(sceNpScoreGetRankingByRangeForCrossSave)
ON_REQUEST(sceNpScoreRecordGameData)
ON_REQUEST(sceNpScoreRecordScore)
ON_REQUEST(sceNpScoreRecordScoreAsync)
