// The GX renderer of the core mode: executes the chunks the game core's
// emulated graphics processor decodes (port/whole/runtime/re4_gx_frame.h)
// with GLES 3.0. Plan: port/docs/gx-plan.md, step G3.
//
// It keeps the register state the chunks change (BP, XF, the palette part of
// TMEM), draws into its own embedded frame buffer (EFB, 640x528 like the
// GameCube's, colour and depth), turns EFB copies into textures (GXCopyTex)
// and display copies into the picture to show (GXCopyDisp, the XFB). Shaders
// are generated from the state that shapes them (vertex: XF transform,
// lighting channels, texture coordinate generation; fragment: TEV stages,
// alpha test, fog) and cached.
//
// Orientation: the EFB keeps GameCube rows (row 0 = top) at GL row 0, so
// copies, scissor and viewport need no flips; a display shows the XFB upside
// down in GL terms (Present flips it).
#pragma once

#include <GLES3/gl3.h>

#include <cstdint>
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct Re4GxChunk;

namespace re4gx {

struct GxStats {
  unsigned chunks = 0, draws = 0, triangles = 0;
  unsigned programs = 0;         // shaders built
  unsigned programsLoaded = 0;   // of them taken from the program cache
  unsigned programsAhead = 0;    // of them made before their first draw (Prewarm)
  unsigned pipelinesAhead = 0;   // Vulkan: pipelines of the app's list made on a thread of their own (AheadThread)
  unsigned textures = 0;         // textures decoded
  unsigned textureCopies = 0;    // EFB copies to a texture
  unsigned displayCopies = 0;    // EFB copies to the XFB
  unsigned heldCopies = 0;       // of them not shown: the VI kept the picture before (RE4_GX_CHUNK_HOLD)
  unsigned skippedChunks = 0;    // chunks run without drawing (Frame skip): state and textures only
  unsigned fxaaPasses = 0;       // display copies smoothed by FXAA
  unsigned sharpenPasses = 0;    // display copies sharpened (SetSharpen)
  unsigned colourPasses = 0;     // display copies graded (SetColour)
  unsigned crtPasses = 0;        // display copies made into the CRT's lines and glow (SetCrt)
  unsigned edgePasses = 0;       // (1.3.3) pictures shown with mirrored side edges (SetSideEdges)
  unsigned bloomPasses = 0;      // pictures whose scene's bright parts glow (SetBloom)
  unsigned shadowPasses = 0;     // pictures with the real-time shadows (SetShadows)
  unsigned shadowTriangles = 0;  // the casters' triangles of the last of them (figures and objects)
  unsigned depthSnapshots = 0;   // depth maps taken for the game's GXPeekZ (BP 0x5B, the core's marker)
  unsigned depthDelivered = 0;   // of them handed to the core
  unsigned handedCopies = 0;     // EFB copies the renderer before handed over (HandOverCopies)
  unsigned limitedCopies = 0;    // texture copies that repeat the last drawn row below the picture (letterbox)
  unsigned resets = 0;
  unsigned rescales = 0;          // EFB scale changed while running (Rescale: Auto in the app menu)
  unsigned missingTextures = 0;  // bound keys the renderer did not have
  // the player's HD texture pack (SetTexturePack): uploads looked up, replaced, without a replacement, left out
  // for the budget, not readable from the file; the replacements' bytes on the GPU now
  unsigned hdLookups = 0, hdTextures = 0, hdMisses = 0, hdOverBudget = 0, hdReadErrors = 0;
  std::size_t hdBytesNow = 0;
  // mipmaps for the game's textures without (1.1.0, gx_mips.h): textures given levels, of them cut-outs, the made
  // levels' bytes, the time it took (microseconds, summed), uploads left without (new texels at the same place soon
  // again: a movie's frames)
  unsigned mipTextures = 0, mipCutouts = 0, mipSkippedDynamic = 0;
  unsigned wideLineCopies = 0;  // lines drawn again for a GPU without wide lines (GxCore::WideLineCopies, 1.1.0)
  std::size_t mipBytes = 0;
  std::uint64_t mipUs = 0;
  // time in UploadHd: the key and lookup, reading the file, the GPU upload (microseconds, summed)
  std::uint64_t hdKeyUs = 0, hdReadUs = 0, hdUploadUs = 0;
  // T4 (0.99.18), the reads in the background: asked for, put in place of the game's texture, dropped (the texture or
  // the pack went first); waiting now; the loader thread's reading (not the render thread's) and the longest wait
  // from the request to the replacement on the screen (microseconds)
  unsigned hdQueued = 0, hdSwapped = 0, hdStale = 0;
  std::size_t hdWaitingNow = 0;
  std::uint64_t hdLoaderReadUs = 0, hdWaitMaxUs = 0;
  // "Sharper menu text" (1.0.0, SetWordSharpen): menu words asked for, put in place of the game's picture, dropped
  // (sent again or gone first), left as they were for the budget; waiting now; their bytes on the GPU now; the
  // sharpening's time (on its thread, or here with RE4_WORD_SHARPEN_SYNC=1; microseconds, summed)
  unsigned wordsQueued = 0, wordsSharpened = 0, wordsStale = 0, wordsOverBudget = 0;
  std::size_t wordsWaitingNow = 0, wordBytesNow = 0;
  std::uint64_t wordSharpenUs = 0;
  // 0.99.14: the render thread's loading (microseconds, summed): HD textures (UploadHd), shader programs (GL) and
  // shaders and pipelines (Vulkan) made on it. "Dynamic" (gx_auto_level.h) does not judge a window with much of it:
  // pictures late while it loads are not the resolution's doing
  std::uint64_t loadUs = 0;
  unsigned shaderErrors = 0;
  unsigned programsLive = 0;     // programs kept now (at most 3000, RE4_GX_MAX_PROGRAMS)
  unsigned programsDeleted = 0;  // programs deleted that went longest unused (EvictPrograms)
  unsigned dstAlphaApprox = 0;   // draws whose constant destination alpha is not 0 and not exact
  unsigned autofocus = 0;        // blur passes of the gameplay autofocus (BP 0x5A, the core's marker)
  unsigned efbRestores = 0;      // MSAA on the tiles: the EFB drawn back after a pass ended (GPU step d2)
  // GL work per draw (what costs driver time): uniform block uploads and their
  // bytes, program switches, texture and sampler binds, render state changes,
  // vertex attribute setups
  unsigned uniformSame = 0;  // XF parts written again with the values already sent: not uploaded
  unsigned uniformUploads = 0, uniformBytes = 0, programSwitches = 0, textureBinds = 0, stateChanges = 0,
           attributeSetups = 0;
  unsigned streamWaits = 0;  // the uniform stream waited for the GPU before reusing a quarter
  // draws that needed no GL change after the draw before them in the same chunk (same program, textures,
  // samplers, state, attribute setup, uniforms, primitive, no copy between): one draw call could take
  // them together; and those that differed only in uploaded uniforms (the matrices or colours). A
  // measurement for merging draw calls (tester's proposal 30.10.2026), not used for drawing
  unsigned mergeSame = 0, mergeUniform = 0;
  unsigned mergeMatrixOnly = 0;  // of mergeUniform: only the vertex side (XF: matrices, lights) changed
  // merged draw calls (RE4_GX_MERGE=1, SetMerge): the calls that drew several draws, and those draws
  // (GL draw calls: draws - mergeTaken + mergeBatches)
  unsigned mergeBatches = 0, mergeTaken = 0;
  // Measurement of the EFB copies (a user's proposal 31.10.2026, "Deferred EFB Copies"): copies to a texture read
  // as a texture at least once, drawn over before anyone read them, their texels at the EFB scale by size (the
  // whole picture w >= 500, half size, depth, smaller), and the render thread's time for them
  // (RE4_GX_COPY_TIME=1: glFinish before and after each copy, so it is the GPU's time too; a measurement only)
  unsigned copyRead = 0, copyOverwrittenUnread = 0;
  // (and, as kinds of their own, the display copy with its FXAA and the gameplay autofocus: the other big
  // parts of the BP time)
  enum { kCopyFull, kCopyHalf, kCopyDepth, kCopySmall, kCopyDisplay, kCopyFocus, kCopyKinds };
  unsigned copyCount[kCopyKinds] = {};
  unsigned long long copyTexels[kCopyKinds] = {}, copyNs[kCopyKinds] = {};
  // Why merged runs end (RE4_GX_MERGE=1; a user's question 31.10.2026: r11d merges 89 draws, r11b 833). In
  // MergePlan, why a draw does not join the chain before it: an op between them (EFB copy / autofocus / depth
  // marker, a texture with texels or a copy, another op such as CP or a clear), another layout, stride or
  // primitive, vertices not after the chain's, indices past u16; while drawing, why a run stops: the slots are
  // full, the chain ends, no merged program yet, or the ops between change a BP register (a copy or marker, a
  // TEV colour, another register's value), an XF value, a bound texture, or another op
  enum { kPlanCopyMark, kPlanTexture, kPlanTextureCopy, kPlanOtherOp, kPlanLayout, kPlanStride, kPlanPrimitive, kPlanVertices,
         kPlanIndices, kPlanKinds };
  unsigned mergePlanBreak[kPlanKinds] = {};
  // (an XF write by where: the post-transform texture matrices 0x500-0x5FF, the lights 0x600-0x7FF, the
  // registers 0x1000-0x1057, else the other memory)
  enum { kRunSlots, kRunChainEnd, kRunNoProgram, kRunBpMark, kRunTevColour, kRunBpValue, kRunXf, kRunXfPost,
         kRunXfLight, kRunXfReg, kRunTexture, kRunOtherOp, kRunKinds };
  unsigned mergeRunBreak[kRunKinds] = {};
  // the uniform stream moved on to its next quarter: in all, and inside a chunk (a chunk larger
  // than the room left; between chunks otherwise, gx_gl.cpp)
  unsigned streamSwitches = 0, streamSplits = 0;
  // the vertex ring (GxOptions::vertexRing): chunks whose vertices and indices went into it, waits for the GPU
  // before a quarter was written again, and how often it grew for a larger chunk
  unsigned ringChunks = 0, ringWaits = 0, ringGrows = 0;
  // the render thread's time in Run by kind of work (ns, steady clock; every Run): which part is the
  // driver's (the draw calls, uniform blocks, binds, state) and which the renderer's own (Testers'
  // logs 28.10.2026: 29.8 ms of processor time for 862 draws on a Mali-G52, 12 ms for 873 on an Adreno 642L)
  enum { kSplitDraw, kSplitUniform, kSplitBind, kSplitState, kSplitProgram, kSplitTexture, kSplitBp, kSplitXf,
         kSplitVertices, kSplitRest, kSplitKinds };
  unsigned long long splitNs[kSplitKinds] = {};
  // GPU time of the chunks (EXT_disjoint_timer_query; 0 when the driver has none); since 0.99.14 Vulkan's too (the
  // timestamps of each frame's work, a picture's, ReadGpuTime), for "Dynamic" (gx_auto_level.h)
  unsigned long long gpuMicros = 0;
  unsigned gpuTimed = 0;
  // the pictures put on the screen (Present, once per display refresh) and their GPU time
  unsigned presents = 0;
  unsigned long long presentMicros = 0;
  unsigned presentTimed = 0;
  // how far the GPU is behind, without its timer: a fence after every chunk; after the next
  // chunk the fences it has not reached are chunks it still works on. Summed over the checks,
  // and how many checks found 0, 1, ... 8 behind (8: kFences of gx_gl.cpp, or more)
  unsigned long long behindSum = 0;
  unsigned behindChecks = 0;
  unsigned behindCount[9] = {};
  // in-between pictures (60 FPS, Interpolate): shown, refused as a cut; their perspective draws,
  // of them matched to a draw of the picture before, and draws with blended vertices
  unsigned interpPictures = 0, interpCuts = 0, interpDraws = 0, interpMatched = 0, interpVertexBlends = 0;
  // (60fps-plan.md S0-S3) draws of the in-between pass by kind (0 particles, 1 figures, 2 room and
  // other 3D, 3 2D) and of them without a counterpart; draws found by their object (owner tags), of
  // them a slot the game used anew; texture matrices blended, left out as a jump over the edge; TEV
  // colours and light colours blended
  unsigned interpKind[4] = {}, interpKindUnmatched[4] = {};
  unsigned interpOwned = 0, interpOwnedNew = 0, interpTexBlends = 0, interpTexWraps = 0, interpTevBlends = 0,
           interpLightBlends = 0, interpIndBlends = 0, interpOwnedRecount = 0;
  // draws lit as in the next picture: by other lights than before, or by one that flashes (an explosion)
  unsigned interpLightsNext = 0;
  // draws without a counterpart moved by the camera's move instead (BlendByCamera)
  unsigned interpCameraMoved = 0;
  // one-frame effects the game makes anew each picture (the laser sight), matched to the one of their id before
  unsigned interpOneFrame = 0;
  // particles found by their object that jumped (GxCore::Jumped: weather particles wrapping around the camera),
  // drawn as new ones
  unsigned interpOwnedJumps = 0;
  // axes of turned matrices given their blended length back (GxCore::BlendDraw, 1.3.6)
  unsigned interpAxisKept = 0;
  // (interpOwnedRecount: draws of objects that drew another number of quads than in the picture before:
  // matched the old way, not by "n-th draw")
};

// Picture options of the app's menu (M11), applied by Init: multisampling of
// the EFB (resolved before every copy out of it) and anisotropic filtering of
// the game's mipmapped, linearly filtered textures. Init keeps what the device
// can do (Samples(), Anisotropy()).
struct GxOptions {
  int samples = 1;          // 1 (off), 2, 4
  float anisotropy = 1.0f;  // 1 (off) .. 16
  // the GPU may forget what a copy's target, the blur and the focus of the autofocus held before
  // they are drawn over completely (glInvalidateFramebuffer, GPU step b, 19.10.2026); poison
  // (tests, RE4_GX_INVALIDATE_POISON=1 in gx_chunk_render): they are painted magenta instead, so
  // a picture that still needed the old content shows it
  bool invalidate = false;  // on the Retroid it saved nothing, at scale 3 alone it cost about 7 %
  bool poison = false;
  // MSAA on the tiles (GPU step d, 19.10.2026; d2 since 19.10.2026): the EFB's own textures take
  // the samples (EXT_multisampled_render_to_texture2); off, or without the extension: separate
  // multisampled buffers, resolved with a blit before every copy. The extension leaves the
  // samples undefined after a pass ends (the Retroid's Adreno 650 kept the colour, lost the depth:
  // Leon's hair, fog, whole objects missing), so d2 draws the EFB back itself at the start of
  // every new pass, from a second set of textures. Off: with d2 too the Retroid lost Leon's hair
  // and parts of textures although its self-test passed (decision of the project owner,
  // 19.10.2026: MSAA in own buffers)
  bool tiledMsaa = false;
  // tests (RE4_GX_LOSE_TILES in gx_chunk_render): 1, every new pass on the tiles starts with
  // magenta and depth 0 before the EFB is drawn back, as a GPU that loses everything would; 2,
  // besides, the resolved depth never reaches the texture (0 there), as the Adreno 650 seems to do:
  // the self-test at Init finds it and takes own buffers
  int loseTiles = 0;
  // the depth of field's blur at half the resolution, mixed into the picture at the full one
  // (GPU step e, 19.10.2026); off: the blur and the copy back at the full resolution
  bool halfDof = true;
  // MSAA: the shaders' texture coordinates and colours at a sample the triangle covers
  // (centroid), not at the pixel's centre. At the edge of a thin cut-out (branches: an alpha
  // test) the centre can lie outside the triangle; its coordinate then points past the cut-out
  // and the alpha test drops or keeps the edge from picture to picture (the Retroid, 20.10.2026:
  // thin branches flickered with 2x and 4x MSAA only). Without MSAA it changes nothing
  bool centroid = true;
  // MSAA in own buffers: every resolve of the whole EFB, not only of the region a copy reads
  // (a test of the device replay)
  bool fullResolve = false;
  // the vertex ring (V0b of port/docs/vulkan-plan.md, 31.10.2026): every chunk's vertices and indices are
  // copied into two buffers mapped once for good (EXT_buffer_storage), a quarter at a time with a fence,
  // as the uniform stream does, instead of a new buffer per chunk (glBufferData). The Galaxy S10e's Mali-G76
  // spent 5.9 ms a picture on the vertex buffers (the Retroid ~1 ms). Without the extension, or with
  // RE4_GX_VERTEX_RING=0 / RE4_GX_PERSISTENT=0: as before. Off by default since 0.96.7: a switch in the app
  // menu, Performance, Experimental (wish of the project owner, 01.11.2026: the Mali tester's vertex upload
  // 20-35 % cheaper, no more pictures a second)
  bool vertexRing = false;
};

// The graphics API a renderer draws with (port/docs/vulkan-bauplan.md): GLES 3 (the default and the fallback) or
// Vulkan (the menu's choice; GLES stays the default, port/docs/vulkan-bauplan.md).
enum class GxApi { kGl, kVulkan };

struct GxCore;
class TexPack;

// Something the app draws over the presented picture (the minimap; GLES draws it itself, the Vulkan renderer in
// its Present): vertices x y r g b a in a square's clip space (y up), drawn as `parts` in their order (triangles or
// lines), the square at x, y (screen pixels from the bottom left, as GL's viewport), size pixels wide and high.
struct GxOverlay {
  struct Part {
    bool lines;
    int first, count;
  };
  std::vector<float> verts;
  std::vector<Part> parts;
  int x = 0, y = 0, size = 0;
  float lineWidth = 1.0f;
};

// A picture the screen showed (Vulkan's VK_GOOGLE_display_timing, 1.1.0): the number its present gave it, when it was
// shown (ns, CLOCK_MONOTONIC as the display's vsyncs), the earliest it could have been, and how much earlier than
// needed it was ready (the swapchain's estimate; all 0: not known).
struct GxShownPicture {
  std::uint32_t id = 0;
  long long actual = 0, earliest = 0, margin = 0;
};
// Called by the Vulkan renderer right before each present to the screen, on the render thread: `id` the number this
// present gets, `shown` the pictures shown since the last call (`count` of them), `refresh` the screen's refresh
// period (ns, 0: not known), `swapchain` counts the swapchains made (a new one: the old numbers are gone). Returns
// the time the picture should be shown at (ns, CLOCK_MONOTONIC), 0: as soon as possible (the next free vsync).
// (1.2.8) INT64_MIN: as soon as possible too, and the window's time back to "none" (NATIVE_WINDOW_TIMESTAMP_AUTO;
// Android keeps the last time asked for every later picture, picture_cadence.h PresentStamp).
using GxPresentHook = long long (*)(void *user, std::uint32_t id, const GxShownPicture *shown, int count,
                                    long long refresh, unsigned swapchain);

class GxRenderer {
public:
  explicit GxRenderer(GxApi api = GxApi::kGl);
  ~GxRenderer();
  GxApi Api() const { return api_; }
  GxRenderer(const GxRenderer &) = delete;
  GxRenderer &operator=(const GxRenderer &) = delete;

