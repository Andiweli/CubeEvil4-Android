// The Christmas hat (after 1.3.8, wish and decision of the project owner, 22.12.2026: "Ja, baue eine eigene Mütze. Sie soll
// aber vorerst nur am 24. , 25, und 26. Dezember automatisch auf Leons Kopf sein. In der Debug Version soll sie vorerst
// immer zu sehen sein."), compiled with the game's flags into libre4_main; patch 0285 asks it.
//
// The model and its textures are the port's own (santa_hat.inc, made by port/tools/santa_hat.py from formulas; nothing of
// the game). The app decides when (ChristmasEffects.java) and says it with the options' bit 7 (potato.cpp); there is no
// switch in the menu but a double tap on its logo.
//
// How it is worn: commonModelTrans (trans.cpp) draws a model as a chain of model infos. For Leon the patch lets it draw
// one more after the last: a rigid info of our own that hangs on the head's joint (part 4), like the game's own rigid
// parts. It is never linked into the chain, so the game does not see it: no object, no place of a pool, nothing to
// free, nothing in a save, no hit zone. And it is drawn only where and as Leon is drawn: his lights, his fades, the
// thermal scope and his shadows (the game's, and the app's real-time ones, which read the same drawing) come with it,
// and it is gone with him in the scope, in photo mode without the player and in the camera's near fade.
//
// In a cutscene Leon is not the player but an event object with the same joints (eventLeon); the same hat hangs on it.
//
// Not worn: by the other characters (pl_type), and when Leon's head is gone (cPlLeon::setHead takes the face away) or
// not drawn. The enemies wear another one (elf_hat.cpp), which the patch asks for through the same function.
//
// The hats need MEM1 like all that GX and the game's pointer checks read; their place is in the cheats' part
// between Leon's archive (cheats.cpp, ends at 0x118000) and Krauser's weapon buffer (0x200000).
//
//   RE4_SANTA_HAT=1 (the PC checks) the hat without the app
#include "types.h"
#include "global.h"
#include "player.h"
#include "pl_body.h"
#include "model.h"
#include "obj.h"
#include "obj18.h"
#include "tpl.h"
#include "re4_mem1_map.h"
#include "christmas_hat.h"

#include <new>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

extern "C" void re4_log(const char* fmt, ...);

namespace {

#include "santa_hat.inc"

const HatModel kHat = {
    "santa hat", RE4_MEM1_CHEAT_ADDR + 0x118000u, RE4_MEM1_CHEAT_ADDR + 0x130000u, kHatShift, kHatVtx,
    kHatPos, kHatNrm, kHatTex, kHatDl, sizeof(kHatPos), sizeof(kHatNrm), sizeof(kHatTex),
    kHatPart, (int) (sizeof(kHatPart) / sizeof(kHatPart[0])),
    {{kHatTexAW, kHatTexAH, 14, kHatTexA, sizeof(kHatTexA)}, {kHatTexBW, kHatTexBH, 5, kHatTexB, sizeof(kHatTexB)}}, 2};
const u32 kMagic = 0x48415431;     // "HAT1"

struct Place {
    u32 magic;
    u32 pad[7];
    cModelData data;
    ModelDataHead head;
    TEXPalette pal;
    TEXDescriptor desc[2];
    TEXHeader tex[2];
};

bool gWanted;

bool wanted()
{
    static const bool test = getenv("RE4_SANTA_HAT") != 0 && *getenv("RE4_SANTA_HAT") == '1';
    return gWanted || test;
}

u32 align32(u32 a)
{
    return (a + 31u) & ~31u;
}

// Copies `bytes` to the next free place (32-byte lines, as GX wants lists and textures).
void* put(u32* at, const void* src, u32 bytes)
{
    void* p = (void*) (uintptr_t) *at;
    memcpy(p, src, bytes);
    *at = align32(*at + bytes);
    return p;
}

void setTexture(TEXHeader* t, const HatTexture& from, void* data)
{
    memset(t, 0, sizeof(*t));
    t->width = (u16) from.w;
    t->height = (u16) from.h;
    t->format = from.format;
    t->data = data;
    t->wrapS = 0;      // clamp: the atlas' halves do not meet
    t->wrapT = 0;
    t->minFilter = 1;  // linear, one level
    t->magFilter = 1;
}

static_assert(sizeof(cPolyHeader) == 0x20, "the strips start right behind their header");

bool drawn(const cModelInfo* info)
{
    return VALID_PTR(info) && (info->be_flag & 8) != 0;
}

// Leon in a cutscene: not the player but an event object (event.cpp ExePacket_SetOm) named "pl0000", with the same joints.
bool eventLeon(cModel* m)
{
    const uintptr_t a = (uintptr_t) m, first = (uintptr_t) ObjMgr.pArray;

    if (first == 0 || a < first || a >= first + (uintptr_t) ObjMgr.nArray * ObjMgr.size || m->id != cObjMgr::ID_EVENT) {
        return false;
    }
    return strncmp(OBJ18_WK((cObj18*) m)->NameMod, "pl0000", sizeof("pl0000")) == 0;
}

}  // namespace

