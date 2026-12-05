/*
 * ps3recomp - sceNp HLE implementation
 *
 * Provides fake PSN identity so games can proceed through NP checks.
 * The username defaults to "PS3Player" but is configurable.
 */

#include "sceNp.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#include "../../runtime/ppu/ppu_memory.h"   /* vm_write*: guest EA -> host, byte-swapped */
#include "np_psnr.h"
#include "../system/cellSysutil.h"
#include "../filesystem/edat.h"


/* ---------------------------------------------------------------------------
 * Internal state
 * -----------------------------------------------------------------------*/

static int  s_np_initialized = 0;
static int  s_score_initialized = 0;
static char s_fake_username[SCE_NP_ONLINEID_MAX_LENGTH + 1] = "PS3Player";

/* ---------------------------------------------------------------------------
 * Configuration
 * -----------------------------------------------------------------------*/

void sceNpSetFakeUsername(const char* username)
{
    if (username) {
        strncpy(s_fake_username, GUEST_PTR(username, const char*),
            SCE_NP_ONLINEID_MAX_LENGTH);
        s_fake_username[SCE_NP_ONLINEID_MAX_LENGTH] = '\0';
    }
}

const char* np_fake_username(void)
{
    return s_fake_username;
}

/* Build a fake NP ID from the current username (PS3_NP_ONLINE_ID wins, so
 * two instances on one machine can be two players). */
static void np_build_fake_id(SceNpId* npId)
{
    memset(npId, 0, sizeof(SceNpId));
    strncpy(npId->handle.data, np_psnr_online_id(), SCE_NP_ONLINEID_MAX_LENGTH);
    npId->handle.term = '\0';
}

/* ---------------------------------------------------------------------------
 * API implementations
 * -----------------------------------------------------------------------*/

s32 sceNpInit(u32 poolSize, void* poolPtr)
{
    (void)poolSize;
    (void)poolPtr;

    printf("[sceNp] Init(poolSize=%u, username=\"%s\")\n",
           poolSize, np_psnr_online_id());

    if (s_np_initialized)
        return SCE_NP_ERROR_ALREADY_INITIALIZED;

    s_np_initialized = 1;
    return CELL_OK;
}

/* Whether sceNpInit has run; sceNpBasic follows it (see sceNpBasic.c). */
int np_is_initialized(void) { return s_np_initialized; }

s32 sceNpTerm(void)
{
    printf("[sceNp] Term()\n");

    if (!s_np_initialized)
        return SCE_NP_ERROR_NOT_INITIALIZED;

    s_np_initialized = 0;
    return CELL_OK;
}

s32 sceNpGetNpId(s32 userId, SceNpId* npId)
{
    (void)userId;

    if (!s_np_initialized)
        return SCE_NP_ERROR_NOT_INITIALIZED;

    if (!npId)
        return SCE_NP_ERROR_INVALID_ARGUMENT;

    /* A guest address, like every sibling getter's: writing through it
     * untranslated hit a host address and crashed Simpsons Arcade the first
     * time it asked for its NP ID online. */
    npId = GUEST_PTR(npId, SceNpId*);
    np_build_fake_id(npId);
    printf("[sceNp] GetNpId(user=%d) -> \"%s\"\n", userId, np_psnr_online_id());
    return CELL_OK;
}

s32 sceNpGetOnlineId(s32 userId, SceNpOnlineId* onlineId)
{
    onlineId = GUEST_PTR(onlineId, SceNpOnlineId*);
    (void)userId;

    if (!s_np_initialized)
        return SCE_NP_ERROR_NOT_INITIALIZED;

    if (!onlineId)
        return SCE_NP_ERROR_INVALID_ARGUMENT;

    memset(onlineId, 0, sizeof(SceNpOnlineId));
    strncpy(onlineId->data, np_psnr_online_id(), SCE_NP_ONLINEID_MAX_LENGTH);
    onlineId->term = '\0';

    printf("[sceNp] GetOnlineId(user=%d) -> \"%s\"\n", userId, np_psnr_online_id());
    return CELL_OK;
}

