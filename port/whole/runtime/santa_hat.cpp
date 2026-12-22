// The Christmas hat (after 1.3.8, wish and decision of the project owner, 22.12.2026: "Ja, baue eine eigene Mütze. Sie soll
// aber vorerst nur am 24. , 25, und 26. Dezember automatisch auf Leons Kopf sein. In der Debug Version soll sie vorerst
// immer zu sehen sein."), compiled with the game's flags into libre4_main; patch 0285 asks it.
//
// The model and its textures are the port's own (santa_hat.inc, made by port/tools/santa_hat.py from formulas; nothing of
// the game). The app decides the day (SantaHat.java) and says it with the options' bit 7 (potato.cpp); there is no
// switch in the menu.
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
// not drawn. The hat needs MEM1 like all that GX and the game's pointer checks read; its place is in the cheats' part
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

#include <new>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

extern "C" void re4_log(const char* fmt, ...);

namespace {

#include "santa_hat.inc"

const int kHeadPart = 4;           // the head's joint (as pl_dmg.cpp's getPartsPtr(4))
const u32 kPlace = RE4_MEM1_CHEAT_ADDR + 0x118000u;
const u32 kPlaceEnd = RE4_MEM1_CHEAT_ADDR + 0x200000u;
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
alignas(16) unsigned char gInfoMem[sizeof(cModelInfo)];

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

void setTexture(TEXHeader* t, int w, int h, u32 format, void* data)
{
    memset(t, 0, sizeof(*t));
    t->width = (u16) w;
    t->height = (u16) h;
    t->format = format;
    t->data = data;
    t->wrapS = 0;      // clamp: the atlas' halves do not meet
    t->wrapT = 0;
    t->minFilter = 1;  // linear, one level
    t->magFilter = 1;
}

// The model in MEM1; made again when the place was cleared (a restart of the game).
cModelInfo* build()
{
    Place* p = (Place*) (uintptr_t) kPlace;
    cModelInfo* info = (cModelInfo*) (void*) (uintptr_t) align32(kPlace + sizeof(Place));

    if (p->magic == kMagic) {
        return info;
    }
    memset(p, 0, sizeof(*p));
    u32 at = align32((u32) (uintptr_t) info + sizeof(cModelInfo));

    cModelData* d = &p->data;
    d->pHead = &p->head;
    p->head.partsNo = kHeadPart;
    p->head.parentNo = 0xFF;
    d->vtxOrig = put(&at, kHatPos, sizeof(kHatPos));
    d->nrmOrig = put(&at, kHatNrm, sizeof(kHatNrm));
    d->pTex = put(&at, kHatTex, sizeof(kHatTex));
    d->nVtx = d->nNrm = kHatVtx;
    d->shift = kHatShift;
    d->nParts = 1;
    d->nTex = 2;
    d->version = 0x20010801;  // no blend and flip tables

    // each part: its header, then its strips
    const int parts = (int) (sizeof(kHatPart) / sizeof(kHatPart[0]));
    d->displist_num = parts;
    d->pParts = (cPolyHeader*) (void*) (uintptr_t) at;
    for (int i = 0; i < parts; i++) {
        cPolyHeader h;
        memset(&h, 0, sizeof(h));
        h.material_tex = (u8) kHatPart[i].tex;
        if (kHatPart[i].alpha >= 0) {
            h.flag = 4;
            h.alpha_tex = (u8) kHatPart[i].alpha;
        }
        h.specular_tex = 0xFF;
        h.alpha_omit = 0x60;
        h.buff_size = kHatPart[i].bytes;
        h.nPoly = kHatPart[i].tris;
        put(&at, &h, sizeof(h));
        put(&at, kHatDl + kHatPart[i].ofs, kHatPart[i].bytes);
    }

    setTexture(&p->tex[0], kHatTexAW, kHatTexAH, 14, put(&at, kHatTexA, sizeof(kHatTexA)));  // CMPR
    setTexture(&p->tex[1], kHatTexBW, kHatTexBH, 5, put(&at, kHatTexB, sizeof(kHatTexB)));   // RGB5A3
    p->desc[0].textureHeader = &p->tex[0];
    p->desc[1].textureHeader = &p->tex[1];
    p->pal.version = 0x0020AF30;
    p->pal.numDescriptors = 2;
    p->pal.descriptorArray = p->desc;

    new (info) cModelInfo();
    info->model_addr = d;
    info->tpl_addr = &p->pal;
    info->pList = 0;
    info->be_flag = 9;  // in use, drawn
    p->magic = kMagic;
    re4_log("santa hat: %u bytes at %08x", at - kPlace, kPlace);
    return info;
}

static_assert(sizeof(cPolyHeader) == 0x20, "the strips start right behind their header");
static_assert(sizeof(Place) + sizeof(cModelInfo) + sizeof(kHatPos) + sizeof(kHatNrm) + sizeof(kHatTex) + sizeof(kHatDl) +
                      sizeof(kHatTexA) + sizeof(kHatTexB) + 0x400 < kPlaceEnd - kPlace,
              "the hat runs into Krauser's weapon buffer");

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

extern "C" {

// From the app (potato.cpp, the options' bit 7).
void re4_santa_hat_set(int on)
{
    if (gWanted != (on != 0)) {
        gWanted = on != 0;
        re4_log("santa hat: %s", gWanted ? "on" : "off");
    }
}

// The model info commonModelTrans draws after the model's own ones (patch 0285), 0: none.
cModelInfo* re4_santa_hat(cModel* m)
{
    if (!wanted() || m == 0 || pG == 0) {
        return 0;
    }
    if (m != pPL) {
        return m->nParts > kHeadPart && eventLeon(m) ? build() : 0;
    }
    if (pG->pl_type != 0 || pPL->Body == 0 || !drawn(pPL->Body->m_pFace) || m->nParts <= kHeadPart) {
        return 0;
    }
    return build();
}

}  // extern "C"
