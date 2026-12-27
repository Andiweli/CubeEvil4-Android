// re4_host --runtime-test: checks of the platform runtime that need no disc
// data. Each test prints one line; the return value counts failures.
//
//   link   OSLink/OSUnlink with a synthetic big-endian REL header and the test
//          module re4test_rel (tests/rel_module.cpp)
//   dvd    the DVD API over a synthetic two-disc folder written to a temp dir
//   yz2    the game's yz2 set-up (yz2code.cpp) plus yz2Decode_Decode on the
//          synthetic fixtures of port/tests/yz2_fixtures.h
//   dvdq   the game's own DVD queue (dvd.cpp) reading a synthetic headered file:
//          big-endian part table (patch 0013), parts into the game heap
//   gx     the SDK's GX library feeds the port's GX FIFO: register encodings,
//          vertex sizes, display lists, PE interrupts (tests/gx_probe.cpp)
//   stream the sound driver's stream code (snd_str*.cpp) plays two synthetic
//          stream files with its refill in the audio frame (an interrupt):
//          DVD reads and ARAM DMAs started there complete after the handler
//   math   PS*/C_* matrix and vector functions (SDK C versions); the C
//          versions of the game's Gekko asm (patches 0020-0022: fabsf, SQRTF,
//          SINF, COSF, LIMIT_ANGLE bit-exact against an exact oracle,
//          quantised loads/stores, the CalcSk1 skinning loops with GQR6);
//          EmRoutineSetW (patch 0023), the big-endian views and the length
//          of __FILE__ (tests/game_probe.cpp, compiled as game code)
//   trace  the per-frame state trace (RE4_TRACE, runtime/state_trace.cpp)
//          through PADRead, and the coverage log of GetDataExt (patch 0025)
//   tasks  the game's own task scheduler (scheduler.cpp: TaskExec, TaskSleep,
//          TaskExit, iTaskExec) on the OS thread emulation, plus VI retraces
#include "re4_cpu_info.h"
#include "re4_gx_frame.h"
#include "re4_runtime.h"
#include "re4_ppc.h"
#include "re4/port/sha256.h"
#include "yz2_fixtures.h"

#include <dlfcn.h>
#include <link.h>
#include <unistd.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <string>
#include <vector>

// u32 of the game (port/whole/include/types.h): unsigned long on ILP32 (as the
// GameCube headers write it), 32 bits on LP64; part of the C++ names of the
// game functions declared here
#if __SIZEOF_LONG__ == 4
typedef unsigned long game_u32;
#else
typedef unsigned int game_u32;
#endif

namespace {

int gFailures;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            re4_log("  check failed: %s (%s:%d)", #cond, __FILE__, __LINE__); \
            ok = false;                                                   \
        }                                                                 \
    } while (0)

void report(const char* name, bool ok)
{
    re4_log("runtime-test %s: %s", name, ok ? "ok" : "FAILED");
    if (!ok) {
        gFailures++;
    }
}

void putBe32(unsigned char* p, unsigned v)
{
    p[0] = (unsigned char) (v >> 24);
    p[1] = (unsigned char) (v >> 16);
    p[2] = (unsigned char) (v >> 8);
    p[3] = (unsigned char) v;
}

}  // namespace

// --- OSLink -------------------------------------------------------------------

struct TestModuleHeader {  // OSModuleHeader (OSModule.h), host view after OSLink
    unsigned id, next, prev, numSections, sectionInfoOffset, nameOffset, nameSize, version;
    unsigned bssSize, relOffset, impOffset, impSize;
    unsigned char prologSection, epilogSection, unresolvedSection, bssSection;
    unsigned prolog, epilog, unresolved, align, bssAlign, fixSize;
};

extern "C" int OSLink(void* info, void* bss);
extern "C" int OSUnlink(void* info);

static void writeDiscRel(unsigned char* p, unsigned id)
{
    memset(p, 0, sizeof(TestModuleHeader));
    putBe32(p + 0x00, id);
    putBe32(p + 0x0C, 4);       // numSections
    putBe32(p + 0x10, 0x4C);    // sectionInfoOffset
    putBe32(p + 0x1C, 3);       // version
    putBe32(p + 0x20, 0x40);    // bssSize
    p[0x30] = 1;                // prologSection
    p[0x31] = 1;                // epilogSection
    putBe32(p + 0x34, 0x10);    // prolog: offset in its section, as on disc
    putBe32(p + 0x38, 0x20);    // epilog
    putBe32(p + 0x3C, 0x30);    // unresolved
    putBe32(p + 0x40, 0x20);    // align
}

static void testLink()
{
    bool ok = true;
    const unsigned kId = 0xF001;
    re4_module_register(kId, "re4test_rel");
    CHECK(re4_mem1_init());
    // Two REL images in MEM1, as the game reads them from disc.
    unsigned char* rel = (unsigned char*) (unsigned long) (RE4_MEM1_BASE + 0x01000000);
    unsigned char* rel2 = rel + 0x1000;
    unsigned char* bss = rel + 0x2000;
    TestModuleHeader* h = (TestModuleHeader*) rel;
    writeDiscRel(rel, kId);
    memset(bss, 0xAA, 0x40);

    CHECK(re4_rel_header_to_host(rel) == 1);
    CHECK(h->id == kId && h->version == 3 && h->bssSize == 0x40 && h->prologSection == 1);
    CHECK(re4_rel_header_to_host(rel) == 0);  // idempotent

    // a section of the REL's image in game memory (1.4.0, the shooting gallery's rounds)
    putBe32(rel + 0x4C + 2 * 8, 0x101);  // section 2: at 0x100 (bit 0: code), 0x40 bytes
    putBe32(rel + 0x4C + 2 * 8 + 4, 0x40);
    unsigned sectionSize = 1;
    CHECK(re4_module_section("re4test_rel", 2, &sectionSize) == 0 && sectionSize == 0);  // not linked yet

    CHECK(OSLink(rel, bss) == 1);
    CHECK(re4_module_section("re4test_rel", 2, &sectionSize) == rel + 0x100 && sectionSize == 0x40);
    CHECK(re4_module_section("re4test_rel", 1, &sectionSize) == 0 && sectionSize == 0);
    CHECK(re4_module_section("re4test_rel", 4, &sectionSize) == 0);
    void* handle = re4_module_load("re4test_rel");
    CHECK(handle != 0);
    if (!handle) {
        report("link", false);
        return;
    }
    int (*state)() = (int (*)()) dlsym(handle, "re4test_rel_state");
    void (*bump)() = (void (*)()) dlsym(handle, "re4test_rel_bump");
    void (*setCounter)(int*) = (void (*)(int*)) dlsym(handle, "re4test_rel_set_dtor_counter");
    CHECK(state && bump && setCounter);
    CHECK(h->prolog == (unsigned) (unsigned long) dlsym(handle, "_prolog"));
    CHECK(h->epilog == (unsigned) (unsigned long) dlsym(handle, "_epilog"));
    CHECK(h->unresolved == (unsigned) (unsigned long) dlsym(handle, "_unresolved"));
    CHECK(bss[0] == 0 && bss[0x3F] == 0);
    CHECK(*(unsigned*) (unsigned long) (RE4_MEM1_BASE + 0x30C8) == (unsigned) (unsigned long) rel);

    int dtors = 0;
    setCounter(&dtors);
    ((void (*)()) (unsigned long) h->prolog)();  // DLL_PROLOG
    bump();
    CHECK(state() == 108);

    // Pause and resume (cRoomData::stopRelData / restartRelData): same header,
    // state kept; the GameCube epilog ran the static destructors.
    ((void (*)()) (unsigned long) h->epilog)();
    CHECK(OSUnlink(rel) == 1);
    CHECK(dtors == 1);
    CHECK(*(unsigned*) (unsigned long) (RE4_MEM1_BASE + 0x30C8) == 0);
    CHECK(OSUnlink(rel) == 0);  // not linked any more
    CHECK(OSLink(rel, bss) == 1);
    CHECK(re4_module_load("re4test_rel") == handle);
    CHECK(state() == 108);
    CHECK(OSUnlink(rel) == 1);
    // A relink is told by the header alone, however many other headers were
    // linked in between (a list of 64 forgot the room REL after a long session).
    for (int k = 0; k < 80; k++) {
        unsigned char* copy = rel + 0x3000 + k * 0x60;
        memcpy(copy, rel, sizeof(TestModuleHeader));
        CHECK(OSLink(copy, 0) == 1);
        CHECK(OSUnlink(copy) == 1);
    }
    CHECK(OSLink(rel, bss) == 1);
    CHECK(re4_module_load("re4test_rel") == handle);
    CHECK(state() == 108);
    CHECK(OSUnlink(rel) == 1);

    // The REL read from disc again: the library starts from its initial data,
    // and the destructors that already ran do not run again on unload.
    writeDiscRel(rel2, kId);
    CHECK(OSLink(rel2, 0) == 1);
    handle = re4_module_load("re4test_rel");
    state = (int (*)()) dlsym(handle, "re4test_rel_state");
    CHECK(state && state() == 7);
    CHECK(dtors == 1);
    CHECK(OSUnlink(rel2) == 1);

    // (1.2.2) A header the game freed without unlinking it (its archive gone, e.g. a cutscene's module) and the memory
    // used again: OSLink and OSUnlink never follow its next / prev (until 1.2.1 the list in game memory: SIGSEGV).
    {
        unsigned char* a = rel + 0x5000;
        unsigned char* b = rel + 0x5100;
        unsigned char* c = rel + 0x5200;
        writeDiscRel(a, kId);
        writeDiscRel(b, kId);
        writeDiscRel(c, kId);
        CHECK(OSLink(a, 0) == 1);
        CHECK(OSLink(b, 0) == 1);
        memset(a, 0x5A, 0x4C);  // freed, an enemy's data over it: next / prev point nowhere
        CHECK(OSLink(c, 0) == 1);
        CHECK(OSUnlink(b) == 1);
        CHECK(OSUnlink(c) == 1);
        CHECK(OSUnlink(b) == 0);
        CHECK(*(unsigned*) (unsigned long) (RE4_MEM1_BASE + 0x30C8) == (unsigned) (unsigned long) a);  // still listed
        writeDiscRel(a, kId);  // a new module read to the same place
        CHECK(OSLink(a, 0) == 1);
        CHECK(OSUnlink(a) == 1);
        CHECK(*(unsigned*) (unsigned long) (RE4_MEM1_BASE + 0x30C8) == 0);
        CHECK(*(unsigned*) (unsigned long) (RE4_MEM1_BASE + 0x30CC) == 0);
    }

    // Not a module of this game / not a REL header.
    writeDiscRel(rel2, 0xBEEF);
    CHECK(OSLink(rel2, 0) == 0);
    memset(rel2, 0x5A, 0x4C);
    CHECK(OSLink(rel2, 0) == 0);
    report("link", ok);
}

// --- DVD ----------------------------------------------------------------------

struct TestCommandBlock {  // DVDCommandBlock (dvd.h): 0x30 bytes, 0x48 on LP64 (four pointers)
    unsigned char bytes[sizeof(void*) == 4 ? 0x30 : 0x48];
} __attribute__((aligned(sizeof(void*))));
struct TestFileInfo {  // DVDFileInfo (dvd.h)
    TestCommandBlock cb;
    unsigned startAddr;
    unsigned length;
    void* callback;
};
static_assert(sizeof(TestFileInfo) == (sizeof(void*) == 4 ? 0x3C : 0x58), "DVDFileInfo (dvd.cpp)");
struct TestDiskID {
    char gameName[4];
    char company[2];
    unsigned char diskNumber, gameVersion, streaming, streamingBufSize, padding[22];
};
struct TestDir {
    unsigned entryNum, location, next;
};
struct TestDirEntry {
    unsigned entryNum;
    int isDir;
    char* name;
};

extern "C" {
int DVDConvertPathToEntrynum(const char* path);
int DVDFastOpen(int entrynum, TestFileInfo* fi);
int DVDOpen(const char* path, TestFileInfo* fi);
int DVDReadAsyncPrio(TestFileInfo* fi, void* addr, int length, int offset,
                     void (*cb)(int, TestFileInfo*), int prio);
void* DVDGetFSTLocation(void);
TestDiskID* DVDGetCurrentDiskID(void);
int DVDOpenDir(const char* path, TestDir* dir);
int DVDReadDir(TestDir* dir, TestDirEntry* entry);
int DVDChangeDiskAsync(TestCommandBlock* block, TestDiskID* id, void (*cb)(int, TestCommandBlock*));
int DVDGetCommandBlockStatus(const void* block);
int DVDCancelAsync(void* block, void (*cb)(int, TestCommandBlock*));
}

namespace {

struct FstEntry {
    bool dir;
    std::string name;
    unsigned a, b;  // file: data, size / dir: parent, end
};

// Big-endian FST as on the disc: entries, then the name table.
std::vector<unsigned char> buildFst(const std::vector<FstEntry>& entries)
{
    std::string names;
    std::vector<unsigned char> out((entries.size() + 1) * 12);
    out[0] = 1;
    putBe32(&out[8], (unsigned) entries.size() + 1);
    for (size_t i = 0; i < entries.size(); i++) {
        unsigned char* e = &out[(i + 1) * 12];
        putBe32(e, (unsigned) names.size());
        e[0] = entries[i].dir ? 1 : 0;
        putBe32(e + 4, entries[i].a);
        putBe32(e + 8, entries[i].b);
        names += entries[i].name;
        names += '\0';
    }
    out.insert(out.end(), names.begin(), names.end());
    return out;
}

bool writeFile(const std::string& path, const void* data, size_t size)
{
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) {
        return false;
    }
    bool ok = fwrite(data, 1, size, f) == size;
    fclose(f);
    return ok;
}

bool makeDirs(const std::string& path)
{
    std::string cmd = "mkdir -p '" + path + "'";
    return system(cmd.c_str()) == 0;
}

int gReadResult = -99;
void onRead(int result, TestFileInfo*)
{
    gReadResult = result;
}
int gChangeResult = -99;
void onChange(int result, TestCommandBlock*)
{
    gChangeResult = result;
}

}  // namespace

static void testDvd()
{
    bool ok = true;
    char tmpl[] = "/tmp/re4-dvd-test-XXXXXX";
    const char* root = mkdtemp(tmpl);
    CHECK(root != 0);
    if (!root) {
        report("dvd", false);
        return;
    }
    std::string base = root;
    // disc 0: /bgm/Bio4Str.hed, /bgm/sub/x.dat, /etc.dat ; disc 1: /disc2.txt
    const char hed[] = "HED0123456789abcdef";  // 19 bytes
    std::vector<FstEntry> fst0 = {
        {true, "bgm", 0, 5},
        {false, "Bio4Str.hed", 0x1000, sizeof(hed) - 1},
        {true, "sub", 1, 5},
        {false, "x.dat", 0x2000, 4},
        {false, "etc.dat", 0x3000, 3},
    };
    std::vector<FstEntry> fst1 = {{false, "disc2.txt", 0x1000, 5}};
    std::vector<unsigned char> f0 = buildFst(fst0), f1 = buildFst(fst1);
    unsigned char boot0[0x40] = "G4BE08", boot1[0x40] = "G4BE08";
    boot1[6] = 1;
    CHECK(makeDirs(base + "/disc0/sys") && makeDirs(base + "/disc0/files/bgm/sub") &&
          makeDirs(base + "/disc1/sys") && makeDirs(base + "/disc1/files"));
    CHECK(writeFile(base + "/disc0/sys/fst.bin", f0.data(), f0.size()));
    CHECK(writeFile(base + "/disc0/sys/boot.bin", boot0, sizeof(boot0)));
    CHECK(writeFile(base + "/disc0/files/bgm/Bio4Str.hed", hed, sizeof(hed) - 1));
    CHECK(writeFile(base + "/disc0/files/bgm/sub/x.dat", "XDAT", 4));
    CHECK(writeFile(base + "/disc0/files/etc.dat", "ETC", 3));
    CHECK(writeFile(base + "/disc1/sys/fst.bin", f1.data(), f1.size()));
    CHECK(writeFile(base + "/disc1/sys/boot.bin", boot1, sizeof(boot1)));
    CHECK(writeFile(base + "/disc1/files/disc2.txt", "disc2", 5));

    char saved[1024];
    snprintf(saved, sizeof(saved), "%s", re4_data_dir());
    re4_set_data_dir(root);

    CHECK(DVDConvertPathToEntrynum("bgm/Bio4Str.hed") == 2);
    CHECK(DVDConvertPathToEntrynum("BGM/BIO4STR.HED") == 2);
    CHECK(DVDConvertPathToEntrynum("/bgm/sub/../../etc.dat") == 5);
    CHECK(DVDConvertPathToEntrynum("bgm/sub/x.dat") == 4);
    CHECK(DVDConvertPathToEntrynum("bgm") == 1);
    CHECK(DVDConvertPathToEntrynum("bgm/missing.dat") == -1);
    CHECK(DVDConvertPathToEntrynum("etc.dat/x") == -1);
    CHECK(re4_dvd_inserted_disc() == 0);
    CHECK(memcmp(DVDGetCurrentDiskID()->gameName, "G4BE", 4) == 0 && DVDGetCurrentDiskID()->diskNumber == 0);
    void* fstAddr = DVDGetFSTLocation();
    CHECK(re4_in_mem1(fstAddr) && memcmp(fstAddr, f0.data(), f0.size()) == 0);

    TestFileInfo fi;
    memset(&fi, 0, sizeof(fi));
    CHECK(DVDFastOpen(2, &fi) == 1 && fi.length == sizeof(hed) - 1 && fi.startAddr == 0x1000);
    CHECK(DVDFastOpen(1, &fi) == 0);  // a directory
    CHECK(DVDOpen("bgm/Bio4Str.hed", &fi) == 1);
    // Reads are 32-byte multiples; the part beyond the file end reads as zero.
    unsigned char buf[64];
    memset(buf, 0xEE, sizeof(buf));
    CHECK(DVDReadAsyncPrio(&fi, buf, 32, 0, onRead, 2) == 1);
    CHECK(gReadResult == 32 && memcmp(buf, hed, sizeof(hed) - 1) == 0 && buf[19] == 0 && buf[31] == 0 &&
          buf[32] == 0xEE);
    CHECK(DVDReadAsyncPrio(&fi, buf, 32, 3, onRead, 2) == 1 && gReadResult == 32 && buf[0] == '0');
    // Started inside an interrupt handler (the sound driver's stream refill in
    // the audio frame), a read completes when the handler has returned: the
    // data is there, the block stays busy and the callback waits.
    gReadResult = -99;
    re4_os_interrupt_begin();
    CHECK(DVDReadAsyncPrio(&fi, buf, 32, 0, onRead, 2) == 1 && gReadResult == -99 &&
          DVDGetCommandBlockStatus(&fi) == 1 && memcmp(buf, hed, 8) == 0);
    re4_os_interrupt_end();
    CHECK(gReadResult == 32 && DVDGetCommandBlockStatus(&fi) == 0);
    // cancelled before the handler returned: the callback gets -3
    gReadResult = -99;
    re4_os_interrupt_begin();
    CHECK(DVDReadAsyncPrio(&fi, buf, 32, 0, onRead, 2) == 1);
    CHECK(DVDCancelAsync(&fi, 0) == 1 && gReadResult == -99);
    re4_os_interrupt_end();
    CHECK(gReadResult == -3 && DVDGetCommandBlockStatus(&fi) == 10);

    TestDir dir;
    TestDirEntry ent;
    CHECK(DVDOpenDir("bgm", &dir) == 1);
    CHECK(DVDReadDir(&dir, &ent) == 1 && ent.entryNum == 2 && !ent.isDir && strcmp(ent.name, "Bio4Str.hed") == 0);
    CHECK(DVDReadDir(&dir, &ent) == 1 && ent.entryNum == 3 && ent.isDir && strcmp(ent.name, "sub") == 0);
    CHECK(DVDReadDir(&dir, &ent) == 0);

    // Disc change to disc 2 (the game's cDvd::DiscChange).
    TestDiskID id;
    memset(&id, 0, sizeof(id));
    memcpy(id.gameName, "G4BE", 4);
    memcpy(id.company, "08", 2);
    id.diskNumber = 1;
    TestCommandBlock block;
    CHECK(DVDChangeDiskAsync(&block, &id, onChange) == 1 && gChangeResult == 0);
    CHECK(re4_dvd_inserted_disc() == 1 && DVDGetCurrentDiskID()->diskNumber == 1);
    CHECK(DVDConvertPathToEntrynum("disc2.txt") == 1 && DVDConvertPathToEntrynum("etc.dat") == -1);
    CHECK(DVDOpen("disc2.txt", &fi) == 1);
    CHECK(DVDReadAsyncPrio(&fi, buf, 32, 0, onRead, 2) == 1 && gReadResult == 32 && memcmp(buf, "disc2", 5) == 0);

    re4_set_data_dir(saved);
    std::string cmd = "rm -rf '" + base + "'";
    CHECK(system(cmd.c_str()) == 0);
    report("dvd", ok);
}