s32 sceNpGetOnlineName(s32 userId, SceNpOnlineName* onlineName)
{
    onlineName = GUEST_PTR(onlineName, SceNpOnlineName*);
    (void)userId;

    if (!s_np_initialized)
        return SCE_NP_ERROR_NOT_INITIALIZED;

    if (!onlineName)
        return SCE_NP_ERROR_INVALID_ARGUMENT;

    memset(onlineName, 0, sizeof(SceNpOnlineName));
    strncpy(onlineName->data, np_psnr_online_id(),
            SCE_NP_ONLINENAME_MAX_LENGTH - 1);

    printf("[sceNp] GetOnlineName(user=%d) -> \"%s\"\n",
           userId, np_psnr_online_id());
    return CELL_OK;
}

s32 sceNpGetUserProfile(s32 userId, SceNpUserInfo* userInfo)
{
    userInfo = GUEST_PTR(userInfo, SceNpUserInfo*);
    (void)userId;

    if (!s_np_initialized)
        return SCE_NP_ERROR_NOT_INITIALIZED;

    if (!userInfo)
        return SCE_NP_ERROR_INVALID_ARGUMENT;

    memset(userInfo, 0, sizeof(SceNpUserInfo));
    np_build_fake_id(&userInfo->npId);
    strncpy(userInfo->onlineName.data, np_psnr_online_id(),
            SCE_NP_ONLINENAME_MAX_LENGTH - 1);
    /* Leave avatar URL empty */

    printf("[sceNp] GetUserProfile(user=%d) -> \"%s\"\n",
           userId, np_psnr_online_id());
    return CELL_OK;
}

s32 sceNpGetAccountRegion(s32 userId, u32* region)
{
    (void)userId;

    if (!s_np_initialized)
        return SCE_NP_ERROR_NOT_INITIALIZED;

    if (!region)
        return SCE_NP_ERROR_INVALID_ARGUMENT;

    /* Region: US (SCEA) = 0x5553 ('US') */
    vm_write32((u32)(uintptr_t)region, (u32)0x5553);

    printf("[sceNp] GetAccountRegion(user=%d) -> US\n", userId);
    return CELL_OK;
}

s32 sceNpGetAccountAge(s32 userId, s32* age)
{
    (void)userId;

    if (!s_np_initialized)
        return SCE_NP_ERROR_NOT_INITIALIZED;

    if (!age)
        return SCE_NP_ERROR_INVALID_ARGUMENT;

    vm_write32((u32)(uintptr_t)age, 25); /* default adult age */
    printf("[sceNp] GetAccountAge(user=%d) -> 25\n", userId);
    return CELL_OK;
}

s32 sceNpGetMyLanguages(SceNpMyLanguages* langs)
{
    if (!s_np_initialized)
        return SCE_NP_ERROR_NOT_INITIALIZED;

    if (!langs)
        return SCE_NP_ERROR_INVALID_ARGUMENT;

    u32 langs_ea = (u32)(uintptr_t)langs;
    vm_write32(langs_ea + 0, SCE_NP_LANG_ENGLISH);
    vm_write32(langs_ea + 4, 0);
    vm_write32(langs_ea + 8, 0);

    printf("[sceNp] GetMyLanguages() -> English\n");
    return CELL_OK;
}

/* ---------------------------------------------------------------------------
 * NP Manager (sign-in state)
 *
 * The toolkit runs with a fake local profile but no live PSN connection. So the
 * manager reports OFFLINE — games gate their online flows on GetStatus and skip
 * them cleanly — while the identity getters still hand back the fake account,
 * matching how NP behaves on a real signed-in-but-disconnected console.
 * Imported by most online-capable titles.
 * -----------------------------------------------------------------------*/

static SceNpManagerCallback s_npmgr_cb = NULL;
static void*                s_npmgr_cb_arg = NULL;

s32 sceNpManagerGetStatus(s32* status)
{
    if (!s_np_initialized)
        return SCE_NP_ERROR_NOT_INITIALIZED;
    if (!status)
        return SCE_NP_ERROR_INVALID_ARGUMENT;
    /* `status` is a GUEST address -- the HLE ABI adapter passes pointer
     * parameters straight through as guest values, so dereferencing one
     * writes to whatever host address shares that number. Same trap as
     * cellGcmSys had. Tokyo Jungle calls this during its online init. */
    /* Signed in when there is a psnr server to be signed in to. */
    s32 st = np_psnr_enabled() ? SCE_NP_MANAGER_STATUS_ONLINE : SCE_NP_MANAGER_STATUS_OFFLINE;
    vm_write32((uint32_t)(uintptr_t)status, (uint32_t)st);
    { static s32 last = -2;
      if (st != last) printf("[sceNp] ManagerGetStatus() -> %s\n", st < 0 ? "OFFLINE" : "ONLINE");
      last = st; }
    return CELL_OK;
}

