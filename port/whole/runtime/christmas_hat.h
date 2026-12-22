// The Christmas hats' shared part: santa_hat.cpp (Leon, patch 0285) and elf_hat.cpp (the enemies).
#ifndef RE4_CHRISTMAS_HAT_H
#define RE4_CHRISTMAS_HAT_H

#include "types.h"
#include "model.h"

// One part of a hat: its texture, its alpha texture (-1: none) and its strips in the list
struct HatPart {
    int tex, alpha;
    unsigned ofs, bytes, tris;
};

struct HatTexture {
    int w, h;
    unsigned format;  // GX: 14 CMPR, 5 RGB5A3
    const void* data;
    unsigned bytes;
};

// What the generators (port/tools/santa_hat.py, elf_hat.py) made
struct HatModel {
    const char* name;
    unsigned place, placeEnd;  // where it lies in MEM1
    int shift, vtx;
    const void *pos, *nrm, *tex, *dl;
    unsigned posBytes, nrmBytes, texBytes;
    const HatPart* part;
    int parts;
    HatTexture texture[2];
    int textures;
};

// The model info that draws the hat rigidly on the head's joint; built on the first call and again after MEM1 was cleared.
cModelInfo* re4_hat_build(const HatModel& hat);

// elf_hat.cpp: the info of the hat this model wears, 0: none
cModelInfo* re4_elf_hat(cModel* m);

const int kHeadPart = 4;  // the head's joint (as pl_dmg.cpp's getPartsPtr(4)), the Ganados' too

#endif