// The release from each disc header (port/docs/retail-eu-plan.md): debug build, European and US
// release, a header without the table's place (the test above), another game.
extern "C" void re4_core_debug_menu(void);    // runtime/core_api.cpp
extern "C" int re4_debug_menu_request(void);

static void testDiscRelease()
{
    bool ok = true;
    char tmpl[] = "/tmp/re4-release-test-XXXXXX";
    const char* root = mkdtemp(tmpl);
    CHECK(root != 0);
    if (!root) {
        report("disc release", false);
        return;
    }
    std::string base = root;
    std::vector<unsigned char> fst = buildFst({{false, "a.dat", 0x1000, 1}});
    char saved[1024];
    snprintf(saved, sizeof(saved), "%s", re4_data_dir());
    struct Case {
        const char* id;
        unsigned fstOffset;
        unsigned size;
        int release;
    } cases[] = {
        {"G4BE08", 0x28FE00, 0x440, RE4_DISC_DEBUG},  {"G4BP08", 0x236500, 0x440, RE4_DISC_RETAIL_EU},
        {"G4BE08", 0x231A00, 0x440, RE4_DISC_RETAIL_US}, {"G4BE08", 0, 0x40, RE4_DISC_DEBUG},
        {"GXXE01", 0x28FE00, 0x440, RE4_DISC_UNKNOWN},   {"G4BJ08", 0x235300, 0x440, RE4_DISC_RETAIL_JP},
        {"G4BJ08", 0x235300, 0x440, RE4_DISC_RETAIL_JP},
    };
    int n = 0;
    for (const Case& c : cases) {
        std::string dir = base + "/case" + std::to_string(n++);
        unsigned char boot[0x440];
        memset(boot, 0, sizeof(boot));
        memcpy(boot, c.id, 6);
        if (c.size >= 0x428) {
            boot[0x424] = (unsigned char) (c.fstOffset >> 24);
            boot[0x425] = (unsigned char) (c.fstOffset >> 16);
            boot[0x426] = (unsigned char) (c.fstOffset >> 8);
            boot[0x427] = (unsigned char) c.fstOffset;
        }
        CHECK(makeDirs(dir + "/disc0/sys") && makeDirs(dir + "/disc0/files"));
        CHECK(writeFile(dir + "/disc0/sys/fst.bin", fst.data(), fst.size()));
        CHECK(writeFile(dir + "/disc0/sys/boot.bin", boot, c.size));
        CHECK(writeFile(dir + "/disc0/files/a.dat", "A", 1));
        // the last Japanese case: the Korean translation's main.dol (two instructions, retail-jp-plan.md)
        const bool korean = &c == &cases[sizeof(cases) / sizeof(cases[0]) - 1];
        if (korean) {
            std::vector<unsigned char> dol(0x29cd8, 0);
            const unsigned char li30[4] = {0x3B, 0xC0, 0x00, 0x01}, li31[4] = {0x3B, 0xE0, 0x00, 0x01};
            memcpy(&dol[0x14b7c], li30, 4);
            memcpy(&dol[0x29cd4], li31, 4);
            CHECK(writeFile(dir + "/disc0/sys/main.dol", dol.data(), dol.size()));
        }
        re4_set_data_dir(dir.c_str());
        CHECK(re4_disc_release() == c.release);
        CHECK(re4_disc_retail_kr() == (korean ? 1 : 0));
        CHECK(re4_disc_retail_us() == (c.release == RE4_DISC_RETAIL_US));
        const bool retail = c.release == RE4_DISC_RETAIL_EU || c.release == RE4_DISC_RETAIL_US ||
                            c.release == RE4_DISC_RETAIL_JP;
        CHECK(re4_disc_retail() == (retail ? 1 : 0));
        // the game sees the header's id, the debug build's for the European and Japanese discs (memory
        // card files)
        const bool asDebug = c.release == RE4_DISC_RETAIL_EU || c.release == RE4_DISC_RETAIL_JP;
        CHECK(memcmp(DVDGetCurrentDiskID()->gameName, asDebug ? "G4BE" : c.id, 4) == 0);
        // SELECT held (the app): the debug menu, none with the retail discs (R6)
        re4_core_debug_menu();
        CHECK(re4_debug_menu_request() == (retail ? 0 : 1));
    }
    re4_set_data_dir((base + "/none").c_str());
    CHECK(re4_disc_release() == RE4_DISC_UNKNOWN);
    re4_set_data_dir(saved);
    std::string cmd = "rm -rf '" + base + "'";
    CHECK(system(cmd.c_str()) == 0);
    report("disc release", ok);
}

extern "C" int re4_formats_retail_order(void* data, unsigned size, const char* name);

// A big-endian archive body (count, rel, 0, 0, offsets, tags) with entries 0x20 apart.
static std::vector<unsigned char> retailBody(const std::vector<std::string>& tags)
{
    unsigned n = (unsigned) tags.size(), first = (0x10 + n * 8 + 0x1F) & ~0x1Fu;
    std::vector<unsigned char> b(first + n * 0x20);
    auto put = [&](unsigned at, unsigned v) {
        b[at] = (unsigned char) (v >> 24);
        b[at + 1] = (unsigned char) (v >> 16);
        b[at + 2] = (unsigned char) (v >> 8);
        b[at + 3] = (unsigned char) v;
    };
    put(0, n);
    for (unsigned i = 0; i < n; i++) {
        put(0x10 + i * 4, first + i * 0x20);
        memcpy(&b[0x10 + n * 4 + i * 4], tags[i].c_str(), tags[i].size());
    }
    return b;
}

static unsigned bodyOffset(const std::vector<unsigned char>& b, unsigned i)
{
    const unsigned char* p = &b[0x10 + i * 4];
    return (unsigned) p[0] << 24 | (unsigned) p[1] << 16 | (unsigned) p[2] << 8 | p[3];
}

static std::string bodyTag(const std::vector<unsigned char>& b, unsigned n, unsigned i)
{
    return std::string((const char*) &b[0x10 + n * 4 + i * 4]);
}

// The European archive order put back into the debug build's (formats.cpp retailOrder,
// port/docs/retail-eu-plan.md R2): Ada's rifle and Krauser, a table already in the debug order and
// one of another size left alone.
static void testRetailOrder()
{
    bool ok = true;
    std::vector<unsigned char> w = retailBody({"TPL", "BIN", "BIN", "BIN", "FCV"});
    unsigned o[5];
    for (unsigned i = 0; i < 5; i++) {
        o[i] = bodyOffset(w, i);
    }
    CHECK(re4_formats_retail_order(w.data(), (unsigned) w.size(), "ss/cmn/ss_wep40.dat") == 1);
    CHECK(bodyOffset(w, 0) == o[0] && bodyOffset(w, 1) == o[1] && bodyOffset(w, 2) == o[3] &&
          bodyOffset(w, 3) == o[4] && bodyOffset(w, 4) == o[2]);
    CHECK(bodyTag(w, 5, 2) == "BIN" && bodyTag(w, 5, 3) == "FCV" && bodyTag(w, 5, 4) == "BIN");
    CHECK(re4_formats_retail_order(w.data(), (unsigned) w.size(), "ss/cmn/ss_wep40.dat") == 0);  // put back already
    std::vector<unsigned char> d = retailBody({"TPL", "BIN", "BIN", "FCV"});  // the debug build's file
    std::vector<unsigned char> d0 = d;
    CHECK(re4_formats_retail_order(d.data(), (unsigned) d.size(), "ss/cmn/ss_wep40.dat") == 0 && d == d0);

    std::vector<std::string> kt(146, "FCV");
    const char* eu[] = {"BIN", "TPL", "BIN", "TPL", "BIN", "TPL", "BIN", "BIN", "BIN", "BIN", "BIN", "TPL", "TPL", "TPL"};
    for (unsigned i = 0; i < 14; i++) {
        kt[i] = eu[i];
    }
    std::vector<unsigned char> k = retailBody(kt);
    unsigned ko[146];
    for (unsigned i = 0; i < 146; i++) {
        ko[i] = bodyOffset(k, i);
    }
    CHECK(re4_formats_retail_order(k.data(), (unsigned) k.size(), "em/pl0a.drs") == 1);
    const unsigned from[8] = {6, 12, 7, 8, 9, 10, 11, 13};
    const char* dbg[8] = {"BIN", "TPL", "BIN", "BIN", "BIN", "BIN", "TPL", "TPL"};
    for (unsigned i = 0; i < 8; i++) {
        CHECK(bodyOffset(k, 6 + i) == ko[from[i]] && bodyTag(k, 146, 6 + i) == dbg[i]);
    }
    CHECK(bodyOffset(k, 5) == ko[5] && bodyOffset(k, 14) == ko[14]);
    std::vector<unsigned char> s = retailBody({"BIN", "TPL"});  // another archive: no rule
    std::vector<unsigned char> s0 = s;
    CHECK(re4_formats_retail_order(s.data(), (unsigned) s.size(), "em/pl00.drs") == 0 && s == s0);
    report("retail order", ok);
}

// --- yz2 ----------------------------------------------------------------------

// The game's set-up half (src/game/yz2code.cpp, in libre4_main).
game_u32 Yz2DecodeSet(char* str, void* buf);
void Yz2DecodeExec(void* dst);

static bool decodeFixture(const unsigned char* data, size_t size, size_t outSize, const char* sha)
{
    // The stream starts at the next 32-byte boundary after the header text,
    // counted from the absolute address: the input must be 32-byte aligned.
    std::vector<unsigned char> input(size + 64), work(0x142800 + 32), out(outSize + 1, 0xCD);
    unsigned char* in = (unsigned char*) (((unsigned long) input.data() + 31) & ~31ul);
    unsigned char* w = (unsigned char*) (((unsigned long) work.data() + 31) & ~31ul);
    memcpy(in, data, size);
    if (Yz2DecodeSet((char*) in, w) != outSize) {
        return false;
    }
    Yz2DecodeExec(out.data());
    return re4::port::sha256(out.data(), outSize) == sha && out[outSize] == 0xCD;
}

static void testYz2()
{
    namespace f = re4::port::fixtures;
    bool ok = true;
    // Output digests from port/tests/yz2_fixtures.json (tools/motion/yz2.py).
    CHECK(decodeFixture(f::literals, sizeof(f::literals), f::literalsOutputBytes,
                        "40aff2e9d2d8922e47afd4648e6967497158785fbd1da870e7110266bf944880"));
    CHECK(decodeFixture(f::matches, sizeof(f::matches), f::matchesOutputBytes,
                        "06f469c97c14e84c74853bb96aa79305eb4f6635291bf1202c4fdadb82706204"));
    CHECK(decodeFixture(f::adaptive, sizeof(f::adaptive), f::adaptiveOutputBytes,
                        "9b4b7f1dbab3c2b32e8761be77968d129e9859f5b38c08c524e4850bf2ee228b"));
    report("yz2", ok);
}

// --- task scheduler and VI ----------------------------------------------------

// The game's scheduler (src/game/scheduler.cpp) and heap set-up, in libre4_main.
struct TaskFunc {  // port/whole/include/re4_task_func.h: one pointer
    void* p;
};
struct TASK;
void SystemMemInit();
void TaskSchedulerInit();
struct HEAP_TBL {  // include/main_mem.h
    int handle;
    void* start;
    void* end;
    unsigned char status;
    unsigned char pad_D[3];
};
extern HEAP_TBL Heap[13];
TASK* TaskExec(int level, TaskFunc func, void* arg);
TASK* iTaskExec(TaskFunc func);
void TaskScheduler();
void iTaskScheduler();
void TaskSleep(int frames);
void TaskExit();
void iTaskExit();
unsigned char TaskStatus(int level);

extern "C" {
void OSInit(void);
typedef void (*VIRetraceCallback)(unsigned);
VIRetraceCallback VISetPostRetraceCallback(VIRetraceCallback cb);
void VIInit(void);
void VIWaitForRetrace(void);
unsigned VIGetRetraceCount(void);
int re4probe_valid_ptr(int onThread);  // tests/game_probe.cpp
void re4_gx_sync(void);               // runtime/gx_thread.cpp
void re4_gx_set_drawless(int every);  // runtime/gx_decode.cpp
}

// A chunk the GP finished: with the GP on its own thread (RE4_GX_THREAD=1) once it caught up with
// what the test sent (the test's own thread; a renderer thread takes chunks as they come)
static const Re4GxChunk* re4gx_test_take()
{
    re4_gx_sync();
    return re4_core_gx_acquire();
}

namespace {

char gTrace[128];
int gTraceLen;
unsigned gLastRetrace;
int gRetraceCalls;

void trace(char c)
{
    if (gTraceLen < (int) sizeof(gTrace) - 1) {
        gTrace[gTraceLen++] = c;
    }
}

void taskA(int)
{
    for (;;) {
        trace('A');
        TaskSleep(1);
    }
}

void taskB(int)
{
    for (int i = 0; i < 3; i++) {
        trace('B');
        TaskSleep(2);
    }
    TaskExit();
}

void taskIsr(int)
{
    trace('C');
    iTaskExit();
}

void onRetrace(unsigned count)
{
    gLastRetrace = count;
    gRetraceCalls++;
}

int gValidPtrOnThread = -1;
unsigned long gHeapEnd;

// /proc/self/maps: the mapping holding `a` ([*lo, *hi), its protection in prot[5]); false when none
bool findMapping(unsigned long a, unsigned long* lo, unsigned long* hi, char* prot)
{
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) {
        return false;
    }
    char line[512];
    bool found = false;
    while (!found && fgets(line, sizeof(line), f)) {
        unsigned long b = 0, e = 0;
        char pr[8] = {};
        if (sscanf(line, "%lx-%lx %4s", &b, &e, pr) == 3 && a >= b && a < e) {
            *lo = b;
            *hi = e;
            memcpy(prot, pr, 5);
            found = true;
        }
    }
    fclose(f);
    return found;
}

// re4_valid_port_ptr on this OS thread's stack: the stack counts, its guard pages (PROT_NONE, the
// same mapping) do not (reports of 08.11.2026: a model pointer into a guard page passed the state
// bridge's check, SIGSEGV SEGV_ACCERR). Bits: 1 the stack refused, 2 the low guard taken, 4 the
// high guard taken; 8 no guard found next to the stack (nothing to check)
int gStackGuardCheck = -1;

int stackGuardCheck()
{
    volatile int local = 0;
    unsigned long a = (unsigned long) &local, lo = 0, hi = 0, glo = 0, ghi = 0;
    char prot[5] = {}, gprot[5] = {};
    int bits = re4_valid_port_ptr((const void*) &local) ? 0 : 1;
    int guards = 0;
    if (findMapping(a, &lo, &hi, prot)) {
        if (findMapping(lo - 1, &glo, &ghi, gprot) && gprot[0] == '-') {
            guards++;
            bits |= re4_valid_port_ptr((const void*) (lo - 1)) ? 2 : 0;
        }
        if (findMapping(hi, &glo, &ghi, gprot) && gprot[0] == '-') {
            guards++;
            bits |= re4_valid_port_ptr((const void*) hi) ? 4 : 0;
        }
    }
    return bits | (guards == 0 ? 8 : 0);
}

int taskTestMain()
{
    gValidPtrOnThread = re4probe_valid_ptr(1);
    gStackGuardCheck = stackGuardCheck();
    OSInit();
    SystemMemInit();
    gHeapEnd = (unsigned long) Heap[0].end;
    TaskSchedulerInit();
    TaskExec(1, TaskFunc{(void*) taskA}, 0);
    TaskExec(3, TaskFunc{(void*) taskB}, 0);
    iTaskExec(TaskFunc{(void*) taskIsr});
    for (int frame = 0; frame < 8; frame++) {
        trace('|');
        TaskScheduler();
        iTaskScheduler();
    }
    // the video clock may have run since an earlier test (stream: SceSleep
    // outside a scenario task waits for retraces): catch up first, so the
    // three waits below see one retrace each
    VIWaitForRetrace();
    VISetPostRetraceCallback(onRetrace);
    unsigned before = VIGetRetraceCount();
    for (int i = 0; i < 3; i++) {
        VIWaitForRetrace();
    }
    return (int) (VIGetRetraceCount() - before);
}

}  // namespace

