// OSLink/OSUnlink: REL modules as shared libraries.
//
// On the GameCube the game reads a REL from disc (often embedded in an
// archive), then OSLink relocates it in place, runs nothing itself and leaves
// the entry points in the header; the game calls header->prolog afterwards.
// In the port every REL is a library libre4_<name>.so (module_loader.cpp).
// OSLink takes the module id from the REL header, loads the library and writes
// the addresses of its _prolog/_epilog/_unresolved into the header, so
// DLL_PROLOG(header) and DLL_EPILOG(header) call into the library.
//
// The header comes from disc and is big-endian. The game reads it natively
// (bssSize before OSLink), so re4_rel_header_to_host converts it in place;
// OSLink does so too (idempotent) for headers nobody converted.
//
// Module state follows the GameCube:
//  - A freshly loaded REL starts from its initial data: if the library is still
//    loaded from an earlier use, it is reloaded (statics reset, constructors rerun).
//  - OSUnlink keeps the library loaded. The room code unlinks a REL to pause it
//    and links the same, untouched header again later (cRoomData::stopRelData /
//    restartRelData); its state must survive that. Such a relink is recognised
//    by the header still holding the entry points OSLink wrote; a REL read
//    from disc again holds section offsets there.
//
// The linked headers (1.2.2): a table of the port, never the GameCube's list in game memory. Until 1.2.1 OSLink and
// OSUnlink walked __OSModuleInfoList (MEM1+0x30C8) through the headers' next / prev and wrote into the neighbours'
// headers. The game frees a REL's memory with its archive (a cutscene's pl11 in r118, leaving the church) without
// always unlinking it; the next module or an enemy's data allocated over that memory left a header with a stale next
// in the list, and the next OSLink followed it (SIGSEGV in OSLink; the idea from a fork, Tim-ui-boop 7f903fdc, rebuilt
// here). Now OSLink and OSUnlink look only into the table (address, the module's name as OSLink saw it) and write
// only the header they were given; the list's head and tail words still name the first and the last linked header
// (the debugger's and the runtime test's view), the headers' next / prev stay 0.
#include "re4_runtime.h"
#include "../include/re4_ptr32.h"

#include <dlfcn.h>
#include <pthread.h>
#include <stddef.h>
#include <string.h>

namespace {

typedef unsigned u32;

// OSModuleHeader (include/dolphin/os/OSModule.h), version 1..3; every field is
// 32 bits except the four section numbers at 0x30.
struct ModuleInfo {
    u32 id;
    RE4_P32(ModuleInfo) next;  // four bytes in the disc header also on LP64 (milestone 12)
    RE4_P32(ModuleInfo) prev;
    u32 numSections;
    u32 sectionInfoOffset;
    u32 nameOffset;
    u32 nameSize;
    u32 version;
};

struct ModuleHeader {
    ModuleInfo info;
    u32 bssSize;
    u32 relOffset;
    u32 impOffset;
    u32 impSize;
    unsigned char prologSection;
    unsigned char epilogSection;
    unsigned char unresolvedSection;
    unsigned char bssSection;
    u32 prolog;
    u32 epilog;
    u32 unresolved;
    u32 align;     // version >= 2
    u32 bssAlign;  // version >= 2
    u32 fixSize;   // version >= 3
};

static_assert(sizeof(ModuleInfo) == 0x20, "OSModuleInfo layout on ILP32");
static_assert(sizeof(ModuleHeader) == 0x4C, "OSModuleHeader layout on ILP32");

// __OSModuleInfoList (OS globals), the list the debugger and the game's
// exception screen walk.
struct ModuleQueue {
    ModuleInfo* head;
    ModuleInfo* tail;
};

ModuleQueue* moduleList()
{
    re4_mem1_init();
    return (ModuleQueue*) (unsigned long) (RE4_MEM1_BASE + 0x30C8);
}

u32 swap32(u32 v)
{
    return v >> 24 | (v >> 8 & 0xFF00) | (v << 8 & 0xFF0000) | v << 24;
}

bool validVersion(u32 v)
{
    return v >= 1 && v <= 3;
}

size_t headerWords(u32 version)
{
    return version >= 3 ? sizeof(ModuleHeader) : version == 2 ? 0x48 : 0x40;
}

// A relink: the header still holds the entry points OSLink wrote for the library
// that is loaded now (a REL read from disc holds section offsets there). This
// asks the header itself; an earlier list of the headers OSLink saw held 64
// and forgot old ones after a long session, so a paused room REL counted as
// fresh, its library was reloaded elsewhere and the room table of the stage
// (St2_data_tbl ...) kept pointers into the old mapping (report 20261103-224733,
// r222 after the sub screen: ScenarioMove jumped to an unmapped address).
bool isRelink(ModuleHeader* h, const char* name)
{
    if (!h->prolog || !re4_module_is_loaded(name)) {
        return false;
    }
    void* handle = re4_module_load(name);  // already loaded: only the handle
    return handle && h->prolog == (u32) (unsigned long) dlsym(handle, "_prolog");
}

// The linked headers: their address and the module OSLink linked there (its name from re4_module_name: one pointer per
// module). A header the game freed without OSUnlink stays here until a header at the same address is linked or
// unlinked; nothing reads its memory.
struct Linked {
    ModuleInfo* info;
    const char* name;
};
const int kMaxLinked = 256;
Linked gLinked[kMaxLinked];
int gLinkedCount;
pthread_mutex_t gLinkedLock = PTHREAD_MUTEX_INITIALIZER;
bool gFullLogged;

int linkedAt(ModuleInfo* info)
{
    for (int i = 0; i < gLinkedCount; i++) {
        if (gLinked[i].info == info) {
            return i;
        }
    }
    return -1;
}

// the list's head and tail words in game memory as the table's first and last header (nothing walks them)
void mirrorList()
{
    ModuleQueue* q = moduleList();
    q->head = gLinkedCount ? gLinked[0].info : 0;
    q->tail = gLinkedCount ? gLinked[gLinkedCount - 1].info : 0;
}

}  // namespace