s32 sceNpManagerRegisterCallback(SceNpManagerCallback callback, void* arg)
{
    if (!s_np_initialized)
        return SCE_NP_ERROR_NOT_INITIALIZED;
    s_npmgr_cb     = callback;
    s_npmgr_cb_arg = arg;
    printf("[sceNp] ManagerRegisterCallback()\n");
    /* Online: tell the title it is signed in, as the console does once the
     * manager reaches ONLINE. Delivered on its next cellSysutilCheckCallback. */
    if (np_psnr_enabled() && callback) {
        const u64 args[8] = { (u64)(u32)SCE_NP_MANAGER_STATUS_ONLINE, 0,
                              (u64)(u32)(uintptr_t)arg, 0, 0, 0, 0, 0 };
        cellSysutilQueueGuestCallbackArgs((u32)(uintptr_t)callback, args);
    }
    return CELL_OK;
}

s32 sceNpManagerUnregisterCallback(void)
{
    s_npmgr_cb     = NULL;
    s_npmgr_cb_arg = NULL;
    return CELL_OK;
}

/* Identity getters: reuse the fake-profile implementations (offline-with-account). */
s32 sceNpManagerGetNpId(SceNpId* npId)               { return sceNpGetNpId(0, npId); }
s32 sceNpManagerGetOnlineId(SceNpOnlineId* onlineId) { return sceNpGetOnlineId(0, onlineId); }
s32 sceNpManagerGetOnlineName(SceNpOnlineName* name) { return sceNpGetOnlineName(0, name); }
s32 sceNpManagerGetAccountAge(s32* age)              { return sceNpGetAccountAge(0, age); }

/* Parental controls: an unrestricted adult account. Unimplemented, these
 * returned OK without writing, and the title read whatever was in its stack. */
s32 sceNpManagerGetContentRatingFlag(s32* isRestricted, s32* age)
{
    if (!s_np_initialized) return SCE_NP_ERROR_NOT_INITIALIZED;
    if (isRestricted) vm_write32((u32)(uintptr_t)isRestricted, 0);
    if (age) vm_write32((u32)(uintptr_t)age, 25);
    return CELL_OK;
}

s32 sceNpManagerGetChatRestrictionFlag(s32* isRestricted)
{
    if (!s_np_initialized) return SCE_NP_ERROR_NOT_INITIALIZED;
    if (isRestricted) vm_write32((u32)(uintptr_t)isRestricted, 0);
    return CELL_OK;
}

/* ---------------------------------------------------------------------------
 * NP tickets
 *
 * A title that talks to its own backend (EA Blaze, for one) asks NP for a
 * ticket and forwards the raw blob to that backend as proof of identity. There
 * is no PSN to issue one, so we build an unsigned ticket in the 2.1 layout
 * around the local identity. Only a replacement server that does not verify the
 * signature will accept it. Online mode only; offline the calls report OFFLINE.
 * -----------------------------------------------------------------------*/

#define NP_TICKET_MAX 512

static u8  s_ticket[NP_TICKET_MAX];
static u32 s_ticket_size = 0;
static char s_ticket_service_id[SCE_NP_SERVICE_ID_SIZE + 1];
static u64 s_ticket_issued_ms = 0;

static u32 tk_put16(u8* p, u32 at, u16 v) { p[at] = (u8)(v >> 8); p[at + 1] = (u8)v; return at + 2; }
static u32 tk_put32(u8* p, u32 at, u32 v) { at = tk_put16(p, at, (u16)(v >> 16)); return tk_put16(p, at, (u16)v); }
static u32 tk_put64(u8* p, u32 at, u64 v) { at = tk_put32(p, at, (u32)(v >> 32)); return tk_put32(p, at, (u32)v); }