static void testTasks()
{
    bool ok = true;
    int retraces = re4_os_run(taskTestMain);
    // Task A sleeps one frame, B two frames and exits after its third turn,
    // the background (ISR) task runs once, in the frame it was started.
    CHECK(strcmp(gTrace, "|ABC|A|AB|A|AB|A|A|A") == 0);
    if (strcmp(gTrace, "|ABC|A|AB|A|AB|A|A|A") != 0) {
        re4_log("  trace: %s", gTrace);
    }
    CHECK(TaskStatus(3) == 0 && TaskStatus(1) != 0);
    // the game's heaps end where the runtime puts the FST (patch 0245 Heap_end_addr and re4_mem1_map.h
    // RE4_MEM1_HEAP_END: 0x826F4000 on ILP32 and LP64 since 1.1.0)
    CHECK(gHeapEnd == RE4_MEM1_FST_ADDR);
    if (gHeapEnd != RE4_MEM1_FST_ADDR) {
        re4_log("  heap end 0x%lx, FST at 0x%x", gHeapEnd, RE4_MEM1_FST_ADDR);
    }
    // VALID_PTR (patch 0037) on an OS thread's stack and outside one
    CHECK(gValidPtrOnThread == 0);
    CHECK(re4probe_valid_ptr(0) == 0);
    if (gValidPtrOnThread != 0) {
        re4_log("  VALID_PTR failures: 0x%x", gValidPtrOnThread);
    }
    // ... and not on its guard pages
    CHECK(gStackGuardCheck == 0);
    if (gStackGuardCheck != 0) {
        re4_log("  stack guard check: 0x%x", gStackGuardCheck);
    }
    CHECK(retraces == 3 && gRetraceCalls == 3 && gLastRetrace == VIGetRetraceCount());
    // hang search: every OS thread with the place it waits; task A sleeps in
    // TaskSleep (recorded when RE4_WAIT_TRACE=1, as whole_build.sh runs it)
    char path[] = "/tmp/re4-threads-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    if (fd >= 0) {
        re4_os_dump_threads(fd);
        lseek(fd, 0, SEEK_SET);
        static char dump[32768];
        ssize_t n = read(fd, dump, sizeof(dump) - 1);
        dump[n > 0 ? n : 0] = 0;
        close(fd);
        unlink(path);
        const char* waitTrace = getenv("RE4_WAIT_TRACE");
        CHECK(strstr(dump, "OS thread") != 0);
        CHECK(!(waitTrace && *waitTrace == '1') || strstr(dump, "TaskSleep") != 0);
        if (waitTrace && *waitTrace == '1' && !strstr(dump, "TaskSleep")) {
            re4_log("  thread dump:\n%s", dump);
        }
    }
    report("tasks", ok);
}

// --- the game's DVD queue ------------------------------------------------------

extern "C" void OSInit(void);
void SystemMemInit();

struct DVD_READINFO {  // include/dvd.h; the name is part of the C++ symbols
    unsigned start_addr[2][32];
    unsigned read_size[2][32];
    unsigned mram_readsize;
    unsigned aram_readsize;
};
struct cDvd {  // the members used here (include/dvd.h); the object is the game's
    void Init();
    void Watcher();
    int ReadCheck(int id, DVD_READINFO* info);
};
extern cDvd Dvd;
int DvdReadN(const char* name, void* dst, int a, int b, int c, int mode, const char* file, int line);

namespace {

std::string gQueueDir;
bool gQueueOk;
int gFastFrames, gTitleFrames, gPacedFrames;

// An asynchronous read through the queue as the game's frame runs it (the
// watcher starts the read task, the scheduler runs it): the frames until it is in.
int readFrames(const char* name)
{
    int req = DvdReadN(name, 0, 0, 0, 0, 0x8000 | 0x4, __FILE__, __LINE__);
    if (req < 0) {
        return -1;
    }
    DVD_READINFO info;
    for (int frame = 1; frame <= 100; frame++) {
        Dvd.Watcher();
        TaskScheduler();
        iTaskScheduler();
        if (Dvd.ReadCheck(req, &info) == 1) {
            return frame;
        }
    }
    return 1000;
}

int dvdQueueMain()
{
    bool ok = true;
    OSInit();
    SystemMemInit();
    Dvd.Init();
    // mode: 0x8000 part table at the file start, 0x4 destination from the
    // current heap, 0x1 synchronous (as the boot code reads its tables)
    int req = DvdReadN("hdr.dat", 0, 0, 0, 0, 0x8000 | 0x4 | 0x1, __FILE__, __LINE__);
    DVD_READINFO info;
    memset(&info, 0, sizeof(info));
    CHECK(req >= 0 && Dvd.ReadCheck(req, &info) == 1);
    const unsigned char* a = (const unsigned char*) (unsigned long) info.start_addr[0][0];
    const unsigned char* b = (const unsigned char*) (unsigned long) info.start_addr[0][1];
    CHECK(info.read_size[0][0] == 0x40 && info.read_size[0][1] == 0x20 && info.mram_readsize == 0x60);
    CHECK(re4_in_mem1(a) && b == a + 0x40);
    bool data = re4_in_mem1(a);
    for (int i = 0; data && i < 0x40; i++) {
        data = a[i] == (unsigned char) (0xA0 + i);
    }
    for (int i = 0; data && i < 0x20; i++) {
        data = b[i] == (unsigned char) (0x10 + i);
    }
    CHECK(data);
    // the start without the frame pace (patch 0085, runtime/dvd.cpp): a read
    // at the start is in within the frame, the first title.dat ends the
    // start, after it one step a frame as in the original
    TaskSchedulerInit();
    gFastFrames = readFrames("hdr.dat");
    gTitleFrames = readFrames("ss/eng/title.dat");
    gPacedFrames = readFrames("hdr.dat");
    CHECK(gFastFrames == 1 && gTitleFrames == 1 && gPacedFrames >= 8 && gPacedFrames < 100);
    // a part table of zeros (a damaged file of the device; patch 0113): read again, then the read ends
    // with an error instead of walking past the table for ever
    int zeroReq = DvdReadN("zero.dat", 0, 0, 0, 0, 0x8000 | 0x4, __FILE__, __LINE__);
    int zeroResult = 0, zeroFrames = 0;
    for (int frame = 1; zeroReq >= 0 && frame <= 100 && zeroResult == 0; frame++) {
        Dvd.Watcher();
        TaskScheduler();
        iTaskScheduler();
        zeroResult = Dvd.ReadCheck(zeroReq, &info);
        zeroFrames = frame;
    }
    CHECK(zeroReq >= 0 && zeroResult < 0 && zeroFrames < 100);
    gQueueOk = ok;
    return 0;
}

}  // namespace

extern "C" const char* re4_core_disc_problem(void);  // runtime/dvd.cpp

static void testDvdQueue()
{
    bool ok = true;
    char tmpl[] = "/tmp/re4-dvdq-test-XXXXXX";
    const char* root = mkdtemp(tmpl);
    CHECK(root != 0);
    if (!root) {
        report("dvdq", false);
        return;
    }
    gQueueDir = root;
    // hdr.dat: 0x400-byte part table (entry 0 unused, two MRAM parts, end),
    // then the parts; every table field a big-endian word as on the disc.
    std::vector<unsigned char> file(0x460, 0);
    unsigned char* t = &file[0];
    putBe32(t + 0x20 + 0x00, 0);       // part 1: TRANS_MRAM
    putBe32(t + 0x20 + 0x04, 0x40);    // size
    putBe32(t + 0x20 + 0x0C, 0x400);   // offset in the file
    putBe32(t + 0x40 + 0x00, 0);       // part 2: TRANS_MRAM
    putBe32(t + 0x40 + 0x04, 0x20);
    putBe32(t + 0x40 + 0x0C, 0x440);
    putBe32(t + 0x60, 0xFFFFFFFF);     // TRANS_EOF
    for (int i = 0; i < 0x40; i++) {
        file[0x400 + i] = (unsigned char) (0xA0 + i);
    }
    for (int i = 0; i < 0x20; i++) {
        file[0x440 + i] = (unsigned char) (0x10 + i);
    }
    std::vector<FstEntry> fst = {{true, "ss", 0, 4}, {true, "eng", 1, 4},
                                 {false, "title.dat", 0x2000, (unsigned) file.size()},
                                 {false, "hdr.dat", 0x1000, (unsigned) file.size()},
                                 {false, "zero.dat", 0x3000, (unsigned) file.size()}};
    std::vector<unsigned char> f = buildFst(fst);
    unsigned char boot[0x40] = "G4BE08";
    CHECK(makeDirs(gQueueDir + "/disc0/sys") && makeDirs(gQueueDir + "/disc0/files"));
    CHECK(writeFile(gQueueDir + "/disc0/sys/fst.bin", f.data(), f.size()));
    CHECK(writeFile(gQueueDir + "/disc0/sys/boot.bin", boot, sizeof(boot)));
    CHECK(writeFile(gQueueDir + "/disc0/files/hdr.dat", file.data(), file.size()));
    std::vector<unsigned char> zeros(file.size(), 0);
    CHECK(writeFile(gQueueDir + "/disc0/files/zero.dat", zeros.data(), zeros.size()));
    CHECK(makeDirs(gQueueDir + "/disc0/files/ss/eng"));
    CHECK(writeFile(gQueueDir + "/disc0/files/ss/eng/title.dat", file.data(), file.size()));
    char saved[1024];
    snprintf(saved, sizeof(saved), "%s", re4_data_dir());
    re4_set_data_dir(root);
    re4_os_run(dvdQueueMain);
    re4_set_data_dir(saved);
    std::string cmd = "rm -rf '" + gQueueDir + "'";
    CHECK(system(cmd.c_str()) == 0);
    if (gFastFrames != 1 || gTitleFrames != 1 || gPacedFrames < 8) {
        re4_log("  reads at the start: %d and %d frames (title.dat), after it: %d", gFastFrames, gTitleFrames,
                gPacedFrames);
    }
    // the app learns which file it was and why (re4_core_disc_problem, the in-game message)
    const char* problem = re4_core_disc_problem();
    re4_log("  disc problem for the app: %s", problem);
    CHECK(strncmp(problem, "1\tzero.dat\t", 11) == 0 && strstr(problem, "zeros") != 0);
    report("dvdq", ok && gQueueOk);
}

// --- the sound driver's streams -------------------------------------------------

extern "C" int re4probe_stream_test(const char* name, int blocks, int mode, int* readyField, int* endField);

// The game's stream code (snd_str*.cpp, tests/stream_probe.cpp) plays two
// files of a synthetic disc to their end: one that fits the ARAM ring
// (2 blocks) and one that wraps it (11 blocks); then the long one is stopped
// while playing and while buffering. Before the interrupt
// rule of dvd.cpp/aram.cpp the first read left the stream busy for good and
// it never got ready (the radio call of r100 waited in SndStrPlayBlock).
static void testStream()
{
    bool ok = true;
    char tmpl[] = "/tmp/re4-stream-test-XXXXXX";
    const char* root = mkdtemp(tmpl);
    CHECK(root != 0);
    if (!root) {
        report("stream", false);
        return;
    }
    std::string base = root;
    const unsigned kShort = 2, kLong = 11;
    std::vector<unsigned char> data(kLong * 0x8000);
    for (unsigned i = 0; i < data.size(); i++) {
        data[i] = (unsigned char) (i * 7 + (i >> 15) * 13 + 3);
    }
    std::vector<FstEntry> fst = {{false, "short.str", 0x10000, kShort * 0x8000},
                                 {false, "long.str", 0x100000, kLong * 0x8000}};
    std::vector<unsigned char> f = buildFst(fst);
    unsigned char boot[0x40] = "G4BE08";
    CHECK(makeDirs(base + "/disc0/sys") && makeDirs(base + "/disc0/files"));
    CHECK(writeFile(base + "/disc0/sys/fst.bin", f.data(), f.size()));
    CHECK(writeFile(base + "/disc0/sys/boot.bin", boot, sizeof(boot)));
    CHECK(writeFile(base + "/disc0/files/short.str", data.data(), kShort * 0x8000));
    CHECK(writeFile(base + "/disc0/files/long.str", data.data(), data.size()));
    char saved[1024];
    snprintf(saved, sizeof(saved), "%s", re4_data_dir());
    re4_set_data_dir(root);
    struct {
        const char* file;
        unsigned blocks;
        int mode;
        const char* what;
    } runs[] = {{"short.str", kShort, 0, "short stream"},
                {"long.str", kLong, 0, "long stream"},
                {"long.str", kLong, 1, "stopped while playing"},
                {"long.str", kLong, 2, "stopped while buffering"},
                {"long.str", kLong, 3, "stopped and waited for like the radio screen"}};
    for (const auto& r : runs) {
        int ready = -1, end = -1;
        int failed = re4probe_stream_test(r.file, (int) r.blocks, r.mode, &ready, &end);
        re4_log("  %s: checks 0x%x, ready after %d fields, gone after %d", r.what, failed, ready, end);
        CHECK(failed == 0);
    }
    re4_set_data_dir(saved);
    std::string cmd = "rm -rf '" + base + "'";
    CHECK(system(cmd.c_str()) == 0);
    report("stream", ok);
}

// --- GX: the FIFO of the emulated graphics processor -------------------------------

extern "C" int re4probe_gx_test(void* fifo, void* list);
extern "C" int re4probe_gx_frame_test(void* fifo, void* mem);
extern "C" void re4probe_gx_produce(void* fifo, void* xfb, int frames, int init);
extern "C" unsigned long long re4probe_gx_fingerprint(void* fifo, void* mem, void* xfb, int frames);
extern "C" int re4probe_gx_texture_check_test(void* fifo, void* mem, void* xfb);
extern "C" int re4probe_gx_compact_test(void* fifo, void* mem, void* xfb, int frames);
extern "C" int re4_gx_threads(int n);
extern "C" unsigned long long re4_gx_content_hash(const void* bytes, size_t n, unsigned long long seed);
extern "C" unsigned re4probe_gx_bench(void* fifo, void* mem, void* xfb, int frames);