// The model in MEM1; made again when the place was cleared (a restart of the game).
cModelInfo* re4_hat_build(const HatModel& hat)
{
    Place* p = (Place*) (uintptr_t) hat.place;
    cModelInfo* info = (cModelInfo*) (void*) (uintptr_t) align32(hat.place + sizeof(Place));

    if (p->magic == kMagic) {
        return info;
    }
    u32 bytes = align32(sizeof(Place)) + align32(sizeof(cModelInfo)) + hat.posBytes + hat.nrmBytes + hat.texBytes + 5 * 32;
    for (int i = 0; i < hat.parts; i++) {
        bytes += (u32) sizeof(cPolyHeader) + hat.part[i].bytes + 32;
    }
    for (int i = 0; i < hat.textures; i++) {
        bytes += hat.texture[i].bytes + 32;
    }
    if (bytes > hat.placeEnd - hat.place) {
        return 0;  // never: the models are fixed (checked by every PC run)
    }
    memset(p, 0, sizeof(*p));
    u32 at = align32((u32) (uintptr_t) info + sizeof(cModelInfo));

    cModelData* d = &p->data;
    d->pHead = &p->head;
    p->head.partsNo = kHeadPart;
    p->head.parentNo = 0xFF;
    d->vtxOrig = put(&at, hat.pos, hat.posBytes);
    d->nrmOrig = put(&at, hat.nrm, hat.nrmBytes);
    d->pTex = put(&at, hat.tex, hat.texBytes);
    d->nVtx = d->nNrm = hat.vtx;
    d->shift = hat.shift;
    d->nParts = 1;
    d->nTex = hat.textures;
    d->version = 0x20010801;  // no blend and flip tables

    // each part: its header, then its strips
    d->displist_num = hat.parts;
    d->pParts = (cPolyHeader*) (void*) (uintptr_t) at;
    for (int i = 0; i < hat.parts; i++) {
        cPolyHeader h;
        memset(&h, 0, sizeof(h));
        h.material_tex = (u8) hat.part[i].tex;
        if (hat.part[i].alpha >= 0) {
            h.flag = 4;
            h.alpha_tex = (u8) hat.part[i].alpha;
        }
        h.specular_tex = 0xFF;
        h.alpha_omit = 0x60;
        h.buff_size = hat.part[i].bytes;
        h.nPoly = hat.part[i].tris;
        put(&at, &h, sizeof(h));
        put(&at, (const unsigned char*) hat.dl + hat.part[i].ofs, hat.part[i].bytes);
    }

    for (int i = 0; i < hat.textures; i++) {
        setTexture(&p->tex[i], hat.texture[i], put(&at, hat.texture[i].data, hat.texture[i].bytes));
        p->desc[i].textureHeader = &p->tex[i];
    }
    p->pal.version = 0x0020AF30;
    p->pal.numDescriptors = hat.textures;
    p->pal.descriptorArray = p->desc;

    new (info) cModelInfo();
    info->model_addr = d;
    info->tpl_addr = &p->pal;
    info->pList = 0;
    info->be_flag = 9;  // in use, drawn
    p->magic = kMagic;
    re4_log("%s: %u bytes at %08x", hat.name, at - hat.place, hat.place);
    return info;
}

extern "C" {

// From the app (potato.cpp, the options' bit 7): all Christmas effects together
void re4_santa_hat_set(int on)
{
    if (gWanted != (on != 0)) {
        gWanted = on != 0;
        re4_log("christmas effects: %s", gWanted ? "on" : "off");
    }
}

// The other Christmas effects (snow.cpp) ask here
int re4_christmas_on(void)
{
    return wanted();
}

// The model info commonModelTrans draws after the model's own ones (patch 0285), 0: none.
cModelInfo* re4_santa_hat(cModel* m)
{
    if (!wanted() || m == 0 || pG == 0) {
        return 0;
    }
    if (m != pPL) {
        if (m->nParts <= kHeadPart) {
            return 0;
        }
        return eventLeon(m) ? re4_hat_build(kHat) : re4_elf_hat(m);
    }
    if (pG->pl_type != 0 || pPL->Body == 0 || !drawn(pPL->Body->m_pFace) || m->nParts <= kHeadPart) {
        return 0;
    }
    return re4_hat_build(kHat);
}

}  // extern "C"