/* One ticket item: type, length, payload. A NULL payload is zero-filled. */
static u32 tk_item(u8* p, u32 at, u16 type, const void* data, u16 len)
{
    at = tk_put16(p, at, type);
    at = tk_put16(p, at, len);
    if (len) {
        if (data) memcpy(p + at, data, len); else memset(p + at, 0, len);
    }
    return at + len;
}
static u32 tk_item_u32(u8* p, u32 at, u32 v)
{ u8 b[4]; tk_put32(b, 0, v); return tk_item(p, at, 1, b, 4); }
static u32 tk_item_u64(u8* p, u32 at, u16 type, u64 v)
{ u8 b[8]; tk_put64(b, 0, v); return tk_item(p, at, type, b, 8); }
static u32 tk_item_str(u8* p, u32 at, u16 type, const char* s, u16 len)
{ char b[64]; memset(b, 0, sizeof(b)); strncpy(b, s, len); return tk_item(p, at, type, b, len); }

/* Two-letter account country; PS3_NP_COUNTRY overrides the default. */
static const char* np_country(void)
{
    const char* c = getenv("PS3_NP_COUNTRY");
    return (c && strlen(c) == 2) ? c : "us";
}

/* A stable 64-bit account id derived from the online id (FNV-1a). */
static u64 np_account_id(void)
{
    u64 h = 0xcbf29ce484222325ull;
    for (const char* s = np_psnr_online_id(); *s; s++) { h ^= (u8)*s; h *= 0x100000001b3ull; }
    return h & 0x7fffffffffffffffull;
}

static void np_build_ticket(const char* service_id)
{
    u8* p = s_ticket;
    u8 serial[20];
    memset(s_ticket, 0, sizeof(s_ticket));
    memset(s_ticket_service_id, 0, sizeof(s_ticket_service_id));
    strncpy(s_ticket_service_id, service_id ? service_id : "", SCE_NP_SERVICE_ID_SIZE);
    s_ticket_issued_ms = (u64)time(NULL) * 1000ull;

    memset(serial, 0, sizeof(serial));
    tk_put64(serial, 0, s_ticket_issued_ms);

    /* header: version 2.1, then the size of everything after these 8 bytes */
    u32 at = tk_put32(p, 0, 0x21010000u);
    at += 4;
    /* body section 0x3000 */
    u32 body = at;
    at += 4;
    at = tk_item(p, at, 8, serial, 20);                             /* serial id */
    at = tk_item_u32(p, at, 0x100);                                 /* issuer id */
    at = tk_item_u64(p, at, 7, s_ticket_issued_ms);                 /* issued */
    at = tk_item_u64(p, at, 7, s_ticket_issued_ms + 3600000ull);    /* expires */
    at = tk_item_u64(p, at, 2, np_account_id());                    /* account id */
    at = tk_item_str(p, at, 4, np_psnr_online_id(), 32);            /* online id */
    at = tk_item_str(p, at, 8, np_country(), 4);                    /* region */
    at = tk_item_str(p, at, 4, "un", 4);                            /* domain */
    at = tk_item_str(p, at, 8, s_ticket_service_id, SCE_NP_SERVICE_ID_SIZE);
    at = tk_item_u32(p, at, 0);                                     /* status */
    at = tk_item(p, at, 0, NULL, 0);
    at = tk_item(p, at, 0, NULL, 0);
    tk_put16(p, body, 0x3000);
    tk_put16(p, body + 2, (u16)(at - body - 4));
    /* footer section 0x3002: cipher id and an empty (unsigned) signature */
    u32 foot = at;
    at += 4;
    at = tk_item(p, at, 8, NULL, 4);
    at = tk_item(p, at, 8, NULL, 0);
    tk_put16(p, foot, 0x3002);
    tk_put16(p, foot + 2, (u16)(at - foot - 4));

    tk_put32(p, 4, at - 8);
    s_ticket_size = at;
}