// The SDK's GX library and the game's inline vertex functions feed the port's
// GX FIFO (runtime/gx_fifo.cpp, tests/gx_probe.cpp). The FIFO and the display
// list live in MEM1 as on the GameCube (the GP addresses memory physically).
static void testGx()
{
    bool ok = true;
    void* fifo = (void*) (unsigned long) 0x82800000u;
    void* list = (void*) (unsigned long) 0x82810000u;
    int failed = re4probe_gx_test(fifo, list);
    if (failed) {
        re4_log("  gx checks failed: 0x%x", failed);
    }
    CHECK(failed == 0);
    // G2: the decoder turns a synthetic frame into the expected chunk
    failed = re4probe_gx_frame_test(fifo, (void*) (unsigned long) 0x82820000u);
    if (failed) {
        re4_log("  gx frame checks failed: 0x%x", failed);
    }
    CHECK(failed == 0);
    // the queue between the game thread and a renderer thread: 60 frames
    // arrive in order (the first starts over), none dropped; a renderer that
    // stops taking chunks does not hold the game up for long (the queue is
    // dropped after a second), and the next chunk it takes starts over
    {
        void* xfb = (void*) (unsigned long) 0x82830000u;
        std::atomic<bool> stop(false);
        std::atomic<int> received(0), outOfOrder(0), resets(0);
        re4gx_test_take();  // attach
        re4probe_gx_produce(fifo, xfb, 1, 1);  // the boundary where recording starts
        std::thread renderer([&] {
            unsigned last = 0;
            while (!stop.load() && received.load() < 60) {
                const Re4GxChunk* c = re4_core_gx_acquire();
                if (!c) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    continue;
                }
                if (last && c->sequence != last + 1) {
                    outOfOrder++;
                }
                if (c->flags & RE4_GX_CHUNK_RESET) {
                    resets++;
                }
                last = c->sequence;
                std::this_thread::sleep_for(std::chrono::milliseconds(2));  // a slow renderer
                re4_core_gx_release(c);
                received++;
            }
        });
        re4probe_gx_produce(fifo, xfb, 60, 0);
        renderer.join();
        CHECK(received.load() == 60 && outOfOrder.load() == 0 && resets.load() == 1);
        // nobody takes chunks now: the producer must not wait for ever
        auto t0 = std::chrono::steady_clock::now();
        re4probe_gx_produce(fifo, xfb, 12, 0);
        double waited = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        CHECK(waited < 3.0);
        const Re4GxChunk* first = 0;
        for (int i = 0; i < 4 && !first; i++) {  // attach again; the next chunk starts over
            first = re4gx_test_take();
            if (!first) {
                re4probe_gx_produce(fifo, xfb, 1, 0);
            }
        }
        CHECK(first && (first->flags & RE4_GX_CHUNK_RESET));
        if (first) {
            re4_core_gx_release(first);
        }
        re4_core_gx_detach();
        if (received.load() != 60 || outOfOrder.load() || resets.load() != 1 || waited >= 3.0) {
            re4_log("  gx queue: %d received, %d out of order, %d resets, %.2f s waited", received.load(),
                    outOfOrder.load(), resets.load(), waited);
        }
    }
    // the decoder's output for a randomised stream of every vertex format and
    // command (tests/gx_probe.cpp): the value of the decoder before its rewrite
    // for speed (16.10.2026, the same on i686 and armhf); a different value
    // means the chunks changed. 1.3.7: the content hash's new rounds gave the
    // textures other keys (until then 02524012c6419af2); the 24 chunks were
    // otherwise the same byte for byte, the 361 keys mapping one to one
    {
        void* mem = (void*) (unsigned long) 0x82900000u;
        void* xfb = (void*) (unsigned long) 0x82830000u;
        // the vertices on 3 more threads (the vertex jobs, gx_decode.cpp), or as RE4_GX_THREADS
        // says (0: on the core thread alone; whole_build.sh runs both): the same chunks byte for
        // byte. Once per process: the decoder keeps state from one run to the next (texture keys,
        // copy serials)
        const char* threads = getenv("RE4_GX_THREADS");
        const int workers = threads && *threads ? atoi(threads) : 3;
        re4_gx_threads(workers);
        auto t0 = std::chrono::steady_clock::now();
        unsigned long long hash = re4probe_gx_fingerprint((void*) (unsigned long) 0x82800000u, mem, xfb, 24);
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (hash != 0x326ff090ec03225bull || getenv("RE4_GX_FINGERPRINT_PARTS")) {
            re4_log("  gx fingerprint: %016llx (expected 326ff090ec03225b), %.0f ms, %d vertex threads", hash, ms,
                    workers);
        }
        CHECK(hash == 0x326ff090ec03225bull);
        re4_gx_threads(-1);
    }
    // RE4_GX_COMPACT (the OUYA branch): the compact vertex turned back gives the float vertex,
    // bit for bit
    CHECK(re4probe_gx_compact_test((void*) (unsigned long) 0x82800000u, (void*) (unsigned long) 0x82900000u,
                                   (void*) (unsigned long) 0x82830000u, 24) == 0);
    // RE4_GX_TEXTURE_CHECK=sampled (the OUYA branch): textures checked by samples from chunk to chunk
    CHECK(re4probe_gx_texture_check_test((void*) (unsigned long) 0x82800000u, (void*) (unsigned long) 0x82900000u,
                                         (void*) (unsigned long) 0x82830000u) == 0);
    // a marked chunk (re4_gx_mark: a hit on the player) starts over and carries the mark
    {
        void* fifo = (void*) (unsigned long) 0x82800000u;
        void* xfb = (void*) (unsigned long) 0x82830000u;
        re4gx_test_take();  // attach
        re4probe_gx_produce(fifo, xfb, 2, 1);
        while (const Re4GxChunk* c = re4gx_test_take()) {
            re4_core_gx_release(c);
        }
        re4_gx_mark();
        re4probe_gx_produce(fifo, xfb, 3, 0);
        unsigned flags[3] = {0, 0, 0};
        for (int i = 0; i < 3; i++) {
            if (const Re4GxChunk* c = re4gx_test_take()) {
                flags[i] = c->flags | 0x100;
                re4_core_gx_release(c);
            }
        }
        // the chunk recorded when marked, then one that starts over, then a usual one
        CHECK((flags[0] & 0x100) && (flags[0] & RE4_GX_CHUNK_MARK) && !(flags[0] & RE4_GX_CHUNK_RESET));
        CHECK((flags[1] & 0x100) && (flags[1] & RE4_GX_CHUNK_RESET) && !(flags[1] & RE4_GX_CHUNK_MARK));
        CHECK((flags[2] & 0x100) && !(flags[2] & (RE4_GX_CHUNK_MARK | RE4_GX_CHUNK_RESET)));
        if (!(flags[0] & RE4_GX_CHUNK_MARK) || !(flags[1] & RE4_GX_CHUNK_RESET)) {
            re4_log("  gx mark: chunk flags %x %x %x", flags[0], flags[1], flags[2]);
        }
        re4_core_gx_detach();
    }
    // a menu screen of the game (re4_gx_still, runtime/picture.cpp): the chunks closed while it is
    // open carry RE4_GX_CHUNK_STILL (the app's 60 FPS leaves out the pictures between them)
    {
        void* fifo = (void*) (unsigned long) 0x82800000u;
        void* xfb = (void*) (unsigned long) 0x82830000u;
        re4gx_test_take();  // attach
        re4probe_gx_produce(fifo, xfb, 2, 0);
        while (const Re4GxChunk* c = re4gx_test_take()) {
            re4_core_gx_release(c);
        }
        // one frame at a time, taking what is queued after each (4 slots: a renderer that takes
        // none for a second loses the queue)
        unsigned still = 0, chunks = 0, last = 0;
        for (int i = 0; i < 4; i++) {
            re4_gx_still(i < 2);
            re4probe_gx_produce(fifo, xfb, 1, 0);
            while (const Re4GxChunk* c = re4gx_test_take()) {
                chunks++;
                still += (c->flags & RE4_GX_CHUNK_STILL) ? 1 : 0;
                last = c->flags;
                re4_core_gx_release(c);
            }
        }
        re4_gx_still(0);
        CHECK(still == 2 && chunks >= 3 && !(last & RE4_GX_CHUNK_STILL));
        if (still != 2 || chunks < 3 || (last & RE4_GX_CHUNK_STILL)) {
            re4_log("  gx still: %u of %u chunks marked, the last 0x%x", still, chunks, last);
        }
        re4_core_gx_detach();
    }
    // chunks without draws (the OUYA branch, re4_gx_set_drawless): one in two with its draws, the other
    // marked, without draw records and vertices; with 0 all as before
    {
        void* fifo = (void*) (unsigned long) 0x82800000u;
        void* xfb = (void*) (unsigned long) 0x82830000u;
        re4gx_test_take();  // attach
        re4probe_gx_produce(fifo, xfb, 2, 0);
        while (const Re4GxChunk* c = re4gx_test_take()) {
            re4_core_gx_release(c);
        }
        re4_gx_set_drawless(2);
        unsigned drawless = 0, full = 0, bad = 0;
        for (int i = 0; i < 6; i++) {
            re4probe_gx_produce(fifo, xfb, 1, 0);
            while (const Re4GxChunk* c = re4gx_test_take()) {
                unsigned draws = 0;
                for (uint32_t k = 0; k < c->opWords; k += 1 + (c->ops[k] >> 8)) {
                    draws += (c->ops[k] & 0xFF) == RE4_GX_OP_DRAW;
                }
                if (c->flags & RE4_GX_CHUNK_DRAWLESS) {
                    drawless++;
                    bad += draws != 0 || c->vertexBytes != 0;
                } else {
                    full++;
                    bad += draws == 0;
                }
                re4_core_gx_release(c);
            }
        }
        re4_gx_set_drawless(0);
        CHECK(drawless == 3 && full == 3 && bad == 0);
        if (drawless != 3 || full != 3 || bad) {
            re4_log("  gx drawless: %u without draws, %u with, %u wrong", drawless, full, bad);
        }
        re4_core_gx_detach();
    }
    // the decoder's content hash (the keys of textures, palettes and display lists, 1.3.7): random bytes of
    // every length 0..200, each as it is and with each single bit changed, 161 001 inputs: every one a value
    // of its own. The rounds before 1.3.7 gave 751 values twice (a change undone by a second one 16 bytes later)
    {
        std::vector<unsigned long long> values;
        values.reserve(161001);
        unsigned state = 0x12345678u;
        unsigned char bytes[200];
        for (int len = 0; len <= 200; len++) {
            for (int i = 0; i < len; i++) {
                state ^= state << 13;
                state ^= state >> 17;
                state ^= state << 5;
                bytes[i] = (unsigned char) state;
            }
            values.push_back(re4_gx_content_hash(bytes, (size_t) len, 0));
            for (int bit = 0; bit < len * 8; bit++) {
                bytes[bit >> 3] ^= (unsigned char) (1u << (bit & 7));
                values.push_back(re4_gx_content_hash(bytes, (size_t) len, 0));
                bytes[bit >> 3] ^= (unsigned char) (1u << (bit & 7));
            }
        }
        const size_t inputs = values.size();
        std::sort(values.begin(), values.end());
        values.erase(std::unique(values.begin(), values.end()), values.end());
        const size_t twice = inputs - values.size();
        if (twice || inputs != 161001) {
            re4_log("  gx content hash: %u inputs, %u values taken twice", (unsigned) inputs, (unsigned) twice);
        }
        CHECK(twice == 0 && inputs == 161001);
    }
    // RE4_GX_BENCH=N: the decoder's time for N village-like frames (120 000 vertices each)
    if (const char* bench = getenv("RE4_GX_BENCH")) {
        unsigned us = re4probe_gx_bench((void*) (unsigned long) 0x82800000u, (void*) (unsigned long) 0x82900000u,
                                        (void*) (unsigned long) 0x82830000u, atoi(bench) > 0 ? atoi(bench) : 10);
        re4_log("  gx bench: %.2f ms per frame of 120000 vertices", us / 1000.0);
    }
    report("gx", ok);
}

// --- matrix math ----------------------------------------------------------------

typedef float TMtx[3][4];
struct TVec {
    float x, y, z;
};
extern "C" {
void PSMTXIdentity(TMtx m);
void PSMTXRotRad(TMtx m, char axis, float rad);
void PSMTXTrans(TMtx m, float x, float y, float z);
void PSMTXConcat(const TMtx a, const TMtx b, TMtx ab);
game_u32 PSMTXInverse(const TMtx src, TMtx inv);
void PSMTXMultVec(const TMtx m, const TVec* src, TVec* dst);
void PSMTXReorder(const TMtx src, float dest[4][3]);
void PSMTXROMultVecArray(const float m[4][3], const TVec* src, TVec* dst, game_u32 count);
void PSVECNormalize(const TVec* src, TVec* dst);
float PSVECDotProduct(const TVec* a, const TVec* b);
void PSVECCrossProduct(const TVec* a, const TVec* b, TVec* axb);
}

static bool near(float a, float b)
{
    return a - b < 1e-5f && b - a < 1e-5f;
}

// --- C versions of the Gekko asm (patches 0020-0024) -------------------------

float SQRTF(float x);
float SINF(float x);
float COSF(float x);
float LIMIT_ANGLE(float x);
void CalcSk1_x(void* dst, void* src, game_u32 n);
void CalcSk1_x2(void* dst, void* src, game_u32 n);
void setupGQR6(game_u32 v);
extern "C" {
float re4probe_fabsf(float x);
void re4probe_routine(unsigned char out[4]);
int re4probe_byte_views(void);
const char* re4probe_file(void);
unsigned re4probe_poly_attr(unsigned status);
int re4probe_camera_double_delete(void);
unsigned re4probe_cast_u8(float f);
int re4probe_cast_s16(float f);
int re4probe_debug_mode(int set);
void re4probe_stale_list(int set);
int re4probe_light05(void);
int re4probe_luis_damage(void);
int re4probe_route_far(void);
void re4probe_enemy_log(void);
int re4probe_em_at_flags(void);
void re4probe_death_log(void);
int re4probe_arc(void);
int re4probe_arc_table(void);
int re4probe_partner_damage(void);
int re4probe_case_free_place(void);
int re4probe_quick_weapon_parts(void);
int re4probe_stack_combine(void);
int re4probe_berserker(char* out, int size);
int re4probe_menu_touch(void);
const char* re4probe_menu_touch_tail(void);
int re4probe_letterbox(void);
int re4probe_picture_still(void);
int re4probe_knife_swipe(void);
int re4probe_qte_touch(void);
int re4probe_qte_level(void);
int re4probe_qte_auto(void);
int re4probe_cheat_extras(void);
int re4probe_potato(void);
int re4probe_handcannon(void);
int re4probe_gyro_boat(void);
int re4probe_aim_knife(void);
int re4probe_snd_bank(void);
int re4probe_frame_sections(void);
int re4probe_path_entry(void);
int re4_log_tail(char* out, int size);
void re4_view_fog_at(float f, int dense, int farMode, float farDensity, int type, float farRatio, float* start,
                     float* end, float* farPlane);
float re4_view_fog_reach(int type, float start, float end, float density);
}

static unsigned bitsOf(float f)
{
    unsigned u;
    memcpy(&u, &f, sizeof u);
    return u;
}

static float floatOf(unsigned u)
{
    float f;
    memcpy(&f, &u, sizeof f);
    return f;
}

// x, SINF(x), COSF(x), LIMIT_ANGLE(x) as f32 bits. Computed by an exact
// oracle (Python fractions: every ps_muls/fsubs/fadds rounded once to single,
// every ps_madd fused, as on Gekko), independent of the C code under test.
static const unsigned kTrig[][4] = {
    {0x00000000, 0x00000000, 0x3F80011F, 0x00000000},
    {0x3F000000, 0x3EF57765, 0x3F60B4FF, 0x3F000000},
    {0xBF000000, 0xBEF57747, 0x3F60A971, 0xBF000000},
    {0x3F800000, 0x3F576AC6, 0x3F0A772E, 0x3F800000},
    {0xBF800000, 0xBF576AAA, 0x3F0A5153, 0xBF800000},
    {0x3FC90FDB, 0x3F80011F, 0xB89D63A0, 0x3FC90FDB},
    {0xBFC90FDB, 0xBF800009, 0x00000000, 0xBFC90FDB},
    {0x40000000, 0x3F68D169, 0xBED510F2, 0x40000000},
    {0x40400000, 0x3E123DCD, 0xBF7D7049, 0x40400000},
    {0x40490FDB, 0xB89D63A0, 0xBF800009, 0xC0490FDB},
    {0xC0490FDB, 0xB89D63A0, 0xBF800009, 0xC0490FDB},
    {0x404CCCCD, 0xBD6F41D6, 0xBF7F904F, 0xC04552E9},
    {0xC04CCCCD, 0x3D77F588, 0xBF7F9058, 0x404552E9},
    {0x40800000, 0xBF41BE73, 0xBF275532, 0xC0121FB6},
    {0x40C90FDB, 0x00000000, 0x3F80011F, 0x00000000},
    {0x40F00000, 0x3F70212A, 0x3EB1F83E, 0x3F9BC094},
    {0xC0F00000, 0xBF7020CA, 0x3EB17A50, 0xBF9BC094},
    {0x41200000, 0xBF0B4548, 0xBF56CD6F, 0xC0243F6C},
    {0xC1440000, 0x3E9F4B29, 0x3F735275, 0x3EA1FB60},
    {0x42C80000, 0xBF01A1B9, 0x3F5CC0BA, 0xBF07EDF0},
    {0x3A83126F, 0x3A831278, 0x3F80011C, 0x3A83126F},
    {0xC0300000, 0xBEC36897, 0xBF6C9F1C, 0xC0300000},
    {0x3AA3D70A, 0x3AA3D714, 0x3F800119, 0x3AA3D70A},
    {0x41F80000, 0xBECEDE51, 0x3F6A2CCD, 0xBED4F4A0},
};

static bool testGekkoMath()
{
    bool ok = true;
    // fabsf (math_sub.h inline, compiled as game code): sign bit only
    CHECK(bitsOf(re4probe_fabsf(-2.5f)) == bitsOf(2.5f) && bitsOf(re4probe_fabsf(-0.0f)) == 0);
    CHECK(re4probe_fabsf(3.0f) == 3.0f);
    // SQRTF: 0 up to 0.00001, then the square root
    CHECK(SQRTF(0.0f) == 0.0f && SQRTF(0.00001f) == 0.0f && SQRTF(-4.0f) == 0.0f);
    CHECK(SQRTF(16.0f) == 4.0f && SQRTF(2.0f) == sqrtf(2.0f) && SQRTF(12345.678f) == sqrtf(12345.678f));
    int mismatches = 0;
    for (const auto& row : kTrig) {
        float x = floatOf(row[0]);
        unsigned s = bitsOf(SINF(x)), c = bitsOf(COSF(x)), l = bitsOf(LIMIT_ANGLE(x));
        if (s != row[1] || c != row[2] || l != row[3]) {
            if (mismatches++ < 4) {
                re4_log("  trig x=%08x: SINF %08x (want %08x) COSF %08x (want %08x) LIMIT_ANGLE %08x (want %08x)",
                        row[0], s, row[1], c, row[2], l, row[3]);
            }
        }
    }
    CHECK(mismatches == 0);
    // accuracy of the original series (about 0.0026 at most) and the range
    float worst = 0;
    for (int k = -2000; k <= 2000; k++) {
        float x = k * 0.00157f;
        float e1 = fabsf(SINF(x) - sinf(x)), e2 = fabsf(COSF(x) - cosf(x));
        worst = e1 > worst ? e1 : worst;
        worst = e2 > worst ? e2 : worst;
        float w = LIMIT_ANGLE(x * 7.0f);
        CHECK(w >= -3.1415927f && w < 3.1415927f);
    }
    CHECK(worst < 0.003f);
    // a NaN angle comes back (the GameCube loop would never end)
    float nan = floatOf(0x7FC00000);
    CHECK(LIMIT_ANGLE(nan) != LIMIT_ANGLE(nan));
    // quantised loads and stores (GQR2 u8, GQR5 s16)
    unsigned char u8v = 200;
    short s16v = -1234, out = 0;
    CHECK(re4_psq_l_u8(&u8v) == 200.0f && re4_psq_l_s16(&s16v) == -1234.0f);
    re4_psq_st_s16(-4.75f, &out);
    CHECK(out == -4);  // truncation towards zero
    re4_psq_st_s16(40000.0f, &out);
    CHECK(out == 32767);
    re4_psq_st_s16(-40000.0f, &out);
    CHECK(out == -32768);
    re4_psq_st_s16(nan, &out);
    CHECK(out == 0);
    // (1.3.6, patch 0283) the skinning's stores: to the nearest, halves away from zero, clamped first
    CHECK(re4_quantize_round(-4.75f, -32768.0f, 32767.0f) == -5 && re4_quantize_round(4.49f, -32768.0f, 32767.0f) == 4);
    CHECK(re4_quantize_round(6.5f, -128.0f, 127.0f) == 7 && re4_quantize_round(-8.5f, -128.0f, 127.0f) == -9);
    CHECK(re4_quantize_round(127.4f, -128.0f, 127.0f) == 127 && re4_quantize_round(-200.0f, -128.0f, 127.0f) == -128);
    CHECK(re4_quantize_round(nan, -128.0f, 127.0f) == 0);
    CHECK(re4_gqr_scale(0x32) == -14 && re4_gqr_scale(0x20) == -32 && re4_gqr_scale(5) == 5);
    return ok;
}

// CalcSk1_x / CalcSk1_x2 (trans.cpp, patch 0021): palette ROMtx in the locked
// cache, GQR6 scales, fused multiply-adds, clamp and truncate (since 1.3.6, patch 0283: round to the nearest).
static bool testSkinning()
{
    bool ok = true;
    float* lc = (float*) re4_locked_cache;
    // matrix 0: scale 1.5 and translation (10, -20, 0.5); matrix 1: swap x/y
    TMtx a = {{1.5f, 0, 0, 10}, {0, 1.5f, 0, -20}, {0, 0, 1.5f, 0.5f}};
    TMtx b = {{0, 1, 0, 0}, {1, 0, 0, 0}, {0, 0, 1, 0}};
    PSMTXReorder(a, (float(*)[3]) (lc + 0));
    PSMTXReorder(b, (float(*)[3]) (lc + 12));
    // positions: s16 x/y/z + index, shift 2 (GQR6 = shift << 24 | shift << 8 | 0x70007)
    short src[4 * 4] = {
        4, -8, 3, 0,             // (1, -2, 0.75) * 1.5 + t = (11.5, -23, 1.625) -> *4: 46, -92, 6.5 -> 7
        -3, 100, -7, 0,          // (-0.75, 25, -1.75) -> (8.875, 17.5, -2.125) -> 35.5, 70, -8.5 -> 36, 70, -9
                                 // (truncated as the GameCube until 1.3.6: 6; 35, -8)
        32000, -32000, 0, 0,     // (8000, -8000) * 1.5 + t -> 48040, -48080 -> clamp
        12, 34, 56, 1,           // matrix 1: (3, 8.5, 14) -> (8.5, 3, 14) -> 34, 12, 56
    };
    short dst[4 * 3 + 1];
    memset(dst, 0x55, sizeof dst);
    game_u32 shift = 2;
    setupGQR6((shift << 24) | (shift << 8) | 0x00070007);
    CalcSk1_x(dst, src, 4);
    const short want[12] = {46, -92, 7, 36, 70, -9, 32767, -32768, 2, 34, 12, 56};
    for (int i = 0; i < 12; i++) {
        if (dst[i] != want[i]) {
            re4_log("  CalcSk1_x[%d] = %d, want %d", i, dst[i], want[i]);
            ok = false;
        }
    }
    CHECK(dst[12] == 0x5555);  // nothing written past the last vertex
    // normals: s8 x/y/z + u8 index, GQR6 0x20062006 (load * 2^32, store * 2^-32:
    // the translation vanishes next to the scaled normal)
    signed char nsrc[2 * 4] = {64, -64, 10, 0, 100, 20, -128, 1};
    signed char ndst[2 * 3];
    setupGQR6(0x20062006);
    CalcSk1_x2(ndst, nsrc, 2);
    // matrix 0: 1.5 * (64, -64, 10) = (96, -96, 15); matrix 1: (20, 100, -128)
    CHECK(ndst[0] == 96 && ndst[1] == -96 && ndst[2] == 15);
    CHECK(ndst[3] == 20 && ndst[4] == 100 && ndst[5] == -128);
    // n == 0 writes nothing (the hardware loop would run 2^32 times)
    ndst[0] = 7;
    CalcSk1_x2(ndst, nsrc, 0);
    CHECK(ndst[0] == 7);
    return ok;
}