extern "C" {

// The section `section` of the linked module `name` as its REL lies in game memory (big-endian, not relocated: the game
// keeps the file there while the module is linked), its size in *size; 0 when the module is not linked or has none.
const void* re4_module_section(const char* name, int section, unsigned* size)
{
    const void* found = 0;
    *size = 0;
    pthread_mutex_lock(&gLinkedLock);
    for (int i = gLinkedCount - 1; i >= 0 && !found; i--) {
        const ModuleInfo* m = gLinked[i].info;
        if (strcmp(gLinked[i].name, name) != 0) {
            continue;
        }
        const char* now = validVersion(m->version) ? re4_module_name(m->id) : 0;  // a freed header's memory may be other data
        if (!now || strcmp(now, name) != 0 || section < 0 || (u32) section >= m->numSections ||
            m->numSections > 64 || m->sectionInfoOffset > 0x100) {
            continue;
        }
        const u32* s = (const u32*) ((const char*) m + m->sectionInfoOffset) + 2 * section;
        const u32 offset = swap32(s[0]) & ~1u, bytes = swap32(s[1]);
        if (offset >= m->sectionInfoOffset && bytes && offset < 0x1000000 && bytes < 0x1000000) {
            found = (const char*) m + offset;
            *size = bytes;
        }
    }
    pthread_mutex_unlock(&gLinkedLock);
    return found;
}

// 1 when the header was converted now, 0 when it already was in host order,
// -1 when it is no REL header.
int re4_rel_header_to_host(void* rel)
{
    ModuleHeader* h = (ModuleHeader*) rel;
    if (validVersion(h->info.version)) {
        return 0;
    }
    u32 version = swap32(h->info.version);
    if (!validVersion(version)) {
        return -1;
    }
    u32* words = (u32*) h;
    size_t end = headerWords(version) / 4;
    for (size_t i = 0; i < end; i++) {
        if (i != offsetof(ModuleHeader, prologSection) / 4) {
            words[i] = swap32(words[i]);
        }
    }
    return 1;
}

int OSLink(ModuleInfo* info, void* bss)
{
    ModuleHeader* h = (ModuleHeader*) info;
    if (re4_rel_header_to_host(h) < 0) {
        re4_log("OSLink: %p is no REL module header", (void*) info);
        return 0;
    }
    const char* name = re4_module_name(h->info.id);
    if (!name) {
        re4_log("OSLink: unknown module id %u", h->info.id);
        return 0;
    }
    bool fresh = !isRelink(h, name);
    if (fresh) {
        pthread_mutex_lock(&gLinkedLock);
        bool twice = false;
        for (int i = 0; i < gLinkedCount; i++) {
            twice = twice || (gLinked[i].info != info && gLinked[i].name == name);
        }
        pthread_mutex_unlock(&gLinkedLock);
        if (twice) {
            re4_log("OSLink: module %s is linked twice; both copies share one library", name);
        }
        if (re4_module_is_loaded(name)) {
            re4_module_unload(name);  // back to the module's initial data
        }
    }
    void* handle = re4_module_load(name);
    if (!handle) {
        return 0;
    }
    h->prolog = (u32) (unsigned long) dlsym(handle, "_prolog");
    h->epilog = (u32) (unsigned long) dlsym(handle, "_epilog");
    h->unresolved = (u32) (unsigned long) dlsym(handle, "_unresolved");
    if (bss && h->bssSize && fresh) {
        memset(bss, 0, h->bssSize);
    }
    pthread_mutex_lock(&gLinkedLock);
    const int at = linkedAt(info);
    if (at >= 0) {
        gLinked[at].name = name;  // a header at the address of one the game freed without unlinking it
    } else if (gLinkedCount < kMaxLinked) {
        gLinked[gLinkedCount].info = info;
        gLinked[gLinkedCount].name = name;
        gLinkedCount++;
    } else if (!gFullLogged) {
        gFullLogged = true;
        re4_log("OSLink: more than %d modules linked at once; %s is not listed (OSUnlink will say it is not linked)",
                kMaxLinked, name);
    }
    info->next = 0;
    info->prev = 0;
    mirrorList();
    pthread_mutex_unlock(&gLinkedLock);
    re4_log("OSLink: module %s (id %u)%s", name, h->info.id, fresh ? "" : ", relinked");
    return 1;
}

int OSUnlink(ModuleInfo* info)
{
    pthread_mutex_lock(&gLinkedLock);
    const int at = linkedAt(info);
    if (at >= 0) {
        memmove(&gLinked[at], &gLinked[at + 1], (size_t) (gLinkedCount - at - 1) * sizeof(Linked));
        gLinkedCount--;
        mirrorList();
    }
    pthread_mutex_unlock(&gLinkedLock);
    if (at < 0) {
        return 0;
    }
    // The epilog already ran (DLL_Unlink); on the GameCube it also ran the
    // module's static destructors.
    if (const char* name = re4_module_name(info->id)) {
        void* handle = re4_module_is_loaded(name) ? re4_module_load(name) : 0;
        if (void (*finalize)() = handle ? (void (*)()) dlsym(handle, "re4_module_finalize") : 0) {
            finalize();
        }
    }
    info->next = info->prev = 0;
    return 1;
}

}  // extern "C"