s32 sceNpManagerRequestTicket2(const SceNpId* npId, const void* version,
                               const char* serviceId, const void* cookie,
                               u32 cookieSize, const char* entitlementId,
                               u32 consumedCount)
{
    (void)npId; (void)version; (void)cookie; (void)cookieSize;
    (void)entitlementId; (void)consumedCount;

    if (!s_np_initialized) return SCE_NP_ERROR_NOT_INITIALIZED;
    if (!serviceId)        return SCE_NP_ERROR_INVALID_ARGUMENT;
    if (!np_psnr_enabled()) return SCE_NP_ERROR_OFFLINE;

    np_build_ticket(GUEST_PTR(serviceId, const char*));
    printf("[sceNp] ManagerRequestTicket2(service=\"%s\") -> %u bytes\n",
           s_ticket_service_id, s_ticket_size);

    /* The console answers asynchronously through the manager callback. */
    if (s_npmgr_cb) {
        const u64 args[8] = { (u64)(u32)SCE_NP_MANAGER_EVENT_GOT_TICKET,
                              (u64)s_ticket_size,
                              (u64)(u32)(uintptr_t)s_npmgr_cb_arg, 0, 0, 0, 0, 0 };
        cellSysutilQueueGuestCallbackArgs((u32)(uintptr_t)s_npmgr_cb, args);
    }
    return CELL_OK;
}

s32 sceNpManagerGetTicket(void* buffer, u32* bufferSize)
{
    if (!s_np_initialized) return SCE_NP_ERROR_NOT_INITIALIZED;
    if (!bufferSize)       return SCE_NP_ERROR_INVALID_ARGUMENT;
    if (!s_ticket_size)    return SCE_NP_ERROR_INVALID_STATE;

    const u32 size_ea = (u32)(uintptr_t)bufferSize;
    if (!buffer) {                       /* size query */
        vm_write32(size_ea, s_ticket_size);
        return CELL_OK;
    }
    if (vm_read32(size_ea) < s_ticket_size)
        return SCE_NP_ERROR_INVALID_ARGUMENT;
    memcpy(GUEST_PTR(buffer, u8*), s_ticket, s_ticket_size);
    vm_write32(size_ea, s_ticket_size);
    printf("[sceNp] ManagerGetTicket() -> %u bytes\n", s_ticket_size);
    return CELL_OK;
}

/* param is a 256-byte union; integers are written big-endian for the guest. */
s32 sceNpManagerGetTicketParam(s32 paramId, void* param)
{
    if (!s_np_initialized) return SCE_NP_ERROR_NOT_INITIALIZED;
    if (!param || paramId < 0 || paramId > SCE_NP_TICKET_PARAM_SUBJECT_DOB)
        return SCE_NP_ERROR_INVALID_ARGUMENT;
    if (!s_ticket_size)    return SCE_NP_ERROR_INVALID_STATE;

    const u32 ea = (u32)(uintptr_t)param;
    u8* out = GUEST_PTR(param, u8*);
    memset(out, 0, SCE_NP_TICKET_PARAM_SIZE);
    switch (paramId) {
    case SCE_NP_TICKET_PARAM_SERIAL_ID:
        tk_put64(out, 0, s_ticket_issued_ms); break;
    case SCE_NP_TICKET_PARAM_ISSUER_ID:
        vm_write32(ea, 0x100); break;
    case SCE_NP_TICKET_PARAM_ISSUED_DATE:
        vm_write64(ea, s_ticket_issued_ms); break;
    case SCE_NP_TICKET_PARAM_EXPIRE_DATE:
        vm_write64(ea, s_ticket_issued_ms + 3600000ull); break;
    case SCE_NP_TICKET_PARAM_SUBJECT_ACCOUNT_ID:
        vm_write64(ea, np_account_id()); break;
    case SCE_NP_TICKET_PARAM_SUBJECT_ONLINE_ID:
        strncpy((char*)out, np_psnr_online_id(), SCE_NP_ONLINEID_MAX_LENGTH); break;
    case SCE_NP_TICKET_PARAM_SUBJECT_REGION:
        memcpy(out, np_country(), 2); break;
    case SCE_NP_TICKET_PARAM_SUBJECT_DOMAIN:
        memcpy(out, "un", 2); break;
    case SCE_NP_TICKET_PARAM_SERVICE_ID:
        memcpy(out, s_ticket_service_id, SCE_NP_SERVICE_ID_SIZE); break;
    default:   /* status, status duration, date of birth: zero */
        break;
    }
    return CELL_OK;
}

/* No store, so the account owns no entitlements. */
s32 sceNpManagerGetEntitlementIdList(void* entIdList, u32 entIdListNum)
{
    (void)entIdList; (void)entIdListNum;
    if (!s_np_initialized) return SCE_NP_ERROR_NOT_INITIALIZED;
    return 0;   /* number of entries */
}