// What exists only inside game units (tests/game_probe.cpp).
static bool testGameProbe()
{
    bool ok = true;
    unsigned char r[4];
    re4probe_routine(r);
    CHECK(r[0] == 1 && r[1] == 0x2E && r[2] == 3 && r[3] == 4);  // EmRoutineSetW, patch 0023
    // collision attributes: fence 0x20 must not read as "up" 0x200000 (patch 0041)
    // a special camera deleted twice keeps a usable vtable pointer (patch 0046)
    CHECK(re4probe_camera_double_delete() == 0);
    CHECK(re4probe_poly_attr(0x00100020u) == 0x00100020u);
    CHECK(re4probe_poly_attr(0x00400000u) == 0x00400000u);
    // float to u8 / s16 clamps like the GameCube's quantised store
    CHECK(re4probe_cast_u8(300.0f) == 255 && re4probe_cast_u8(-4.3f) == 0 && re4probe_cast_u8(252.7f) == 252);
    CHECK(re4probe_cast_s16(70000.0f) == 32767 && re4probe_cast_s16(-70000.0f) == -32768 &&
          re4probe_cast_s16(-4.3f) == -4);
    int views = re4probe_byte_views();
    if (views != 0) {
        re4_log("  byte views failed: mask 0x%x", views);
    }
    CHECK(views == 0);
    // __FILE__ fits DVD_REQ_WORK::reqfile (0x30 bytes) whatever the build path
    const char* f = re4probe_file();
    CHECK(strlen(f) < 0x30 && strcmp(f, "port/whole/tests/game_probe.cpp") == 0);
    CHECK(strlen(__FILE__) < 0x30);
    return ok;
}

static void testMath()
{
    bool ok = true;
    TMtx rot, trans, m, inv, id;
    PSMTXRotRad(rot, 'y', 3.14159265f / 2);
    PSMTXTrans(trans, 10, 20, 30);
    PSMTXConcat(trans, rot, m);  // rotate, then translate
    TVec x = {1, 0, 0}, r;
    PSMTXMultVec(m, &x, &r);
    CHECK(near(r.x, 10) && near(r.y, 20) && near(r.z, 29));  // +x turns to -z about y
    CHECK(PSMTXInverse(m, inv) == 1);
    PSMTXConcat(m, inv, id);
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 4; j++) {
            CHECK(near(id[i][j], i == j ? 1.0f : 0.0f));
        }
    }
    float ro[4][3];
    PSMTXReorder(m, ro);
    TVec v[2] = {{1, 2, 3}, {-4, 5, 0.5f}}, a[2], b;
    PSMTXROMultVecArray(ro, v, a, 2);
    for (int i = 0; i < 2; i++) {
        PSMTXMultVec(m, &v[i], &b);
        CHECK(near(a[i].x, b.x) && near(a[i].y, b.y) && near(a[i].z, b.z));
    }
    TVec n, y = {0, 3, 4}, c;
    PSVECNormalize(&y, &n);
    CHECK(near(n.y, 0.6f) && near(n.z, 0.8f));
    TVec e1 = {1, 0, 0}, e2 = {0, 1, 0};
    PSVECCrossProduct(&e1, &e2, &c);
    CHECK(near(c.z, 1) && near(PSVECDotProduct(&e1, &e2), 0));
    ok = testGekkoMath() && ok;
    ok = testSkinning() && ok;
    ok = testGameProbe() && ok;
    report("math", ok);
}

// --- state trace and coverage log ------------------------------------------------

extern "C" int re4_state_trace_open(const char* path);
extern "C" void re4_state_trace_reconfigure(void);
struct TestPadStatus {  // dolphin/pad.h PADStatus
    unsigned short button;
    signed char stickX, stickY, substickX, substickY;
    unsigned char triggerL, triggerR, analogA, analogB;
    signed char err;
};
extern "C" game_u32 PADRead(TestPadStatus* status);
extern "C" int PADInit(void);
void* GetDataExt(void* arc, const char* tag, int no);

static void testTrace()
{
    bool ok = true;
    char path[] = "/tmp/re4-trace-test-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    if (fd >= 0) {
        close(fd);
    }
    CHECK(re4_state_trace_open(path) == 1);
    TestPadStatus pads[4];
    PADRead(pads);
    PADRead(pads);
    re4_state_trace_open(0);
    FILE* f = fopen(path, "r");
    char line[4096] = "";
    int lines = 0;
    while (f && fgets(line, sizeof(line), f)) {
        lines++;
        CHECK(strncmp(line, "{\"frame\":", 9) == 0 && strstr(line, "\"Rno0\":") && strstr(line, "\"room\":\"0x") &&
              strstr(line, "\"em\":[") && line[strlen(line) - 2] == '}');
    }
    if (f) {
        fclose(f);
    }
    CHECK(lines == 2);
    unlink(path);
    // after a soft reset (step 0 again) the trace leaves the managers alone, and in a room it
    // walks an alive list only through works of the manager's own array: two works, then a
    // next pointer into reused memory (PC check 18.10.2026, crash at the title's demo movie)
    f = fopen(path, "w");
    if (f) {
        fclose(f);
    }
    CHECK(re4_state_trace_open(path) == 1);
    PADRead(pads);
    re4probe_stale_list(1);
    PADRead(pads);
    re4probe_stale_list(0);
    re4_state_trace_open(0);
    f = fopen(path, "r");
    lines = 0;
    while (f && fgets(line, sizeof(line), f)) {
        lines++;
        const char* works = strstr(line, "\"n\":[");
        if (strstr(line, "\"Rno0\":0,")) {
            CHECK(works == 0 && !strstr(line, "\"plr\":") && !strstr(line, "\"evt\":") && !strstr(line, "\"pl\":") &&
                  strstr(line, "\"em\":[]"));
        } else {
            CHECK(strstr(line, "\"Rno0\":3,") && works && strncmp(works + 5, "2,", 2) == 0);
        }
    }
    if (f) {
        fclose(f);
    }
    CHECK(lines == 2);
    unlink(path);
    // the test script ends on request (run control: RE4_PAD_UNTIL_ROOM)
    setenv("RE4_PAD_SCRIPT", "A@0-100000/1", 1);
    PADInit();
    PADRead(pads);
    CHECK(pads[0].button == 0x0100 && pads[1].err == -1);
    re4_pad_script_stop();
    PADRead(pads);
    CHECK(pads[0].button == 0);
    unsetenv("RE4_PAD_SCRIPT");
    // then the room script, its frames counted from the stop; the main stick
    setenv("RE4_PAD_SCRIPT", "A@0-100000/1", 1);
    setenv("RE4_PAD_ROOM_SCRIPT", "START@2 STICKUP+B@0-10/1", 1);
    re4_pad_script_stop();  // nothing runs: no new script parsed yet
    PADInit();
    PADRead(pads);
    CHECK(pads[0].button == 0x0100 && pads[0].stickY == 0);
    re4_pad_script_stop();
    PADRead(pads);
    CHECK(pads[0].button == 0x0200 && pads[0].stickY == 100 && pads[0].stickX == 0);
    PADRead(pads);
    PADRead(pads);
    CHECK(pads[0].button == (0x1000 | 0x0200) && pads[0].stickY == 100);
    // once the player is free (state_trace.cpp), the free script replaces the
    // rest of the room script, its frames counted from then
    setenv("RE4_PAD_FREE_SCRIPT", "STICKLEFT@1-3/1", 1);
    re4_pad_script_free();
    PADRead(pads);
    CHECK(pads[0].button == 0 && pads[0].stickX == 0 && pads[0].stickY == 0);
    PADRead(pads);
    CHECK(pads[0].button == 0 && pads[0].stickX == -100 && pads[0].stickY == 0);
    unsetenv("RE4_PAD_FREE_SCRIPT");
    unsetenv("RE4_PAD_SCRIPT");
    unsetenv("RE4_PAD_ROOM_SCRIPT");
    re4_pad_script_stop();
    PADRead(pads);
    PADRead(pads);
    PADRead(pads);
    CHECK(pads[0].button == 0 && pads[0].stickY == 0 && pads[0].stickX == 0);
    // RE4_DEBUG_HUD=0 clears the debug page, except while the debug start menu
    // is open (patch 0043): its lines are debug text; its PAGE line may change it
    int savedPage = re4probe_debug_mode(-1);
    setenv("RE4_DEBUG_HUD", "0", 1);
    re4_state_trace_reconfigure();
    re4probe_debug_mode(3);
    PADRead(pads);
    CHECK(re4probe_debug_mode(-1) == 0 && !re4_title_room_menu_open());
    CHECK(re4_title_room_menu(1) == 1 && re4_title_room_menu_open() == 1);
    PADRead(pads);
    CHECK(re4probe_debug_mode(-1) == 1);
    re4probe_debug_mode(5);
    PADRead(pads);
    CHECK(re4probe_debug_mode(-1) == 5);
    CHECK(re4_title_room_menu(0) == 0);
    PADRead(pads);
    CHECK(re4probe_debug_mode(-1) == 0 && !re4_title_room_menu_open());
    unsetenv("RE4_DEBUG_HUD");
    re4_state_trace_open(0);  // the trace off again
    re4_state_trace_reconfigure();
    re4probe_debug_mode(savedPage);
    // GetDataExt on a host-order archive: one entry "CNS", one "SMD"
    unsigned arc[8] = {2, 0, 0, 0, 0x18, 0x1C, 0, 0};
    memcpy(&arc[6], "CNS\0SMD\0", 8);
    CHECK(GetDataExt(arc, "SMD", 0) == (char*) arc + 0x1C && GetDataExt(arc, "LIT", 0) == 0);
    report("trace", ok);
}

// The retrace clock locked to the display (vi.cpp, M9): the arithmetic, then
// a vsync thread at 60.0 Hz whose grid lies 8 ms after the retraces: the
// retraces must move to just after its vsyncs.
long long gVsyncT0;
std::atomic<bool> gVsyncRun;
const long long kP60 = 1000000000LL / 60;

static long long monoNs()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long) ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static long long gRetraceAt[90];

int vsyncTestMain()
{
    VIInit();
    VIWaitForRetrace();
    long long r0 = monoNs();
    gVsyncT0 = r0 + 8000000;
    gVsyncRun = true;
    std::thread vsync([] {
        for (int k = 0; gVsyncRun; k++) {
            long long at = gVsyncT0 + k * kP60;
            struct timespec ts = {(time_t) (at / 1000000000LL), (long) (at % 1000000000LL)};
            clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, 0);
            re4_vi_vsync(at);  // the frame time, as the Choreographer reports it
        }
    });
    for (int i = 0; i < 90; i++) {
        VIWaitForRetrace();
        gRetraceAt[i] = monoNs();
    }
    gVsyncRun = false;
    vsync.join();
    return 0;
}

static void testVsync()
{
    bool ok = true;
    const long long ntsc = 1000000000LL * 1001 / 60000, now = 5000000000LL;
    CHECK(re4_vi_locked_field(now, now - 1000000, kP60) == kP60);           // 60 Hz
    CHECK(re4_vi_locked_field(now, now - 1000000, ntsc) == ntsc);           // 59.94 Hz
    CHECK(re4_vi_locked_field(now, now - 1000000, kP60 / 2) == kP60 / 2 * 2);  // 120 Hz: two vsyncs
    // 90 Hz: two fields three vsyncs, a field of one and a half (0.99.9); the measured 89.4 Hz too
    CHECK(re4_vi_locked_field(now, now - 1000000, 1000000000LL / 90) == 1000000000LL / 90 * 3 / 2);
    CHECK(re4_vi_locked_field(now, now - 1000000, 11185682) == 11185682LL * 3 / 2);
    CHECK(re4_vi_locked_field(now, now - 1000000, 1000000000LL * 10 / 605) == 1000000000LL * 10 / 605);  // 60.5 Hz
    CHECK(re4_vi_locked_field(now, now - 1000000, 1000000000LL * 10 / 610) == 0);  // 61 Hz: 1.8 % off
    CHECK(re4_vi_locked_field(now, now - 1000000, 1000000000LL / 144) == 0);  // 144 Hz: own clock
    CHECK(re4_vi_locked_field(now, now - 1000000, 1000000000LL / 75) == 0);   // 75 Hz
    CHECK(re4_vi_locked_field(now, now - 1000000, 1000000000LL / 50) == 0);   // 50 Hz
    CHECK(re4_vi_locked_field(now, now - 300000000, kP60) == 0);              // stale
    CHECK(re4_vi_locked_field(now, 0, kP60) == 0);
    // the phase walks to 1 ms after the vsync, in small steps
    long long next = 9000000;
    for (int i = 0; i < 120; i++) {
        long long moved = re4_vi_lock_phase(next, kP60, 0, kP60);
        CHECK(moved - next <= kP60 / 50 && next - moved <= kP60 / 50);
        next = moved + kP60;
    }
    long long phase = next % kP60;
    CHECK(phase > 900000 && phase < 1100000);
    if (!ok) {
        re4_log("  vsync: phase %lld ns after 120 fields", phase);
    }
    // 90 Hz: the retraces walk onto the grid of half a vsync, 1 ms after it, every second one 1 ms after a vsync
    {
        const long long p90 = 1000000000LL / 90, f90 = p90 * 3 / 2;
        long long r = 4000000;
        int onVsync = 0;
        for (int i = 0; i < 240; i++) {
            long long moved = re4_vi_lock_phase(r, f90, 0, p90);
            CHECK(moved - r <= f90 / 50 && r - moved <= f90 / 50);
            if (i >= 200 && moved % p90 > 800000 && moved % p90 < 1200000) {
                onVsync++;
            }
            r = moved + f90;
        }
        long long half = (r - f90) % (p90 / 2);
        CHECK(half > 800000 && half < 1200000);
        CHECK(onVsync >= 19 && onVsync <= 21);
        if (!ok) {
            re4_log("  vsync 90 Hz: phase %lld ns on the half grid, %d of 40 just after a vsync", half, onVsync);
        }
    }
    // the real clock
    re4_os_run(vsyncTestMain);
    int near = 0;
    long long sum = 0;
    for (int i = 60; i < 90; i++) {
        long long ph = ((gRetraceAt[i] - gVsyncT0) % kP60 + kP60) % kP60;
        sum += ph;
        near += ph < 3500000;
    }
    CHECK(near >= 24);
    if (near < 24) {
        re4_log("  vsync: %d of 30 retraces within 3.5 ms after a vsync (mean phase %.1f ms)", near,
                sum / 30 / 1e6);
    }
    report("vsync", ok);
}

// Write watchpoints (runtime/watch.cpp, diagnosis on 64 bit): three writes to a watched word,
// one to its neighbour; where the kernel refuses breakpoints the test says so and passes.
extern "C" void re4_watch_write(const void* address, const char* label, const char* quiet);
extern "C" int re4_watch_hits(void);
static volatile unsigned gWatched[2];

__attribute__((noinline)) static void watchStore(int i, unsigned v)
{
    gWatched[i] = v;
}

static void testWatch()
{
    bool ok = true;
    re4_watch_write((const void*) &gWatched[1], "the runtime test's word", "");
    if (re4_watch_hits() < 0) {
        re4_log("  watch: no hardware breakpoints here (the kernel refused)");
        report("watch", ok);
        return;
    }
    const int before = re4_watch_hits();
    watchStore(1, 5);
    watchStore(1, 7);
    watchStore(0, 1);
    watchStore(1, 9);
    const int hits = re4_watch_hits() - before;
    CHECK(hits == 3);
    if (hits != 3) {
        re4_log("  watch: %d hits for 3 writes", hits);
    }
    report("watch", ok);
}

// Light type 5 over a room light record's work bytes in GameCube form (game_probe.cpp): plays the
// path the record names (needs MEM1, mapped since the tasks test)
static void testLight()
{
    bool ok = true;
    int r = re4probe_light05();
    CHECK(r == 100);
    if (r != 100) {
        re4_log("  light05: DispCol.r %d (path 1: 100, path 0: 200, -1: no path data)", r);
    }
    report("light", ok);
}

// An enemy grabs Luis (pl_sub SetSubDamage, patch 0087, game_probe.cpp): his routine 4 function
// and F_KARAMI land on his own members (on LP64 the original's cSubChar view missed them)
static void testPartner()
{
    bool ok = true;
    int r = re4probe_luis_damage();
    CHECK(r == 0);
    if (r != 0) {
        re4_log("  partner: faults 0x%x (1 m_pFunc, 2 F_KARAMI, 4 routine, 8 catcher, 0x10 analysis)", r);
    }
    report("partner", ok);
}

// A Ganado looks for its way from or to a position far outside the room (route_ck getNearPoint,
// patch 0088, game_probe.cpp): no route point instead of a read through stack garbage
static void testRoute()
{
    bool ok = true;
    int r = re4probe_route_far();
    CHECK(r == 0);
    if (r != 0) {
        re4_log("  route: faults 0x%x (1 near point, 2 far mode 1, 4 far mode 0)", r);
    }
    report("route", ok);
}

// Patch 0115 (game_probe.cpp re4probe_em_at_flags): a Ganado in the air is pushed out of a door,
// and every body keeps its whole collision flag (the 0.91.0 test: Leon walked through doors)
static void testEmAtFlags()
{
    int r = re4probe_em_at_flags();
    if (r != 0) {
        re4_log("  em at flags: faults 0x%x (1/4/32 not pushed, 2/8/16 flag changed)", r);
    }
    report("em at flags", r == 0);
}