  // Creates the GL objects (a GLES 3.0 context is current). `scale`: EFB
  // resolution multiple (1 = the GameCube's 640x528).
  bool Init(int scale, std::string *error);
  // The same in halves of the GameCube's resolution (2: 1x, 3: 1.5x ... 8: 4x).
  bool InitHalves(int halves, std::string *error);
  // Between two Runs: the EFB at another scale (the app menu's Auto follows the GPU). The EFB,
  // its MSAA buffers, the autofocus's buffers, the display copy and every EFB copy anew at the new
  // size (the copies and the display copy drawn over, scaled); programs, textures and the GX state
  // stay. The EFB starts cleared, as after a display copy.
  void Rescale(int scale);
  void RescaleHalves(int halves);
  // Another renderer replaces this one (new picture options, the same GL context): this one's EFB
  // copies go over to `to` (after its Init), at `to`'s scale. The game copies some pictures once (a
  // room's start) and reads them on: a new renderer without them drew those textures white until
  // the next room (Retroid 26.10.2026: 306 missing after three changes of the resolution in r223).
  void HandOverCopies(GxRenderer &to);
  // Before Init: the picture options (default: none).
  void SetOptions(const GxOptions &options);
  // After Init: the multisampling and the filtering in use.
  int Samples() const;
  float Anisotropy() const;
  // After Init: the strongest filtering the device can (1.1.3; Anisotropy() is the level chosen, at most this)
  float MaxAnisotropy() const;
  // the copy targets are forgotten before they are drawn over (GxOptions::invalidate)
  bool Invalidates() const;
  // the samples live in the GPU's tile memory (GxOptions::tiledMsaa and the device can)
  bool TiledMsaa() const;
  // the depth of field's blur at half the resolution (GxOptions::halfDof)
  bool HalfDof() const;
  // What the device can do (a GLES 3.0 context is current): the most EFB
  // samples and the strongest anisotropic filtering (1: none).
  static void Limits(int *maxSamples, float *maxAnisotropy);
  // Runs one chunk (in sequence order).
  void Run(const Re4GxChunk &chunk);
  // The depth of the picture for the game's GXPeekZ (the glow of a torch or the merchant's fire hides
  // itself behind a wall by reading the depth at points around it; Dolphin, a GameCube: hidden; before
  // 26.10.2026 the port answered "far" and the glow shone through walls). The core marks the chunk
  // that peeks (BP 0x5B); at that chunk's display copy the depth of the picture goes, at half the
  // resolution (kDepthWidth x kDepthHeight cells, row 0 = the EFB's row 0, GX's 24-bit values), to the
  // sink: a frame later, once the GPU is through (a fence, no stall), with the marker's value (the
  // core's number of the picture, by which it judges the map's age). The sink runs on the thread that
  // calls Run. None: no snapshots.
  static constexpr int kDepthWidth = 320, kDepthHeight = 264;
  using DepthSink = std::function<void(const std::uint32_t *cells, std::uint32_t serial)>;
  void SetDepthSink(DepthSink sink);
  // FXAA (the app menu, 26.10.2026): while on, every display copy goes through one more pass, an edge
  // smoothing of the finished picture (FXAA 3.x, luma edges, a few taps) into a texture of its own, and
  // Xfb() and Present show that. Works with or without MSAA and at any resolution; takes effect with
  // the next display copy. Costs one pass over the XFB per picture (the in-between pictures too).
  void SetFxaa(bool on);
  // Sharpen (wish of the project owner, 08.11.2026; 0 off, 1 light, 2 strong): while on, every display copy goes
  // through one more pass after FXAA (before the PSone demake's), a contrast-adaptive sharpening of the finished
  // picture at the game's resolution (five reads a texel; the rows outside the shown ones are copied as they are)
  // into a texture of its own, and Xfb() and Present show that: the 16:9 formats show 336 of the 448 rows enlarged
  // to the screen's height, which blurs the textures. Not for a movie's pictures (RE4_GX_CHUNK_MOVIE). Takes
  // effect with the next display copy; costs one pass over the XFB per picture (the in-between pictures too).
  void SetSharpen(int level);
  // the upscaler (1.1.0, gx_upscale.h): 0 off, 1 SGSR, 2 FSR (EASU + RCAS)
  void SetUpscaler(int kind);
  // "Sharper menu text" (1.0.0, decision of the project owner, 16.11.2026; word_sharpen.h): while on, the menus'
  // word pictures (tex_pack_words.h) are enlarged 2x (small ones 4x from 3x on) with a contour snap on a thread of
  // their own and shown in place of the game's own picture once ready; nothing below 1.5x or in the PSone demake.
  // Switching drops the textures (the game core sends them again). Off (the default here): as before.
  void SetWordSharpen(bool on);
  // Original TV filter (wish of the project owner, 01.11.2026): the display copies take the vertical
  // taps of the game's copy filter (GXSetCopyFilter, BP 0x53/0x54: the line above, the line, the line
  // below; the deflicker filter of the TV picture) one original line apart at any resolution, as the
  // GameCube blurs its picture for the TV. Off: the picture stays sharp (the taps' sum only, the
  // brightness option). Takes effect with the next display copy.
  void SetTvFilter(bool on);
  // "Save bandwidth (Vulkan)": fewer loads and stores of the EFB on a tiling GPU (gx_vk.cpp); GL: nothing
  void SetBandwidthSave(bool on);
  // PSone demake (wish of the project owner, 02.11.2026): the 3D draws as a PlayStation drew them, corners on a
  // 320-wide grid (the polygons wobble), textures without perspective correction and without filtering; then a
  // last pass over every display copy (after FXAA): one colour per cell of a 320 x 224 grid in 15-bit colour
  // with the PlayStation's 4 x 4 dither. Takes effect with the next draws (new programs, made once).
  void SetPsx(bool on);
  // CRT (wish of the project owner, 11.11.2026; 0 off, 1 light, 2 strong): the picture as a tube TV showed it. After
  // each display copy (after the colour) two small passes, its game lines with the colour of a composite signal bled
  // sideways (one row a line, at most 1280 wide) and the glow of its bright parts (a quarter each way); Present then
  // draws the box from them: a curved glass with rounded corners and darker edges, each game line a beam with dark
  // gaps between (fading out below three screen pixels a line), the glow, with "Strong" a shadow mask. Only what
  // the game draws: the touch controls, the app's menu and its overlays (minimap, FPS) stay as they are. Takes
  // effect with the next display copy.
  void SetCrt(int level);
  // Colour (wish of the project owner, 11.11.2026): mode 0 off, 1 "Warm film" (browns and golds stronger), 2
  // "Survival horror" (pale colours, harder contrast); level 1 light (half), 2 strong. One pass over every display
  // copy after the PSone demake's, into a texture of its own that Xfb() and Present show. Movies too.
  void SetColour(int mode, int level);
  // (1.3.0) Blood Mist, the game's fog turned blood red: 0 off, 1 light, 2 strong (GxCore::fogTint). Every
  // fog shader has it (a uniform, no shaders of its own): switching costs nothing.
  void SetFogTint(int level);
  // (1.3.9) Grim Mist: the room and the game's fog grey and dark, figures, items, fire, blood and the HUD in their
  // colours; 0 off, 1 light, 2 strong (GxCore::grimMist). By draw, in the draws' own shaders (uniforms): no pass of
  // its own.
  void SetGrimMist(int level);
  // Lens flares (wish of the project owner, 04.11.2026; off by default): a small, faint glow and streak around
  // what the game draws as light (additive 3D effects: flames, candles, lamp glows), drawn after the scene's
  // last 3D draw (under the HUD), only where the source is not hidden in the EFB depth, faded in and out over
  // a few pictures. Takes effect with the next chunk.
  void SetFlares(bool on);
  // With the lens flares on: the soft glow and fine star at each light too (true, the default: the menu's "Halos +
  // lens flares"), or only the coloured ghosts towards the picture's centre (false: "Lens flares"; 0.99.6).
  void SetFlareHalos(bool on);
  // Bloom (0.99.13, the project owner: "Ja, einbauen"; 0 off, the default, 1 light, 2 strong): after the scene's
  // last 3D draw and before the HUD, its bright parts (above a threshold) glow softly over their surroundings (a
  // picture of one texel per 4 x 4 game pixels, blurred, added into the EFB); not where "Halos + lens flares" draw
  // their halo, not on the game's menu screens. Takes effect with the next chunk.
  void SetBloom(int level);
  // Real-time shadows (every build since 16.11.2026, until then debug builds only, decisions of the project owner;
  // port/docs/echtzeit-schatten-studie.md): 0 off (the default), 1 the figures, 2 the figures and the objects (the
  // owner tag's RE4_GX_OWNER_OBJECT: doors, crates, barrels, the windmill's blades, flags, ...). Where the game core
  // marks the place (RE4_GX_OP_SHADOW: in play, with the room's foot shadow light), they cast their shadows on the
  // scene. Off, nothing of it runs. Takes effect with the next chunk.
  void SetShadows(int level);
  // the menu's depth of field "Strong" (0.98.4): the gameplay autofocus blurs more and wider than "Light"
  void SetDofStrong(bool on);
  // the menu's depth of field "Static" (1.1.8): no autofocus, the focus a fixed distance from the camera (further when
  // the view zooms in)
  void SetDofStatic(bool on);
  // HD textures (port/docs/textur-lader-plan.md): the player's texture pack (null: none), the first of each
  // replacement's levels to load (0 "Sharpness: Full", 1 "Half"), the replacements' budget on the GPU. Another pack
  // or level drops every texture: TakeTexturesDropped then says once that the game core must send them again.
  // Never in the PSone demake (its look wants the game's own textures).
  void SetTexturePack(std::shared_ptr<const TexPack> pack, unsigned firstLevel, std::size_t budgetBytes);
  // The Mods page's "Costumes" and "Weapons" (1.0.0, decision of the project owner, 17.11.2026): the pack's groups
  // whose textures stay the game's own (TextureGroup bits of tex_pack.h; 0: the pack replaces all it has, as before).
  // A change while a pack is on drops every texture as another pack does (TakeTexturesDropped): at once, no restart.
  void SetTexturePackKeep(unsigned groups);
  bool TakeTexturesDropped();
  // The EFB rows the app shows (0..448 of the game's picture: all, or 56..392 in the 16:9 formats,
  // whose crop leaves the letterbox bars out). Full-width texture copies repeat the edge rows of the
  // shown part instead of reading the rows outside it (a distortion near the edge read the black bars:
  // black waves at the bottom of the intro and under water). Default: all rows. Any thread.
  void SetShownRows(int top, int bottom);
  // (1.3.3, the project owner's choice of 13.12.2026) "Side edges: Mirrored" of "Native": while on, Present fills the
  // strips beside a box narrower than the screen (the box in the screen's middle: the 16:9 box of a menu screen, a radio
  // call, a movie on a screen wider than 16:9) with the picture's own edge, mirrored at the box's side, soft and darker
  // towards the screen's edge (gx_fixed_shaders.h kEdgeFs); off (the default here): black, as before. A box as wide as
  // the screen has no strips. Any thread.
  void SetSideEdges(bool on);
  // "4:3 (exact)" (the app menu, 29.10.2026): the game computes its 3D picture for 4:3 but its
  // 512 x 448 picture showed 10:7 on a television; shown in a 4:3 box the 3D is exact and the flat
  // draws of the whole screen (HUD, menus, text) would be narrower. They are drawn `factor` wider
  // around the screen's centre (15/14 for that box; 1: as the game sends them). Any thread. Since
  // 0.99.10 the app passes 1 (the id system's boxes stayed narrower than the widened texts in them).
  void SetWiden(float factor);
  // Frame skip (the app menu, 26.10.2026). The renderer is behind when the core has finished two
  // chunks: `a` need not be drawn when `b` (the next one) is drawn at once. Skip runs `a` without its
  // draws and its display copy: the register and texture state the game builds on (BP, XF, palettes,
  // texture uploads and bindings) is applied, vertices are not uploaded, nothing is drawn, the EFB is
  // cleared as the display copy would. The game itself is not slowed down: the chunk is taken out of
  // the queue and the next one drawn in the same refresh.
  // CanSkip: false when `a` starts over, is held or black, marked, ends without a display copy, or
  // makes an EFB copy for a texture that `b` could still read (unless `b` copies to the same place
  // before its first draw: then `a`'s copy is never seen). With the in-between pictures on
  // (SetRecording) a skipped chunk gets none: Interpolate refuses until the next real Run.
  bool CanSkip(const Re4GxChunk &a, const Re4GxChunk &b) const;
  void Skip(const Re4GxChunk &a);
  // 60 FPS (experimental, decision of the project owner 22.10.2026): on, every Run notes how each
  // of its draws was drawn (the position and normal matrices, the projection) for Interpolate.
  void SetRecording(bool on);
  // Merged draw calls (an experiment for low-end phones, 30.10.2026; default off, RE4_GX_MERGE=1 at
  // Init or the app menu's switch under Performance, Experimental turns it on): draws in a row that differ only in the position, texture and normal matrices
  // (the XFM part) and their matrix indices go to the GPU as one draw call, up to kMergeSlots of
  // them (gx_gl_shader.h). Not while recording (60 FPS) and not without glDrawElementsBaseVertex.
  // Their programs are made by Prewarm (a refresh without a chunk), not while drawing: till then a
  // run draws one by one.
  void SetMerge(bool on);
  bool Merging() const;
  // The picture between `prev`, the chunk run last (the caller still holds it: its vertices), and
  // `next` at t (0 prev .. 1 next), into the XFB: `next` once more, every draw that matches one
  // of `prev` with its matrices (and changed vertices, the figures the game skins on the CPU)
  // blended. The renderer's state, EFB copies and the autofocus stay as after `prev`: Run(next)
  // follows as without it. False when it is no picture to show (a cut of the camera, a chunk that
  // starts over, held or black, nothing noted): run `next` at once.
  bool Interpolate(const Re4GxChunk &prev, const Re4GxChunk &next, float t);
  // The latest display copy: an RGBA8 texture, GameCube row 0 at GL row 0;
  // 0 before the first display copy.
  GLuint Xfb(unsigned *width, unsigned *height) const;
  // The picture format "Native" (0.99.0): the latest display copy came from a chunk with RE4_GX_CHUNK_WIDE, its 3D
  // drawn for the screen's wider aspect (shown over the whole screen; else in the 16:9 box).
  bool XfbWide() const;
  // Draws the latest display copy into the current framebuffer's viewport
  // (x, y, w, h), upright; rows > 0: only XFB rows top .. top + rows - 1
  // (the letterbox cut off). False when there is none yet.
  bool Present(int x, int y, int w, int h, unsigned top = 0, unsigned rows = 0);
  // The latest display copy as shown (after FXAA, Sharpen and the PSone pass): RGBA8, row 0 the picture's top row,
  // *width x *height pixels at the EFB scale; false before the first display copy. For tests and screenshots, any
  // API (port/docs/vulkan-bauplan.md, E1).
  bool ReadXfb(std::vector<std::uint8_t> *rgba, unsigned *width, unsigned *height);
  // Present (x, y, w, h, top, rows as Present takes them: x, y from the bottom left) into a picture of screenW x
  // screenH pixels, black around it, read back as RGBA8 with row 0 at the top (gx_chunk_render's RE4_GX_SCREEN).
  bool ReadPresented(int screenW, int screenH, int x, int y, int w, int h, unsigned top, unsigned rows,
                     std::vector<std::uint8_t> *rgba);
  // The screen of a Vulkan renderer: the Android window (ANativeWindow*, the SurfaceView's; null when it went) and
  // its size in pixels (Present's rectangles count in it). GL draws into the current context's surface: ignored.
  void SetWindow(void *window, int width, int height);
  // The present times (1.1.0): true when the renderer can ask for each picture's time on the screen (Vulkan with
  // VK_GOOGLE_display_timing; OpenGL ES does it in the app, core_mode.cpp present::beforeSwap). `hook` is then called
  // before each present to the screen (null: none, each picture at the next free vsync).
  bool PresentTimes() const;
  void SetPresentHook(GxPresentHook hook, void *user);
  // Drawn over the picture at the next Present, once (the Vulkan renderer; GL ignores it, the app draws it itself).
  void SetOverlay(const GxOverlay &overlay);
  // "OpenGL ES 3.2 ..., Adreno (TM) 650" or "Vulkan 1.1.128 ..., driver ...": for the log and the error report.
  std::string ApiInfo() const;
  // The Vulkan renderer's line for the log since the last call (waits, submits, shaders and pipelines made); "" for GL.
  std::string TimingLine();
  // EFB colour texture (tests): GameCube coordinates times the scale.
  GLuint EfbColor() const;
  int Scale() const;   // whole multiples (1.5x: 1)
  int Halves() const;  // in halves (1.5x: 3)
  const GxStats &Stats() const;
  // True when draws use glDrawElementsBaseVertex (one attribute setup per layout).
  bool BaseVertex() const;
  // Keeps the linked shader programs in `folder` (it exists) and takes them
  // from there next time instead of compiling (the stutter of a new effect);
  // false when the driver has no program binaries (nothing is kept then).
  bool SetProgramCache(const std::string &folder);
  // The programs this device made before (the cache keeps their keys) and this renderer has not:
  // takes them from the cache, or links them anew when the sources or the driver changed, until
  // `budgetMs` is spent (at least one). The app calls it on display refreshes without a new chunk,
  // so a new effect does not stop the picture while its programs are made (Retroid report
  // 22.10.2026 23:42: a chunk of up to 435 ms in r10b while 61 programs were made). False when
  // none are left.
  bool Prewarm(double budgetMs);
  // The app's list of programs (a key list file, WriteProgramKeyList): Prewarm takes them too, for
  // the MSAA setting in use. Before the first Prewarm.
  void SetProgramList(const std::string &path);
  // The game's room (pG->room_id), each picture: Prewarm takes the programs this room drew with
  // before (<cache>/room-XXX.keys), not every program of the cache (01.11.2026).
  void SetRoom(unsigned room);
  // Frees the GL objects (context current).
  void Release();

private:
  GxApi api_;
  std::unique_ptr<GxCore> impl_;  // gx_core.h: the API's renderer
};

// Shader programs made ahead (decision of the project owner, 23.10.2026: a list in the app, so the
// first start makes them too). A key list file: "RE4L", the size of a key, the count, the keys
// (port/tools/gx_program_list.py merges the lists of error reports into the app's asset
// gx-programs.keys).
//
// The keys of the cache's key files into one list file (the error report): how many (0 when it
// could not be written).
unsigned WriteProgramKeyList(const std::string &cache, const std::string &path);

// What WarmProgramCache did.
struct GxWarmResult {
  unsigned keys = 0;    // different keys of the cache and the list, for the MSAA setting
  unsigned listed = 0;  // of them from the list
  unsigned linked = 0;  // linked now
  unsigned had = 0;     // with a binary for this driver already
  unsigned failed = 0;
  unsigned stale = 0;   // old files removed (other sources or driver)
  double ms = 0.0;
};

// On the calling thread, with a GL context of its own current (core_mode.cpp starts one below
// normal priority): every program of the key list `list` (may be missing) and of the cache's key
// files that has no binary for this driver yet is linked and kept in `cache`, for the MSAA setting
// `centroid` (GxOptions::centroid with MSAA), until `stop` is set; old files of the same keys go.
// GxRenderer::Prewarm then only loads binaries: no link on the render thread.
GxWarmResult WarmProgramCache(const std::string &cache, const std::string &list, std::uint32_t centroid,
                              const std::atomic<bool> *stop);
// true while a WarmProgramCache runs (Prewarm waits for its binaries)
bool ProgramCacheWarming();

// The renderer's and the core mode's log lines: to logcat under `tag` and, once SetLogCopy gave a
// place, also as "tag: text" there (core_mode.cpp: the core's log file; Android 10 and older give
// the app no logcat to record, the error report then has only that file).
void LogTo(const char *tag, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void SetLogCopy(void (*copy)(const char *line));

} // namespace re4gx