s32 sceNpManagerGetEntitlementById(const char* entId, void* ent)
{
    (void)ent;
    if (!s_np_initialized) return SCE_NP_ERROR_NOT_INITIALIZED;
    if (!entId)            return SCE_NP_ERROR_INVALID_ARGUMENT;
    return SCE_NP_ERROR_ID_NOT_FOUND;
}

/* The sign-in id is the account's e-mail address on a console. Never a real
 * one here: a placeholder under the reserved .invalid domain. */
s32 sceNpManagerGetSigninId(void* signInId)
{
    if (!s_np_initialized) return SCE_NP_ERROR_NOT_INITIALIZED;
    if (!signInId)         return SCE_NP_ERROR_INVALID_ARGUMENT;
    char* out = GUEST_PTR(signInId, char*);
    memset(out, 0, SCE_NP_SIGNIN_ID_SIZE);
    snprintf(out, SCE_NP_SIGNIN_ID_SIZE, "%s@localhost.invalid", np_psnr_online_id());
    return CELL_OK;
}

/* countryCode: char data[2], term, padding. language: system language id. */
s32 sceNpManagerGetAccountRegion(void* countryCode, s32* language)
{
    if (!s_np_initialized) return SCE_NP_ERROR_NOT_INITIALIZED;
    if (!countryCode || !language) return SCE_NP_ERROR_INVALID_ARGUMENT;
    u8* cc = GUEST_PTR(countryCode, u8*);
    memset(cc, 0, 4);
    memcpy(cc, np_country(), 2);
    vm_write32((u32)(uintptr_t)language, SCE_NP_LANG_ENGLISH);
    return CELL_OK;
}

/* CellRtcTick: microseconds since 0001-01-01 00:00 UTC. */
s32 sceNpManagerGetNetworkTime(void* tick)
{
    if (!s_np_initialized) return SCE_NP_ERROR_NOT_INITIALIZED;
    if (!tick)             return SCE_NP_ERROR_INVALID_ARGUMENT;
    if (!np_psnr_enabled()) return SCE_NP_ERROR_OFFLINE;
    vm_write64((u32)(uintptr_t)tick,
               ((u64)time(NULL) + 62135596800ull) * 1000000ull);
    return CELL_OK;
}

/* Score setup is local even while the NP manager is offline. Games may
 * initialize it before starting the worker that decides whether to use PSN. */
s32 sceNpScoreInit(void)
{
    if (s_score_initialized)
        return SCE_NP_COMMUNITY_ERROR_ALREADY_INITIALIZED;
    if (!s_np_initialized)
        return SCE_NP_ERROR_NOT_INITIALIZED;
    s_score_initialized = 1;
    return CELL_OK;
}

s32 sceNpScoreTerm(void)
{
    if (!s_score_initialized)
        return SCE_NP_COMMUNITY_ERROR_NOT_INITIALIZED;
    if (!s_np_initialized)
        return SCE_NP_ERROR_NOT_INITIALIZED;
    s_score_initialized = 0;
    return CELL_OK;
}

/* ---------------------------------------------------------------------------
 * NPDRM
 *
 * On hardware sceNpDrmIsAvailable[2](klicensee, path) checks the licence for an
 * NPDRM file and leaves the klicensee with the kernel, so later cellFsOpen calls
 * on EDATs return plaintext. Free (license type 3) and disc-bound game data use a
 * title-specific klicensee that only the game knows; record it for the EDAT
 * reader (libs/filesystem/edat.c), which verifies it against each file's
 * dev_hash before using it. The two calls differ only in licence-check details
 * that do not apply here.
 * -----------------------------------------------------------------------*/

static s32 np_drm_is_available(const u8* k_licensee, const char* drm_path)
{
    const u8* k = GUEST_PTR(k_licensee, const u8*);
    const char* path = GUEST_PTR(drm_path, const char*);
    /* A NULL klicensee is legal for content that needs none; nothing to record. */
    if (k) edat_add_klicensee(k);
    fprintf(stderr, "[sceNp] DRM availability check: %s\n", path ? path : "(null)");
    return CELL_OK;
}

s32 sceNpDrmIsAvailable(const u8* k_licensee, const char* drm_path)
{
    return np_drm_is_available(k_licensee, drm_path);
}

s32 sceNpDrmIsAvailable2(const u8* k_licensee, const char* drm_path)
{
    return np_drm_is_available(k_licensee, drm_path);
}