// The error log's enemy and menu lines (state_trace.cpp, game_probe.cpp re4probe_enemy_log): a
// Ganado appears, is hit on the head, changes its routine, loses its head, is hidden, jumps, holds
// back and follows again (tester report 22.10.2026) and goes, a weapon work flies as dynamite and explodes (no hit lines for it); the C stick moves a
// sub screen's cursor
static void testEnemyLog()
{
    bool ok = true;
    re4probe_enemy_log();
    static char tail[24 * 130];
    re4_log_tail(tail, sizeof tail);
    const char* want[] = {
        "em: + s1 0x1a/3 list 5 set 0x24 f 0x00020000 hp 300 at (100 0 200) in r209",
        "em: hit s1 0x1a/3 hp 300 -> 100 part 5 wep 0x10 r 2/4/0/0 flg 0x00004000",
        "em: s1 r 2/9/0/0",
        "em: + s0 0x42/0 list 0 set 0x00 f 0x00000000 hp 0 at (0 0 0) in r209",
        "em: s0 dynamite thrown by s1 at (120 1500 210)",
        "em: s1 head lost",
        "em: s0 dynamite exploded at (900 0 210)",
        "em: s1 hidden",
        "em: s1 jumps (100 0 200) -> (5000 0 200)",
        "em: s1 at the dynamite post (list 5)",
        "em: s1 lights a dynamite stick (1 so far)",
        "em: s1 stays back (Stay): 6.0 m from Leon, 7.5 m on the route, 0 Ganados nearer",
        "em: s1 follows again after 4.0 s (r 1/16)",
        "em: - s1 0x1a/3 hp 100 r 1/16/0/0 at (5000 0 200) after 130 frames",
        "pad: menu frame 1008 rep 0x00100000 stick (0 0) c (12 0)",
    };
    for (const char* w : want) {
        if (!strstr(tail, w)) {
            ok = false;
            re4_log("  enemylog: missing \"%s\"", w);
        }
    }
    if (strstr(tail, "em: hit s0")) {
        ok = false;
        re4_log("  enemylog: a hit line for the dynamite");
    }
    report("enemylog", ok);
}

// Leon's side of a death in the error log (state_trace.cpp playerLog, game_probe.cpp
// re4probe_death_log): the room starts running, the death demo with the scene areas hit,
// Leon's position not a number, the continue; an enemy at NaN (tester report 22.10.2026, r21d)
static void testDeathLog()
{
    bool ok = true;
    re4probe_death_log();
    static char tail[24 * 160];
    re4_log_tail(tail, sizeof tail);
    const char* want[] = {
        "room: r21d runs (frame 2001), Leon at (100 0 200) facing 0.50, life 1200/1200, weapon 0x02",
        "die: r21d after 2 frames, life 1200, Leon at (100 0 200); scene areas hit: 0x05 0x13",
        "die: area 0x05 id 0 on 1 trg 1: floor 0 height 2000, (0 0) (1000 0) (1000 1000) (0 1000), for 1",
        "pl: Leon's position is not a number in r21d (frame 2004, 3 frames after the room started)",
        "room: r21d runs (frame 2006), Leon at (100 0 200) facing 0.50, life 1200/1200, weapon 0x02, game_mode 0, game_country 0, continue after a death",
        "em: + s1 0x2d/0 list 0 set 0x00 f 0x00000000 hp 100 at (0 0 0) in r21d",
        "em: s1 position is not a number, last at (0 0 0)",
    };
    // (the tail keeps 119 characters of a line, log.cpp kTailWidth: the room line with game_mode and
    // game_country is longer, its end is compared no further)
    for (const char* w : want) {
        const std::string kept(w, std::min<size_t>(strlen(w), 119));
        if (!strstr(tail, kept.c_str())) {
            ok = false;
            re4_log("  deathlog: missing \"%s\"", w);
        }
    }
    report("deathlog", ok);
}

// The insects' wall step with the port's vector functions stays a number (re4_acosf, game_probe.cpp
// re4probe_arc: the bits name what failed)
static void testArc()
{
    int bad = re4probe_arc();
    if (bad) {
        re4_log("  arc: failed checks 0x%x", bad);
    }
    report("arc", bad == 0);
}

// An archive index past the table reads its word as the GameCube does (patch 0134, game_probe.cpp
// re4probe_arc_table: the bits name what failed), and the log names it
static void testArcTable()
{
    bool ok = true;
    int bad = re4probe_arc_table();
    if (bad) {
        re4_log("  arctable: failed checks 0x%x", bad);
        ok = false;
    }
    static char tail[24 * 160];
    re4_log_tail(tail, sizeof tail);
    if (!strstr(tail, "(2 entries) read at index 0x6, past its table: word 0x46435600 as on the GameCube")) {
        re4_log("  arctable: the log line is missing");
        ok = false;
    }
    report("arctable", ok);
}

// The subtitle table of a movie header (patch 0136, runtime/movie_status.cpp): a pack, then the
// private stream 0xBF with the tags as the European opening.sfd has them; one entry on channel 3,
// none on channel 2 (English), none in a header without the table
extern "C" int re4_movie_subtitles(const void* head, int size, int channel);

static int putTag(unsigned char* b, int at, const char* name, const char* value, int len)
{
    memset(b + at, 0, 8);
    memcpy(b + at, name, strlen(name));
    snprintf((char*) b + at + 8, 8, "%07x", len);
    if (value) {
        memcpy(b + at + 16, value, len);
    }
    return at + 16 + (value ? len : 0);
}

static void testMovieSubtitles()
{
    static unsigned char head[0x400];
    unsigned char t[0x200];
    memset(head, 0, sizeof head);
    memset(t, 0, sizeof t);
    // tags from the inside out: TIMEDAT, CHDAT, USRINFS, CRITAGS
    unsigned char td[0x60];
    int n = putTag(td, 0, "INTIME", "1000\0", 5);
    n = putTag(td, n, "DURTIME", "500\0", 4);
    n = putTag(td, n, "CONTENT", "7\0", 2);
    unsigned char ch[0x100];
    int c = putTag(ch, 0, "CHNO", "3\0", 2);
    c = putTag(ch, c, "TUNIT", "29970\0", 6);
    c = putTag(ch, c, "TIMEDAT", 0, n);
    memcpy(ch + c, td, n);
    c += n;
    unsigned char ui[0x180];
    int u = putTag(ui, 0, "TYPE", "SUBTITLE\0", 9);
    u = putTag(ui, u, "CHDAT", 0, c);
    memcpy(ui + u, ch, c);
    u += c;
    int k = putTag(t, 0, "CRITAGS", 0, u + 16);
    k = putTag(t, k, "USRINFS", 0, u);
    memcpy(t + k, ui, u);
    k += u;
    k = putTag(t, k, "CRITAGE", "", 0);
    // MPEG-1 pack (12 bytes), then the PES packet of stream 0xBF
    const unsigned char pack[12] = {0, 0, 1, 0xBA, 0x21, 0, 1, 0, 1, 0x80, 0, 1};
    memcpy(head, pack, 12);
    head[12] = 0;
    head[13] = 0;
    head[14] = 1;
    head[15] = 0xBF;
    head[16] = (unsigned char) (k >> 8);
    head[17] = (unsigned char) k;
    memcpy(head + 18, t, k);
    bool ok = re4_movie_subtitles(head, sizeof head, 3) == 1 && re4_movie_subtitles(head, sizeof head, 2) == 0;
    head[15] = 0xBE;  // the same bytes as padding: no table
    ok = ok && re4_movie_subtitles(head, sizeof head, 3) == 0;
    report("moviesubtitles", ok);
}

// Berserker (patch 0255, game_probe.cpp): the hits until death on Professional and Berserker through the game's own
// LifeDownSet2
static void testBerserker()
{
    char line[512] = "";
    const int bad = re4probe_berserker(line, sizeof line);
    re4_log("runtime-test berserker hits: %s (failed bits 0x%x)", line, bad);
    report("berserker", bad == 0);
}

// Ashley's damage handler on the bulldozer gets Ashley (patch 0098, game_probe.cpp)
static void testPartnerDamage()
{
    report("partnerdmg", re4probe_partner_damage() == 0);
}

// Quick weapon switch (1.2.1; game_probe.cpp re4probe_quick_weapon_parts): the weapon it arms keeps its stock or scope
static void testQuickWeaponParts()
{
    const int bad = re4probe_quick_weapon_parts();
    if (bad) {
        re4_log("  quickparts: failed checks 0x%x", bad);
    }
    report("quickparts", bad == 0);
}

// Items without a place in the case get the first free one (patch 0100, game_probe.cpp): the moves
// in the log, the places in the items
static void testCaseFreePlace()
{
    bool ok = true;
    int bad = re4probe_case_free_place();
    if (bad) {
        re4_log("  casefree: failed checks 0x%x", bad);
        ok = false;
    }
    static char tail[24 * 160];
    re4_log_tail(tail, sizeof tail);
    const char* want[] = {
        "case: item 0x2a had no place at (2 1) turn 0 in the case; moved to (11 1) turn 0 in the case",
        "case: item 0x04 had no place at (40 2) turn 0 in the case; moved to (17 0) turn 0 in the case",
    };
    for (const char* w : want) {
        if (!strstr(tail, w)) {
            ok = false;
            re4_log("  casefree: missing \"%s\"", w);
        }
    }
    report("casefree", ok);
}

// The cheat "Stack items" in the case (1.1.3, patch 0257; game_probe.cpp re4probe_stack_combine): herbs mixed from
// stacks (the mix into a free place, a full case: not mixed), a single herb as the game, stacks above the limit;
// 1.1.5 (patch 0260): two slots of one mix stack, green + green still mixes, the Combine offer
static void testStackCombine()
{
    int bad = re4probe_stack_combine();
    if (bad) {
        re4_log("  stack combine: failed checks 0x%x", bad);
    }
    report("stack-combine", bad == 0);
}

// Taps in the attache case (runtime/menu_touch.cpp, patch 0106; game_probe.cpp
// re4probe_menu_touch): cursor, A on the piece under it, the command menu, its question
static void testMenuTouch()
{
    bool ok = true;
    int bad = re4probe_menu_touch();
    if (bad) {
        re4_log("  menutouch: failed checks 0x%x", bad);
        ok = false;
    }
    // (the drag tests at its end log too: their own checks; the lines of the taps are the ones before them)
    const char* tail = re4probe_menu_touch_tail();
    const char* want[] = {
        "touch: case: cursor to (", ") in the case, item 0x05",
        "touch: case: A on item 0x05 at (",
        "touch: case: cursor to (0 5) in the case, item 0x00",
        "touch: command 1 of 3: A",
        "touch: command menu closed (a tap beside it)",
        "touch: question option 0: A",
        "touch: tab 2 (swipe to the next)",
        "touch: tab 1 (swipe to the one before)",
        "touch: tab 3 (swipe to the next)",
        "touch: tab 0 (swipe to the one before)",
        "touch: swipe to the one before: no tab there",
        "touch: swipe kept until the screen shows",
    };
    for (const char* w : want) {
        if (!strstr(tail, w)) {
            ok = false;
            re4_log("  menutouch: missing \"%s\"", w);
        }
    }
    report("menutouch", ok);
}

// The picture format "4:3 without bars" (patch 0105): when the letterbox stays away; and the menu
// screens without in-between pictures (runtime/picture.cpp re4_picture_still)
static void testLetterbox()
{
    const int bad = re4probe_letterbox() | re4probe_picture_still() << 8;
    if (bad) {
        re4_log("  letterbox: failed checks 0x%x", bad);
    }
    // the changes in the error log (runtime/picture.cpp)
    static char tail[24 * 160];
    re4_log_tail(tail, sizeof tail);
    const bool logged = strstr(tail, "picture: the game draws without its letterbox (r") &&
                        strstr(tail, "picture: the game draws with its letterbox (r");
    if (!logged) {
        re4_log("  letterbox: the changes are not in the log");
    }
    report("letterbox", bad == 0 && logged);
}

// The sound driver's request bank (patch 0107; game_probe.cpp re4probe_snd_bank): 256 slots, the
// count before an audio frame (state_trace.cpp)
static void testSndBank()
{
    const int bad = re4probe_snd_bank();
    if (bad) {
        re4_log("  sndbank: failed checks 0x%x", bad);
    }
    report("sndbank", bad == 0);
}

// The sections of a frame (patch 0108; state_trace.cpp, game_probe.cpp re4probe_frame_sections):
// one line after 600 frames in a room, with the averages
static void testFrameSections()
{
    re4probe_frame_sections();
    static char tail[16 * 160];
    re4_log_tail(tail, sizeof tail);
    // (the tail keeps 120 characters of a line)
    // (since 0.99.8 with the render time in the drawing, and play's own marks: r106)
    const bool ok = strstr(tail, "frame: 600 frames in r105: logic 2.0 ms, drawing 6.0 ms (render 1.0, models 5.0), "
                                 "rest 3.0 ms, frame end 1.0 ms") != 0 &&
                    strstr(tail, "frame: 600 frames in r106: logic 2.0 ms, drawing 6.0 ms (render 1.0, models 5.0), "
                                 "rest 3.0 ms, frame end 1.0 ms") != 0;
    if (!ok) {
        re4_log("  sections: the line is not in the log");
    }
    report("sections", ok);
}

// The jet ski's rail of r333 (PTH, formats_eff.cpp convertPathEntry; game_probe.cpp
// re4probe_path_entry): converted, the game's path functions read its length and points right
static void testPathEntry()
{
    const int bad = re4probe_path_entry();
    if (bad) {
        re4_log("  path entry: faults 0x%x", bad);
    }
    report("pathentry", bad == 0);
}

// The knife by a swipe (runtime/knife_swipe.cpp; game_probe.cpp re4probe_knife_swipe): L until the
// knife is out, L and A until it slashes, the swipe's tilt on the aim, a second swipe, the stops
static void testKnifeSwipe()
{
    bool ok = true;
    const int bad = re4probe_knife_swipe();
    if (bad) {
        re4_log("  knifeswipe: failed checks 0x%x", bad);
        ok = false;
    }
    static char tail[48 * 160];
    re4_log_tail(tail, sizeof tail);
    const char* want[] = {
        "knife: swipe ignored (a sub screen is open)",
        "knife: slash 1 by a swipe (tilt -1.00)",
        "knife: slash 2 by a swipe (tilt +0.20)",
        "knife: swipe slash stopped (the player left the knife)",
        "knife: swipe ignored (the player is busy)",
        "knife: swipe ignored (this character has no knife on L)",
        "knife: swipe slash stopped (the knife did not come out)",
    };
    for (const char* w : want) {
        if (!strstr(tail, w)) {
            ok = false;
            re4_log("  knifeswipe: missing \"%s\"", w);
        }
    }
    report("knifeswipe", ok);
}

// "Gentler QTEs" (0.99.15; game_probe.cpp re4probe_qte_level): Professional's rank for the quick-time events at most
// Normal's start with the switch on, the game's own otherwise and in the other difficulties; the switch's log line
static void testQteLevel()
{
    const int bad = re4probe_qte_level();
    static char tail[48 * 160];
    re4_log_tail(tail, sizeof tail);
    const bool logged = strstr(tail, "qte: gentler quick-time events on (Professional's as Normal's)") != nullptr &&
                        strstr(tail, "qte: a quick-time event of Professional reads rank 10 as 5 (gentler QTEs)") != nullptr;
    if (bad || !logged) {
        re4_log("  qtelevel: failed checks 0x%x%s", bad, logged ? "" : ", no log line");
    }
    report("qtelevel", bad == 0 && logged);
}

// The menu's view distance (runtime/view_distance.cpp, patch 0223; 0.99.18): Normal leaves the game's fog and far plane
// as they are; the shorter levels scale the fog (the end not below 6 m) and end the GPU's fog dense at the far plane;
// Far leaves the fog and moves the far plane out to where it is 95 % dense, never past the fog's end nor nearer than
// the game's own; rooms without fog stay. The village's fog (type 2, -7.1 .. 175 m, far_play_ratio 0.6) and others.
static void testViewFog()
{
    int bad = 0;
    auto near = [](float a, float b) { return fabsf(a - b) <= 1.0f + fabsf(b) * 1e-5f; };
    auto run = [](float f, int dense, int type, float ratio, float s, float e, float out[3]) {
        out[0] = s;
        out[1] = e;
        out[2] = e * (1.0f - ratio) + 1.0f;
        re4_view_fog_at(f, dense, 0, 0.95f, type, ratio, &out[0], &out[1], &out[2]);
    };
    float o[3];
    // Normal: the game's values, bit for bit
    run(1.0f, 1, 2, 0.6f, -7075.0f, 175030.0f, o);
    if (o[0] != -7075.0f || o[1] != 175030.0f || o[2] != 175030.0f * (1.0f - 0.6f) + 1.0f) bad |= 1 << 0;
    // no fog: any level leaves it
    run(0.35f, 1, 0, 0.0f, 0.0f, 0.0f, o);
    if (o[0] != 0.0f || o[1] != 0.0f) bad |= 1 << 1;
    run(1.5f, 1, 0, 0.6f, 100.0f, 1000.0f, o);
    if (o[0] != 100.0f || o[1] != 1000.0f || o[2] != 1000.0f * (1.0f - 0.6f) + 1.0f) bad |= 1 << 2;
    // Short: the room's end halved, the far plane from it, the GPU's fog ends there
    run(0.5f, 1, 2, 0.6f, -7075.0f, 175030.0f, o);
    if (!near(o[2], 87515.0f * 0.4f + 1.0f) || !near(o[1], o[2]) || !near(o[0], -7075.0f * 0.5f * (o[1] / 87515.0f)))
        bad |= 1 << 3;
    // ... without the dense fog (measurements): the scaled room fog itself
    run(0.5f, 0, 2, 0.6f, -7075.0f, 175030.0f, o);
    if (!near(o[1], 87515.0f) || !near(o[2], 87515.0f * 0.4f + 1.0f)) bad |= 1 << 4;
    // Very short: an event's short fog (6 m, far plane at 2.4 m) keeps 6 m, its far plane stays
    run(0.35f, 1, 5, 0.6f, -50.0f, 6000.0f, o);
    if (!near(o[1], 6000.0f) || !near(o[2], 2401.0f)) bad |= 1 << 5;
    // ... a 20 m fog (7 m at 35 %): dense at 6 m, not at its far plane of 2.8 m
    run(0.35f, 1, 5, 0.6f, 0.0f, 20000.0f, o);
    if (!near(o[1], 6000.0f) || !near(o[2], 7000.0f * 0.4f + 1.0f)) bad |= 1 << 6;
    // Far (since 1.0.0, 160 %): the fog's end times 1.6, its start the room's, the far plane where that linear fog
    // is 95 % dense (the village)
    run(1.6f, 1, 2, 0.6f, -7075.0f, 175030.0f, o);
    if (o[0] != -7075.0f || !near(o[1], 175030.0f * 1.6f) ||
        !near(o[2], -7075.0f + 0.95f * (175030.0f * 1.6f + 7075.0f) + 1.0f)) bad |= 1 << 7;
    // ... an exp2 fog (type 5, the forest): 95 % at sqrt(log2(20) / 8) of the way
    run(1.6f, 1, 5, 0.6f, -1100.0f, 106900.0f, o);
    if (!near(o[2], -1100.0f + sqrtf(log2f(20.0f) / 8.0f) * (106900.0f * 1.6f + 1100.0f) + 1.0f) ||
        !near(o[1], 106900.0f * 1.6f) || o[0] != -1100.0f) bad |= 1 << 8;
    // ... a room that already drew to its fog's end (far_play_ratio 0, the castle): an exp fog is 95 % dense at 54 %
    // of the longer way, short of the game's far plane, which stays; the fog ends further out
    run(1.6f, 1, 4, 0.0f, -1700.0f, 508600.0f, o);
    if (o[2] != 508600.0f + 1.0f || !near(o[1], 508600.0f * 1.6f)) bad |= 1 << 9;
    // ... a reverse exp fog (dense only near its end; ratio 0.1): out to 95 % of the longer fog, short of its end
    run(1.6f, 1, 6, 0.1f, 0.0f, 100000.0f, o);
    if (!near(o[2], (1.0f + log2f(0.95f) / 8.0f) * 160000.0f + 1.0f) || o[2] > 160001.0f) bad |= 1 << 10;
    // ... 0.99.18's Far (farMode 2, measurements): the room's fog, only the far plane out
    o[0] = -7075.0f; o[1] = 175030.0f; o[2] = 175030.0f * 0.4f + 1.0f;
    re4_view_fog_at(1.5f, 1, 2, 0.95f, 2, 0.6f, &o[0], &o[1], &o[2]);
    if (o[1] != 175030.0f || !near(o[2], -7075.0f + 0.95f * 182105.0f + 1.0f)) bad |= 1 << 13;
    // the curves: no fog at the start, all at the end, 95 % for each type where GX's formula says
    const int types[] = {2, 4, 5, 6, 7};
    for (int t : types) {
        if (!near(re4_view_fog_reach(t, 1000.0f, 101000.0f, 0.0f), 1000.0f) ||
            !near(re4_view_fog_reach(t, 1000.0f, 101000.0f, 1.0f), 101000.0f)) bad |= 1 << 11;
        const float x = (re4_view_fog_reach(t, 1000.0f, 101000.0f, 0.95f) - 1000.0f) / 100000.0f;
        float d = 0.0f;
        switch (t) {
        case 2: d = x; break;
        case 4: d = 1.0f - exp2f(-8.0f * x); break;
        case 5: d = 1.0f - exp2f(-8.0f * x * x); break;
        case 6: d = exp2f(-8.0f * (1.0f - x)); break;
        case 7: d = exp2f(-8.0f * (1.0f - x) * (1.0f - x)); break;
        }
        if (fabsf(d - 0.95f) > 0.001f) bad |= 1 << 12;
    }
    if (bad) {
        re4_log("  viewfog: failed checks 0x%x", bad);
    }
    report("viewfog", bad == 0);
}

// Quick-time events by a tap (runtime/qte_touch.cpp; game_probe.cpp re4probe_qte_touch): the
// prompt's buttons for two frames, nothing for doors, in sub screens or without a prompt; the log line
static void testQteTouch()
{
    const int bad = re4probe_qte_touch();
    static char tail[48 * 160];
    re4_log_tail(tail, sizeof tail);
    const bool logged = strstr(tail, "qte: a tap pressed L+R for the prompt (kind 3)") != nullptr;
    if (bad || !logged) {
        re4_log("  qtetouch: failed checks 0x%x%s", bad, logged ? "" : ", no log line");
    }
    report("qtetouch", bad == 0 && logged);
}

// Automatic QTEs, the cheat switch (runtime/qte_touch.cpp re4_qte_auto; game_probe.cpp
// re4probe_qte_auto): the prompt's buttons by themselves, not the player's own prompts
static void testQteAuto()
{
    const int bad = re4probe_qte_auto();
    static char tail[48 * 160];
    re4_log_tail(tail, sizeof tail);
    const bool logged = strstr(tail, "qte: automatic, L+R pressed for the prompt (kind 3)") != nullptr;
    if (bad || !logged) {
        re4_log("  qteauto: failed checks 0x%x%s", bad, logged ? "" : ", no log line");
    }
    report("qteauto", bad == 0 && logged);
}

// The shooting gallery's rounds from the disc's own st2_4.rel (1.4.0, runtime/gallery_script.cpp, patch 0288): a made-up
// section with the eight tables at the retail discs' places
extern "C" int re4_gallery_round(const void* data, unsigned size, int level, int state, int** table, int maxTable,
                                 int* words, int maxWords);

static void testGallery()
{
    bool ok = true;
    static const unsigned kTable[8] = {0x04AC, 0x0A70, 0x12AC, 0x1968, 0x2208, 0x2B04, 0x36D8, 0x42E8};
    static const int kRecords[8] = {26, 29, 31, 27, 28, 31, 48, 64};
    static const int kEnd[8] = {4800, 6000, 7500, 7500, 7500, 8400, 7500, 7500};
    static unsigned char data[0x4400];
    memset(data, 0, sizeof(data));
    unsigned at = 0;
    for (int r = 0; r < 8; r++) {
        for (int i = 0; i < kRecords[r]; i++) {
            const int type = i == 1 ? 0xFE : i == 2 ? 5 : i == 3 ? 4 : 0;
            const int rec[9] = {i * 60, type, -3000 + i, 300, -26000 - r, 0, 2, 240, 1};
            const int n = type == 0xFE ? 2 : 9;
            for (int k = 0; k < n; k++) {
                // the last record's `begin` instructions (0, one word) fill the round up to its table
                if (i == kRecords[r] - 1 && k == 6) {
                    at = kTable[r] - 3 * 4;
                }
                putBe32(data + at, (unsigned) rec[k]);
                at += 4;
            }
        }
        CHECK(at == kTable[r]);
        putBe32(data + at, (unsigned) kRecords[r]);
        putBe32(data + at + 4, (unsigned) kEnd[r]);
        at += 8 + 4 * (unsigned) kRecords[r];
    }
    int* table[66];
    static int words[1024];
    for (int r = 0; r < 8; r++) {
        const int n = re4_gallery_round(data, sizeof(data), r / 2 + 1, r % 2 + 1, table, 66, words, 1024);
        CHECK(n == kRecords[r]);
        if (n != kRecords[r]) {
            continue;
        }
        CHECK((int) (long) table[0] == kRecords[r] && (int) (long) table[1] == kEnd[r]);
        CHECK(table[2][0] == 0 && table[2][2] == -3000 && table[2][4] == -26000 - r && table[2][8] == 1);
        CHECK(table[3][0] == 60 && table[3][1] == 0xFE);
        CHECK(table[4][1] == 6);  // the bonus target: 5 there, 6 in the port's code
        CHECK(table[5][1] == 4);
        CHECK(table[1 + n][0] == 60 * (n - 1));
    }
    // too little room, another section, one record damaged: nothing taken
    CHECK(re4_gallery_round(data, sizeof(data), 4, 2, table, 65, words, 1024) == 0);
    CHECK(re4_gallery_round(data, sizeof(data), 4, 2, table, 66, words, 100) == 0);
    CHECK(re4_gallery_round(data, 0x1000, 4, 2, table, 66, words, 1024) == 0);
    CHECK(re4_gallery_round(0, 0, 1, 1, table, 66, words, 1024) == 0);
    putBe32(data + 5 * 4, 7);  // an instruction the targets do not know
    CHECK(re4_gallery_round(data, sizeof(data), 1, 1, table, 66, words, 1024) == 0);
    CHECK(re4_gallery_round(data, sizeof(data), 1, 2, table, 66, words, 1024) == 29);
    report("gallery", ok);
}

// The cheat button "unlock the extra games" (runtime/cheats.cpp; game_probe.cpp re4probe_cheat_extras)
static void testCheatExtras()
{
    const int bad = re4probe_cheat_extras();
    if (bad) {
        re4_log("  cheatextras: failed checks 0x%x", bad);
    }
    report("cheatextras", bad == 0);
}

// The handcannon's firepower and endless ammo (patch 0146; game_probe.cpp re4probe_handcannon)
static void testHandcannon()
{
    const int bad = re4probe_handcannon();
    if (bad) {
        re4_log("  handcannon: failed checks 0x%x", bad);
    }
    report("handcannon", bad == 0);
}

// The app menu's Potato mode (runtime/potato.cpp, patch 0149; game_probe.cpp re4probe_potato)
static void testPotato()
{
    const int bad = re4probe_potato();
    if (bad) {
        re4_log("  potato: failed checks 0x%x", bad);
    }
    report("potato", bad == 0);
}

// Gyro aiming with the harpoon in the boat (runtime/gyro.cpp; game_probe.cpp re4probe_gyro_boat):
// the sight across and up, the boat turning at the sight's limit, not before the aim, the log line
static void testGyroBoat()
{
    const int bad = re4probe_gyro_boat();
    static char tail[48 * 160];
    re4_log_tail(tail, sizeof tail);
    const bool logged = strstr(tail, "gyro: the harpoon's sight moved by the gyroscope") != nullptr;
    if (bad || !logged) {
        re4_log("  gyroboat: failed checks 0x%x%s", bad, logged ? "" : ", no log line");
    }
    report("gyroboat", bad == 0 && logged);
}

// Swipe aiming in the knife stance (runtime/gyro.cpp, 0.99.9; game_probe.cpp re4probe_aim_knife): holding and
// slashing turn, putting it away, the gyro and a sub screen do not; the log line
static void testAimKnife()
{
    const int bad = re4probe_aim_knife();
    static char tail[48 * 160];
    re4_log_tail(tail, sizeof tail);
    const bool logged = strstr(tail, "touch: the knife's aim turned by a swipe") != nullptr;
    if (bad || !logged) {
        re4_log("  aimknife: failed checks 0x%x%s", bad, logged ? "" : ", no log line");
    }
    report("aimknife", bad == 0 && logged);
}

// The processor lines of the performance log (re4_cpu_info.h): the layout of a phone with two kinds
// of cores and of one with three, and a thread's processor time per picture (it computes here)
static void testCpuInfo()
{
    bool ok = true;
    char text[256];
    re4cpu::Layout a30;  // Galaxy A30s: six slow, two fast cores
    a30.count = 8;
    for (int i = 0; i < 8; i++) {
        a30.maxKHz[i] = i < 6 ? 1586000 : 1794000;
    }
    a30.slowest = 1586000;
    a30.fastest = 1794000;
    a30.Describe(text, sizeof(text));
    ok &= strcmp(text, "8 cores: 0-5 at most 1586 MHz, 6-7 at most 1794 MHz") == 0;
    ok &= a30.Kind(0) == 0 && a30.Kind(7) == 2;
    re4cpu::Layout sd;  // Snapdragon 865 (Retroid): four slow, three middle, one fast
    sd.count = 8;
    for (int i = 0; i < 8; i++) {
        sd.maxKHz[i] = i < 4 ? 1804800 : i < 7 ? 2419200 : 2841600;
    }
    sd.slowest = 1804800;
    sd.fastest = 2841600;
    ok &= sd.Kind(3) == 0 && sd.Kind(5) == 1 && sd.Kind(7) == 2;
    re4cpu::Layout alike;  // clocks not readable: every core counts as fast
    alike.count = 4;
    ok &= alike.Kind(1) == 2;
    alike.Describe(text, sizeof(text));
    ok &= strcmp(text, "4 cores, clocks not readable") == 0;
    re4cpu::ThreadUse use;
    use.Picture();
    volatile double x = 0;
    for (int i = 0; i < 2000000; i++) {
        x = x + i * 0.5;
    }
    use.Picture();
    ok &= use.pictures == 1 && use.cpuNs > 0;
    use.Describe(text, sizeof(text));
    ok &= strstr(text, "ms of processor time each") != nullptr && use.pictures == 0;
    // off the slowest cores (KeepOffSlowCores): alike cores and RE4_FAST_CORES=0 leave the thread;
    // this machine's cores, the lower half made slow, on a thread of its own: it may then use the
    // upper half only
    ok &= !re4cpu::KeepOffSlowCores(alike, text, sizeof(text)) && strstr(text, "clocks not readable");
    setenv("RE4_FAST_CORES", "0", 1);
    ok &= !re4cpu::KeepOffSlowCores(a30, text, sizeof(text)) && strstr(text, "RE4_FAST_CORES=0");
    unsetenv("RE4_FAST_CORES");
    const int cores = (int) sysconf(_SC_NPROCESSORS_ONLN);
    if (cores >= 2 && cores <= re4cpu::Layout::kMax) {
        re4cpu::Layout half;
        half.count = cores;
        for (int i = 0; i < cores; i++) {
            half.maxKHz[i] = i < cores / 2 ? 1000000 : 2000000;
        }
        half.slowest = 1000000;
        half.fastest = 2000000;
        bool placed = false, upper = true;
        char where[160] = "";
        std::thread([&] {
            cpu_set_t before;
            CPU_ZERO(&before);
            sched_getaffinity(0, sizeof(before), &before);
            bool all = true;  // a test machine that gives this process every core
            for (int i = 0; i < cores; i++) {
                all &= CPU_ISSET(i, &before) != 0;
            }
            if (!all) {
                placed = upper = true;
                snprintf(where, sizeof(where), "(not every core given to the test)");
                return;
            }
            placed = re4cpu::KeepOffSlowCores(half, where, sizeof(where));
            cpu_set_t now;
            CPU_ZERO(&now);
            sched_getaffinity(0, sizeof(now), &now);
            for (int i = 0; i < cores; i++) {
                upper &= (CPU_ISSET(i, &now) != 0) == (i >= cores / 2);
            }
        }).join();
        ok &= placed && upper;
        if (!placed || !upper) {
            re4_log("  cpuinfo: placement %s", where);
        }
    }
    // three kinds (the Retroid's Snapdragon 865): the render thread on the fastest kind alone, the game thread on
    // the middle kind (06.11.2026); two kinds (A30s) or RE4_PRIME_CORE=0: no prime core
    ok &= re4cpu::HasPrimeCores(sd) && !re4cpu::HasPrimeCores(a30) && !re4cpu::HasPrimeCores(alike);
    // the render thread's cores now (FastestCoresNow): with the clocks a machine allows not readable, the fastest
    // kind of the layout (the Snapdragon 865's core 7); the clocks line names the cores off the slowest kind
    if (re4cpu::AllowedKHz(7) == 0 && re4cpu::CoreOnline(4) && re4cpu::CoreOnline(7)) {
        cpu_set_t best;
        ok &= re4cpu::FastestCoresNow(sd, &best) && CPU_COUNT(&best) == 1 && CPU_ISSET(7, &best);
    }
    re4cpu::DescribeClocks(sd, text, sizeof(text));
    ok &= strstr(text, "cores now:") == text && strstr(text, " 4 ") != nullptr && strstr(text, " 3 ") == nullptr;
    // the render thread's cores as the clocks allow them (RenderPick, 1.1.0): the user's Xiaomi (Snapdragon 8s Gen 4:
    // 0-1 2016, 2-4 3014, 5-6 2803, 7 3206 MHz), the render thread on core 7
    {
        re4cpu::Layout x;
        x.count = 8;
        const unsigned top[8] = {2016000, 2016000, 3014000, 3014000, 3014000, 2803000, 2803000, 3206000};
        for (int i = 0; i < 8; i++) {
            x.maxKHz[i] = top[i];
        }
        x.slowest = 2016000;
        x.fastest = 3206000;
        unsigned allowed[8];
        bool online[8];
        for (int i = 0; i < 8; i++) {
            allowed[i] = top[i];
            online[i] = true;
        }
        cpu_set_t seven;
        CPU_ZERO(&seven);
        CPU_SET(7, &seven);
        re4cpu::RenderPick p;
        // nothing held back: it stays
        bool pick = !p.Update(x, allowed, online, seven, true, 100.0) && CPU_EQUAL(&p.set, &seven);
        // core 7 at 3014 of 3206 (as fast as the middle cores): it stays (no move without a margin)
        allowed[7] = 3014000;
        pick &= !p.Update(x, allowed, online, seven, true, 110.0);
        // core 7 held at 2054: the middle cores at 3014 are 47 % faster: to cores 2 3 4
        allowed[7] = 2054000;
        pick &= p.Update(x, allowed, online, seven, true, 120.0) && CPU_COUNT(&p.set) == 3 && CPU_ISSET(2, &p.set) &&
                CPU_ISSET(4, &p.set) && !CPU_ISSET(7, &p.set) && strstr(p.last, "from cores 7 (2054 MHz") != nullptr &&
                strstr(p.last, "to cores 2 3 4 (3014 MHz allowed, the middle kind)") != nullptr;
        // core 7 back at 3206 two seconds later: not yet (the pause); after it back to the faster kind (no margin)
        allowed[7] = 3206000;
        pick &= !p.Update(x, allowed, online, seven, true, 122.0) && CPU_ISSET(2, &p.set);
        pick &= p.Update(x, allowed, online, seven, true, 126.0) && CPU_EQUAL(&p.set, &seven);
        // the report: every faster core held at 633, the slow ones may reach 2016 (45 %: 907 > 633 + 15 %): to cores 0 1,
        // but not where the helpers go on the slow cores (slowOk false)
        for (int i = 2; i < 8; i++) {
            allowed[i] = 633000;
        }
        pick &= !p.Update(x, allowed, online, seven, false, 140.0) && CPU_EQUAL(&p.set, &seven);
        pick &= p.Update(x, allowed, online, seven, true, 141.0) && CPU_COUNT(&p.set) == 2 && CPU_ISSET(0, &p.set) &&
                CPU_ISSET(1, &p.set) && strstr(p.last, "the slowest kind") != nullptr;
        // the slow ones held at 1300 a bit later (585 < 633): back to core 7, the faster kind as good or better
        allowed[0] = allowed[1] = 1300000;
        pick &= p.Update(x, allowed, online, seven, true, 150.0) && CPU_EQUAL(&p.set, &seven);
        // the same clocks again: it stays (no back and forth)
        pick &= !p.Update(x, allowed, online, seven, true, 160.0) && !p.Update(x, allowed, online, seven, true, 170.0);
        // core 7 switched off: at once to the best of the rest, without the pause
        online[7] = false;
        allowed[2] = allowed[3] = allowed[4] = 1500000;
        pick &= p.Update(x, allowed, online, seven, true, 171.0) && CPU_ISSET(2, &p.set) && !CPU_ISSET(7, &p.set) &&
                strstr(p.last, "switched off") != nullptr;
        pick &= p.moves == 5;
        // the clocks line names every core with its three clocks (this machine's: some of them not readable)
        re4cpu::DescribeAllClocks(x, text, sizeof(text));
        pick &= strstr(text, "clocks now/allowed/highest:") == text && strstr(text, "/3206") != nullptr;
        if (!pick) {
            re4_log("  cpuinfo: render pick: moves %u, last \"%s\", clocks \"%s\"", p.moves, p.last, text);
        }
        ok &= pick;
    }
    // (1.2.4, GitHub issue 419) the fast pool: the user's POCO X6 Pro (Dimensity 8300: 0-3 at 2200 MHz, 4-6 at 3200, 7 at
    // 3350; HyperOS took the render thread off core 7 again and again, put back 2288 times in a minute)
    {
        re4cpu::Layout d;
        d.count = 8;
        const unsigned top[8] = {2200000, 2200000, 2200000, 2200000, 3200000, 3200000, 3200000, 3350000};
        for (int i = 0; i < 8; i++) {
            d.maxKHz[i] = top[i];
        }
        d.slowest = 2200000;
        d.fastest = 3350000;
        unsigned allowed[8];
        bool online[8];
        for (int i = 0; i < 8; i++) {
            allowed[i] = top[i];
            online[i] = true;
        }
        allowed[4] = allowed[5] = allowed[6] = 0;  // (his minute lines: no readable limit for cores 4-6)
        cpu_set_t seven;
        CPU_ZERO(&seven);
        CPU_SET(7, &seven);
        bool pool = re4cpu::HasPrimeCores(d) && d.Kind(7) == 2 && d.Kind(5) == 1 && d.Kind(0) == 0;
        // the fights: 29 put-backs within 2.9 s are not yet, the 30th is; one a second never
        re4cpu::FightWatch fights;
        for (int i = 0; i < 29; i++) {
            pool &= !fights.Note(10.0 + i * 0.1);
        }
        pool &= fights.Note(12.95);
        re4cpu::FightWatch calm;
        for (int i = 0; i < 200; i++) {
            pool &= !calm.Note(i * 1.0);
        }
        // on core 7 (its limit back at 3350) it stays; then the pool: cores 4 5 6 7
        re4cpu::RenderPick p;
        pool &= !p.Update(d, allowed, online, seven, false, 100.0) && CPU_EQUAL(&p.set, &seven);
        pool &= p.UsePool(d, allowed, online, seven, 101.0) && p.pool && CPU_COUNT(&p.set) == 4 && CPU_ISSET(4, &p.set) &&
                CPU_ISSET(7, &p.set) && !CPU_ISSET(3, &p.set) &&
                strstr(p.last, "from cores 7 (3350 MHz allowed) to cores 4 5 6 7 (the fast pool: at least 70 % of 3350 MHz)") !=
                    nullptr;
        // in the pool it stays: the same clocks; core 7 held at 2700 (his first minutes): still the four (70 % of 3200)
        pool &= !p.Update(d, allowed, online, seven, false, 110.0) && CPU_COUNT(&p.set) == 4;
        allowed[7] = 2700000;
        pool &= !p.Update(d, allowed, online, seven, false, 120.0) && CPU_COUNT(&p.set) == 4;
        // core 7 switched off: at once cores 4 5 6; a second UsePool moves nothing
        online[7] = false;
        pool &= p.Update(d, allowed, online, seven, false, 121.0) && CPU_COUNT(&p.set) == 3 && !CPU_ISSET(7, &p.set);
        pool &= !p.UsePool(d, allowed, online, seven, 122.0) && p.moves == 2;
        if (!pool) {
            re4_log("  cpuinfo: fast pool: moves %u, last \"%s\"", p.moves, p.last);
        }
        ok &= pool;
    }
    // the kinds by the system's capacity (1.1.0): the user's OPPO A53 (Snapdragon 460): cores 0-3 Cortex-A53 at 1804
    // MHz (capacity 494), 4-7 Cortex-A73 at 1612 (1024); by the clock the small ones were "fast"
    {
        re4cpu::Layout o;
        o.count = 8;
        for (int i = 0; i < 8; i++) {
            o.maxKHz[i] = i < 4 ? 1804800 : 1612800;
            o.capacity[i] = i < 4 ? 494 : 1024;
        }
        o.slowest = 1612800;
        o.fastest = 1804800;
        bool kinds = o.Kind(0) == 2 && o.Kind(7) == 0;  // (by the clock, as before)
        o.RankByCapacity();
        kinds &= o.Kind(0) == 0 && o.Kind(3) == 0 && o.Kind(4) == 2 && o.Kind(7) == 2 && !o.Alike() &&
                 o.fastest == 1612800 && o.slowest == 1804800 && !re4cpu::HasPrimeCores(o) &&
                 re4cpu::FasterCores(o) == 4 && !re4cpu::HelpersGoSlow(o);
        o.Describe(text, sizeof(text));
        kinds &= strstr(text, "kinds by the system's capacity: 0-3 494, 4-7 1024 (the last the fastest)") != nullptr;
        // the Snapdragon 865 with a kernel that gives the prime core and the big ones the same 1024: still three kinds
        re4cpu::Layout p = sd;
        for (int i = 0; i < 8; i++) {
            p.capacity[i] = i < 4 ? 410 : 1024;
        }
        p.RankByCapacity();
        kinds &= p.Kind(3) == 0 && p.Kind(5) == 1 && p.Kind(7) == 2 && re4cpu::HasPrimeCores(p);
        // a core without a capacity, or all alike: by the clock as before
        re4cpu::Layout q = sd;
        q.RankByCapacity();
        kinds &= q.rankFast == 0 && q.Kind(7) == 2 && q.Kind(0) == 0;
        if (!kinds) {
            re4_log("  cpuinfo: kinds by capacity: \"%s\"", text);
        }
        ok &= kinds;
    }
    setenv("RE4_PRIME_CORE", "0", 1);
    ok &= !re4cpu::HasPrimeCores(sd);
    unsetenv("RE4_PRIME_CORE");
    if (cores >= 4 && cores <= re4cpu::Layout::kMax) {
        // this machine's cores: the lower half slow, the top one fastest, the rest middle
        re4cpu::Layout three;
        three.count = cores;
        for (int i = 0; i < cores; i++) {
            three.maxKHz[i] = i < cores / 2 ? 1000000 : i < cores - 1 ? 2000000 : 3000000;
        }
        three.slowest = 1000000;
        three.fastest = 3000000;
        bool render = true, game = true, given = true;
        char where[2][200] = {"", ""};
        for (int role = 1; role <= 2; role++) {
            std::thread([&] {
                cpu_set_t before;
                CPU_ZERO(&before);
                sched_getaffinity(0, sizeof(before), &before);
                for (int i = 0; i < cores; i++) {
                    given &= CPU_ISSET(i, &before) != 0;
                }
                if (!given) {
                    return;
                }
                const bool placed = re4cpu::KeepOffSlowCores(three, where[role - 1], sizeof(where[0]), role);
                cpu_set_t now;
                CPU_ZERO(&now);
                sched_getaffinity(0, sizeof(now), &now);
                for (int i = 0; i < cores; i++) {
                    const bool on = CPU_ISSET(i, &now) != 0;
                    if (role == re4cpu::kRenderThread) {
                        render &= placed && on == (i == cores - 1);
                    } else {
                        game &= placed && on == (i >= cores / 2 && i < cores - 1);
                    }
                }
            }).join();
        }
        ok &= !given || (render && game);
        if (given && (!render || !game)) {
            re4_log("  cpuinfo: render thread %s; game thread %s", where[0], where[1]);
        }
    }
    // the helpers on the slow cores (PutOnSlowCores) only with two faster cores or fewer: the A30s
    // (two) yes, the Retroid (four) and alike cores no; a helper thread of this machine, the cores
    // above the lowest two made slow, lands below them; RE4_HELPERS_SLOW=0 leaves it
    ok &= re4cpu::FasterCores(a30) == 2 && re4cpu::FasterCores(sd) == 4 && re4cpu::FasterCores(alike) == 0;
    // HelpersGoSlow: the placement's tries and the hint without the helpers only where they go on the slow cores
    ok &= re4cpu::HelpersGoSlow(a30) && !re4cpu::HelpersGoSlow(sd) && !re4cpu::HelpersGoSlow(alike);
    ok &= !re4cpu::PutOnSlowCores(sd, re4cpu::ThreadId(), nullptr, text, sizeof(text)) &&
          strstr(text, "4 faster cores") != nullptr;
    ok &= !re4cpu::PutOnSlowCores(alike, re4cpu::ThreadId(), nullptr, text, sizeof(text)) &&
          strstr(text, "clocks not readable") != nullptr;
    setenv("RE4_HELPERS_SLOW", "0", 1);
    ok &= !re4cpu::PutOnSlowCores(a30, re4cpu::ThreadId(), nullptr, text, sizeof(text)) &&
          strstr(text, "RE4_HELPERS_SLOW=0") != nullptr;
    ok &= !re4cpu::HelpersGoSlow(a30);
    unsetenv("RE4_HELPERS_SLOW");
    if (cores >= 3 && cores <= re4cpu::Layout::kMax) {
        re4cpu::Layout two;  // the two highest cores fast
        two.count = cores;
        for (int i = 0; i < cores; i++) {
            two.maxKHz[i] = i < cores - 2 ? 1000000 : 2000000;
        }
        two.slowest = 1000000;
        two.fastest = 2000000;
        std::atomic<int> helperTid(0);
        std::atomic<bool> placedDone(false);
        bool placed = false, lower = true;
        char where[160] = "";
        std::thread helper([&] {
            helperTid = re4cpu::ThreadId();
            while (!placedDone.load()) {
                std::this_thread::yield();
            }
        });
        while (!helperTid.load()) {
            std::this_thread::yield();
        }
        cpu_set_t before, set, now;
        CPU_ZERO(&before);
        sched_getaffinity(helperTid, sizeof(before), &before);
        bool all = true;
        for (int i = 0; i < cores; i++) {
            all &= CPU_ISSET(i, &before) != 0;
        }
        if (all) {
            placed = re4cpu::PutOnSlowCores(two, helperTid, &set, where, sizeof(where));
            CPU_ZERO(&now);
            sched_getaffinity(helperTid, sizeof(now), &now);
            for (int i = 0; i < cores; i++) {
                lower &= (CPU_ISSET(i, &now) != 0) == (i < cores - 2);
            }
            lower &= CPU_EQUAL(&now, &set) && !re4cpu::KeepThreadOn(helperTid, set);
            re4cpu::ReleaseThread(helperTid);
            CPU_ZERO(&now);
            sched_getaffinity(helperTid, sizeof(now), &now);
            lower &= CPU_ISSET(cores - 1, &now) != 0;
            // a helper that has only the two fast cores (started by a thread already on them; user report
            // 20.11.2026): the main thread's cores count, it still lands below them
            cpu_set_t top;
            CPU_ZERO(&top);
            CPU_SET(cores - 2, &top);
            CPU_SET(cores - 1, &top);
            if (sched_setaffinity(helperTid, sizeof(top), &top) == 0) {
                const bool again = re4cpu::PutOnSlowCores(two, helperTid, &set, where, sizeof(where));
                CPU_ZERO(&now);
                sched_getaffinity(helperTid, sizeof(now), &now);
                lower &= again && !CPU_ISSET(cores - 1, &now) && CPU_ISSET(0, &now);
                re4cpu::ReleaseThread(helperTid);
            }
        } else {
            placed = true;  // a test machine that does not give this process every core
        }
        placedDone = true;
        helper.join();
        ok &= placed && lower;
        if (!placed || !lower) {
            re4_log("  cpuinfo: helper placement %s", where);
        }
    }
    // Android's performance hint: none on Linux, said so
    {
        re4cpu::PerfHint hint;
        const char* why = "";
        const int tid = re4cpu::ThreadId();
        ok &= !hint.Open(&tid, 1, 33333333LL, &why) && strcmp(why, "not on this system") == 0 && !hint.On();
        hint.Report(1000000);  // nothing happens
    }
    if (!ok) {
        re4_log("  cpuinfo: %s", text);
    }
    report("cpuinfo", ok);
}

// The enemy health bars' fade (runtime/health_bars.cpp, 1.1.0): 12 game frames (0.4 s) from nothing to whole and back,
// a step of up to 3 frames at once, never below 0 or above 1
extern "C" float re4_hb_fade_step(float a, int want, unsigned frames);
static void testHealthBarFade()
{
    bool ok = true;
    float a = 0.0f;
    int frames = 0;
    while (a < 1.0f && frames < 100) {
        a = re4_hb_fade_step(a, 1, 1);
        frames++;
    }
    ok &= frames == 12;
    a = re4_hb_fade_step(a, 1, 1);
    ok &= a == 1.0f;
    a = re4_hb_fade_step(a, 0, 6);  // a gap of 6 frames counts as 3
    ok &= a > 0.74f && a < 0.76f;
    a = re4_hb_fade_step(a, 0, 3);
    a = re4_hb_fade_step(a, 0, 3);
    a = re4_hb_fade_step(a, 0, 3);
    ok &= a == 0.0f;
    ok &= re4_hb_fade_step(0.5f, 1, 0) == 0.5f;
    report("health bar fade", ok);
}

// The error log's core file (log.cpp re4_log_file, CoreBridge.setLogFile): the lines remembered
// before it, then every line with logcat's time; at the size limit (RE4_LOG_FILE_LIMIT here, 4 MB
// in the app) the file becomes <file>.1 and starts anew; after "" nothing more
static void testLogFile()
{
    bool ok = true;
    char dir[] = "/tmp/re4-log-file-XXXXXX";
    CHECK(mkdtemp(dir) != nullptr);
    const std::string path = std::string(dir) + "/core-log.txt";
    re4_log("log file: a line before the file");
    setenv("RE4_LOG_FILE_LIMIT", "4096", 1);
    re4_log_file(path.c_str());
    unsetenv("RE4_LOG_FILE_LIMIT");
    for (int i = 0; i < 80; i++) {
        re4_log("log file: line %d of 80", i);
    }
    re4_log_file("");
    re4_log("log file: a line after it");
    auto read = [](const std::string& name) {
        std::string text;
        if (FILE* f = fopen(name.c_str(), "rb")) {
            char buffer[4096];
            size_t n;
            while ((n = fread(buffer, 1, sizeof(buffer), f)) > 0) {
                text.append(buffer, n);
            }
            fclose(f);
        }
        return text;
    };
    const std::string now = read(path), before = read(path + ".1");
    CHECK(!before.empty() && !now.empty());
    CHECK(before.size() <= 4096 && now.size() <= 4096);
    CHECK(before.find("--- core log, process ") != std::string::npos);
    CHECK(before.find("log file: a line before the file") != std::string::npos);
    CHECK(now.find("log file: line 79 of 80") != std::string::npos);
    CHECK((before + now).find("a line after it") == std::string::npos);
    // "10-21 14:03:07.512 " in front of every line
    int lines = 0, stamped = 0;
    for (size_t at = 0; at < now.size();) {
        size_t end = now.find('\n', at);
        if (end == std::string::npos) {
            end = now.size();
        }
        const std::string line = now.substr(at, end - at);
        lines++;
        if (line.size() > 19 && line[2] == '-' && line[5] == ' ' && line[8] == ':' && line[11] == ':' &&
            line[14] == '.' && line[18] == ' ') {
            stamped++;
        }
        at = end + 1;
    }
    CHECK(lines > 0 && stamped == lines);
    if (!ok) {
        re4_log("  log file: %u + %u bytes, %d lines, %d with the time", (unsigned) before.size(),
                (unsigned) now.size(), lines, stamped);
    }
    unlink((path + ".1").c_str());
    unlink(path.c_str());
    rmdir(dir);
    report("logfile", ok);
}

// --- re4_valid_port_ptr in the game's libraries ------------------------------------

struct LibGapSearch {
    int segments, segmentsRefused, gaps, gapsTaken;
};

// Every readable segment of a libre4_ library counts, the gaps between them (PROT_NONE, the
// linker keeps the library's whole range) do not (reports of 08.11.2026, SEGV_ACCERR)
static void testLibraryGaps()
{
    bool ok = true;
    LibGapSearch search = {};
    dl_iterate_phdr(
        [](struct dl_phdr_info* info, size_t, void* data) -> int {
            LibGapSearch* s = (LibGapSearch*) data;
            if (!info->dlpi_name || !strstr(info->dlpi_name, "libre4_")) {
                return 0;
            }
            std::vector<std::pair<unsigned long, unsigned long>> segs;
            for (int i = 0; i < info->dlpi_phnum; i++) {
                const ElfW(Phdr)& ph = info->dlpi_phdr[i];
                if (ph.p_type == PT_LOAD && (ph.p_flags & PF_R) && ph.p_memsz) {
                    unsigned long b = (unsigned long) (info->dlpi_addr + ph.p_vaddr);
                    segs.push_back({b, b + (unsigned long) ph.p_memsz});
                }
            }
            std::sort(segs.begin(), segs.end());
            unsigned long page = (unsigned long) sysconf(_SC_PAGESIZE);
            for (size_t i = 0; i < segs.size(); i++) {
                s->segments++;
                if (!re4_valid_port_ptr((const void*) segs[i].first) ||
                    !re4_valid_port_ptr((const void*) (segs[i].second - 1))) {
                    s->segmentsRefused++;
                }
                if (i + 1 == segs.size()) {
                    continue;
                }
                unsigned long gap = (segs[i].second + page - 1) / page * page;
                if (gap >= segs[i + 1].first / page * page) {
                    continue;
                }
                unsigned long lo = 0, hi = 0;
                char prot[5] = {};
                if (findMapping(gap, &lo, &hi, prot) && prot[0] == 'r') {
                    continue;  // mapped readable after all (not a gap)
                }
                s->gaps++;
                if (re4_valid_port_ptr((const void*) gap)) {
                    s->gapsTaken++;
                }
            }
            return 0;
        },
        &search);
    CHECK(search.segments > 0 && search.segmentsRefused == 0);
    CHECK(search.gapsTaken == 0);
    re4_log("  %d readable segments of the game's libraries (%d refused), %d gaps between them (%d taken)",
            search.segments, search.segmentsRefused, search.gaps, search.gapsTaken);
    report("library gaps", ok);
}

int re4_runtime_tests()
{
    gFailures = 0;
    testLink();
    testDvd();
    testDiscRelease();
    testRetailOrder();
    testYz2();
    testDvdQueue();
    testStream();
    testGx();
    testMath();
    testTrace();
    testTasks();
    testLibraryGaps();
    testLight();
    testPartner();
    testRoute();
    testLogFile();
    testEmAtFlags();
    testEnemyLog();
    testDeathLog();
    testArc();
    testArcTable();
    testMovieSubtitles();
    testCpuInfo();
    testHealthBarFade();
    testPartnerDamage();
    testBerserker();
    testCaseFreePlace();
    testQuickWeaponParts();
    testStackCombine();
    testMenuTouch();
    testLetterbox();
    testKnifeSwipe();
    testQteTouch();
    testQteLevel();
    testQteAuto();
    testGallery();
    testCheatExtras();
    testPotato();
    testHandcannon();
    testGyroBoat();
    testAimKnife();
    testSndBank();
    testFrameSections();
    testPathEntry();
    testViewFog();
    testVsync();
    testWatch();
    re4_log("runtime-test: %d failed", gFailures);
    return gFailures;
}
