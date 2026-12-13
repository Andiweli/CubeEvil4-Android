// The Vulkan renderer of the core mode (port/docs/vulkan-bauplan.md, E3): the GPU side of GxCore on Vulkan, next to
// GlRenderer (gx_gl.cpp). The GX emulation itself is GxCore's (gx_core.cpp); this file draws what it asks for.
//
// Frames: kFrames command buffers in flight, each with its own host-visible blocks (uniforms, vertices, texture
// uploads), descriptor pools and a list of objects to destroy once the GPU is through with it. A frame is submitted
// at Present (the app), and when the CPU reads a picture (tests, screenshots). New textures are copied in the
// frame's upload command buffer, which runs before its draws. The EFB is a colour and a depth image drawn in render
// passes that load what they held; an EFB copy ends the pass, reads the EFB as a texture into the copy's image and
// the next draw begins the pass again. The EFB's rows lie in memory as in GL (row 0 = the GameCube's row 0).
//
// Not yet (E4/E5): MSAA, copies read through a palette, the depth map for GXPeekZ, a change of the scale while
// running, FXAA, Sharpen, the PSone pass, the lens flares' pass, the autofocus, the pipeline cache on disk.
#include "gx_core.h"
#include "gx_fixed_shaders.h"
#include "gx_upscale.h"
#include "gx_vk_shader.h"
#include "vk_context.h"
#include "vk_memory.h"
#include "vk_shader.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <chrono>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <unistd.h>
#ifdef __linux__
#include <pthread.h>
#include <sys/resource.h>
#endif

#ifdef __ANDROID__
#include <android/native_window.h>
#endif

namespace re4gx {

namespace {

using namespace re4vk;

void VkLogLine(const char *line) { LogTo("RE4VK", "%s", line); }

constexpr int kFrames = 2;
constexpr VkDeviceSize kBlockBytes = VkDeviceSize(8) << 20;
constexpr std::uint32_t kTexSetsPerPool = 512;
// the driver's pipeline cache on disk at most (vk-pipelines.bin; 64 MB until 0.99.5: the app's pipeline list made ahead
// holds thousands of pipelines, a few KB each)
constexpr std::size_t kPipelineFileMost = std::size_t(192) << 20;

// the uniform blocks of the GX shaders in set 0 (gx_vk_shader.h) and their sizes
constexpr int kUboCount = 5;
constexpr VkDeviceSize kUboRange[kUboCount] = {
    VkDeviceSize(kXfPartRow[1] - kXfPartRow[0]) * 16,  // 0 XFM
    sizeof(PixelBlock),                                // 1 PX
    VkDeviceSize(kXfPartRow[2] - kXfPartRow[1]) * 16,  // 2 XFP
    VkDeviceSize(kXfPartRow[3] - kXfPartRow[2]) * 16,  // 3 XFL
    sizeof(MergeBlock),                                // 4 XFMM
};
// what a draw's uploads can take at most (DrawProgram keeps that much room in the frame's uniform block)
constexpr VkDeviceSize kDrawUniformsMost = 64 * 1024;

struct Image {
  VkImage image = VK_NULL_HANDLE;
  ImageHeap::Allocation memory;  // in the renderer's ImageHeap
  VkImageView view = VK_NULL_HANDLE;    // sampled (a depth image: its depth only)
  VkImageView attach = VK_NULL_HANDLE;  // as an attachment, when it differs (depth and stencil)
  VkFramebuffer fb = VK_NULL_HANDLE;    // the target of a copy pass (copies, the XFB) or of the screen pass
  VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
  VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
  unsigned width = 0, height = 0, levels = 1;
  VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
  bool poisonable = false;  // RE4_GX_VK_POISON (PoisonOn): made with TRANSFER_DST for the PC check's garbage
};

// RE4_GX_VK_POISON=1 (1.2.3, the PC check of a tiling GPU's undefined contents): what Vulkan leaves undefined (an
// image's first contents in reused memory, a pass's DONT_CARE load) is magenta here, the depth nearest (0), so a
// picture that shows magenta or holes read something never written. Lavapipe keeps old contents there, an Adreno
// shows its compressed blocks' garbage instead (the black boxes of a user's nubia, 1.2.2).
bool PoisonOn() {
  static const bool on = std::getenv("RE4_GX_VK_POISON") && *std::getenv("RE4_GX_VK_POISON") == '1';
  return on;
}

// A host-visible buffer filled from the start (one frame's uniforms, vertices, uploads).
struct Block {
  VkBuffer buffer = VK_NULL_HANDLE;
  VkDeviceMemory memory = VK_NULL_HANDLE;
  std::uint8_t *map = nullptr;
  VkDeviceSize size = 0, used = 0;
  VkDescriptorSet uboSet = VK_NULL_HANDLE;  // uniform blocks: set 0 on this buffer
};

struct Frame {
  VkCommandPool cmdPool = VK_NULL_HANDLE;
  VkCommandBuffer upload = VK_NULL_HANDLE, draw = VK_NULL_HANDLE;
  VkCommandBuffer screen = VK_NULL_HANDLE;  // the third buffer: the screen's commands of a split frame (SubmitWork)
  VkFence fence = VK_NULL_HANDLE;
  bool pending = false;  // submitted, its fence not waited for yet
  // the frame's work sent ahead of its screen's commands (SubmitWork): its own fence; `split`: from then on `draw`
  // records the screen's commands (the buffers swapped), `upload` is closed
  VkFence workFence = VK_NULL_HANDLE;
  bool workPending = false, split = false;
  std::uint64_t serial = 0;  // of the recording it holds (VkRenderer::serial)
  bool uploads = false;  // the upload command buffer has commands
  std::vector<Block> uniform, vertex, staging;
  std::vector<VkDescriptorPool> pools;  // combined image samplers (the GX textures, the fixed passes)
  std::size_t pool = 0;
  std::uint32_t poolSets = 0;
  std::unordered_map<std::uint64_t, VkDescriptorSet> texSets;
  std::vector<std::function<void()>> trash;  // destroyed once the GPU is through with the frame
  // the GPU time of the frame's work (0.99.9): timestamps at the beginning of `draw` and at the end of the work
  // (SubmitWork, else Submit), read once its fence was waited for (VkRenderer::ReadGpuTime)
  VkQueryPool gpuTime = VK_NULL_HANDLE;
  bool gpuTimeOpen = false, gpuTimeEnded = false;
  // a Run (a chunk or an in-between picture) was recorded into it (0.99.15): only then its time is a picture's (as GL's
  // chunk timer); a refresh without a new chunk (30 FPS: every second vsync) goes to the presents' time
  bool ran = false;
};

// The end of a render pass: what waits for its attachments (PassDependencies). Until 0.99.8 the vertex shaders
// of everything after it too; on a tiling GPU (Mali) the next pass's vertex shading and tiling then cannot begin
// before the last pass's fragments are done, every pass boundary empties the GPU (the rifle and rocket launcher
// scope's blur: 15 to 30 dependent passes a picture, 0.7 to 0.9 ms each on a Mali-G52 / G57, reports of
// 10.11.2026). Only the lens flares read a pass's result in a vertex shader (kFlareVs: the visibility); they wait
// with a barrier of their own (DrawFlares). RE4_GX_VK_VERTEX_WAIT=1: as before (the PC comparison).
bool VertexWait() {
  static const bool on = std::getenv("RE4_GX_VK_VERTEX_WAIT") && *std::getenv("RE4_GX_VK_VERTEX_WAIT") == '1';
  return on;
}

// RE4_GX_VK_NAN_CHECK=1 (the PC check, 1.2.6): a GX fragment shader paints its pixel magenta where a number it turns
// into an integer is not a number or infinite (the colours and texture coordinates from the vertex shader, the fog's
// depth): what a GPU makes of such a value is undefined, an Adreno could turn it black.
bool NanCheck() {
  static const bool on = std::getenv("RE4_GX_VK_NAN_CHECK") && *std::getenv("RE4_GX_VK_NAN_CHECK") == '1';
  return on;
}

// (1.2.7) The Adrenos whose fast depth test (LRZ) may outlive a render pass, so `lrzSafe` is needed there: every
// Adreno (vendor 0x5143) except the chip ids 6.1.x (Adreno 610, 612, 615, 616, 618, 619) and 6.3.x (630), which keep
// it within one pass (Mesa's turnip: no direction tracking on the GPU before the A650, no LRZ reuse between passes).
// Unsure chips keep the rule (its cost is speed only).
bool AdrenoLrzAcrossPasses(std::uint32_t vendor, std::uint32_t device) {
  if (vendor != 0x5143)
    return false;
  const std::uint32_t chip = device >> 16;
  return chip != 0x0601 && chip != 0x0603;
}

// A GX fragment shader for Vulkan; `depthOut`: it writes the depth it was given as its own (`lrzSafe`, the
// see-through draws on an Adreno). The depth test's result stays the same (with MSAA all samples of a pixel are then
// tested with the pixel's middle).
std::string GxFragmentGlsl(const ShaderKey &k, bool depthOut) {
  std::string fs = VulkanGlsl(GxFragmentShader(k), false);
  static const char kMain[] = "void main() {\n";
  if (NanCheck()) {
    std::string bad = "any(isnan(vColor0)) || any(isinf(vColor0)) || any(isnan(vColor1)) || any(isinf(vColor1))";
    for (unsigned i = 0; i < k.numTexGens; i++) {
      char t[320];
      std::snprintf(t, sizeof(t),
                    " || any(isnan(vTex%u)) || any(isinf(vTex%u)) || any(greaterThan(abs((vTex%u.z == 0.0 ? vTex%u.xy "
                    ": vTex%u.xy / vTex%u.z) * coordSize[%u].xy * 128.0), vec2(2.0e9)))",
                    i, i, i, i, i, i, i);
      bad += t;
    }
    const std::string paint = "{ oColor = vec4(1.0, 0.0, 1.0, 1.0); return; }\n";
    static const char kPsx[] = "  gl_FragDepth = fragZ;\n";
    // (behind the PSone demake's depth: a pixel left by `return` keeps what it wrote)
    std::size_t at = fs.find(kPsx);
    if (at != std::string::npos)
      at += sizeof(kPsx) - 1;
    else if ((at = fs.find(kMain)) != std::string::npos)
      at += sizeof(kMain) - 1;
    if (at != std::string::npos)
      fs.insert(at, "  if (" + bad + ") " + paint);
    static const char kFog[] = "  int ifog = int(round(fog * 256.0));\n";
    const std::size_t fog = fs.find(kFog);
    if (fog != std::string::npos)
      fs.insert(fog, "  if (isnan(ze) || isinf(ze) || isnan(fog)) " + paint);
  }
  if (depthOut && fs.find("gl_FragDepth") == std::string::npos) {
    const std::size_t at = fs.find(kMain);
    if (at != std::string::npos)
      fs.insert(at + sizeof(kMain) - 1, "  gl_FragDepth = gl_FragCoord.z;\n");
  }
  return fs;
}

struct Program {
  // (fsDepth: the fragment shader that writes its own depth, `lrzSafe`; made at the first see-through pipeline)
  VkShaderModule vs = VK_NULL_HANDLE, fs = VK_NULL_HANDLE, merged = VK_NULL_HANDLE, fsDepth = VK_NULL_HANDLE;
  bool ok = false, mergedTried = false, fsDepthTried = false;
  std::uint32_t lastUse = 0;
  ShaderKey key{};  // (its pipelines go into the room's list by it)
};

// what a GX pipeline is made of (memset to 0 first: compared and hashed as bytes)
struct PipeKey {
  const Program *program;
  std::uint32_t layout, stride;
  std::uint8_t merged, topology, depthTest, depthWrite, depthFunc, colorWrite, alphaWrite, blend;
  std::uint8_t eqColor, eqAlpha, srcColor, dstColor, srcAlpha, dstAlpha, cull, pad;
};

struct PipeKeyHash {
  std::size_t operator()(const PipeKey &k) const { return static_cast<std::size_t>(Fnv(&k, sizeof(k))); }
};
struct PipeKeyEqual {
  bool operator()(const PipeKey &a, const PipeKey &b) const { return std::memcmp(&a, &b, sizeof(a)) == 0; }
};

// a fixed shader's pipeline (copy, display, clear)
struct Fixed {
  VkPipeline pipeline = VK_NULL_HANDLE;
  VkPipelineLayout layout = VK_NULL_HANDLE;
  VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
  VkFixedLayout constants;
};

const char kClearVs[] = "#version 450\n"
                        "layout(push_constant) uniform P { vec4 color; float z; };\n"
                        "void main() {\n"
                        "  vec2 p = vec2(float(gl_VertexIndex & 1), float(gl_VertexIndex >> 1));\n"
                        "  gl_Position = vec4(p * 2.0 - 1.0, z, 1.0);\n"
                        "}\n";
const char kClearFs[] = "#version 450\n"
                        "layout(push_constant) uniform P { vec4 color; float z; };\n"
                        "layout(location = 0) out vec4 o;\n"
                        "void main() { o = color; }\n";

// the screen's picture (Present): the box (clip space, y down), the display's turn (a 2 x 2 matrix), the XFB's rows
[[maybe_unused]] const char kSwapVs[] = "#version 450\n"
                       "layout(push_constant) uniform P { vec4 rect; vec4 rot; vec2 rows; };\n"
                       "layout(location = 0) out vec2 vUv;\n"
                       "void main() {\n"
                       "  vec2 p = vec2(float(gl_VertexIndex & 1), float(gl_VertexIndex >> 1));\n"
                       "  vUv = p;\n"
                       "  vec2 q = mix(rect.xy, rect.zw, p);\n"
                       "  gl_Position = vec4(rot.x * q.x + rot.y * q.y, rot.z * q.x + rot.w * q.y, 0.0, 1.0);\n"
                       "}\n";
[[maybe_unused]] const char kSwapFs[] = "#version 450\n"
                       "layout(push_constant) uniform P { vec4 rect; vec4 rot; vec2 rows; };\n"
                       "layout(set = 0, binding = 0) uniform sampler2D src;\n"
                       "layout(location = 0) in vec2 vUv;\n"
                       "layout(location = 0) out vec4 o;\n"
                       "void main() { o = vec4(texture(src, vec2(vUv.x, rows.x + vUv.y * rows.y)).rgb, 1.0); }\n";

// (1.3.3) the side edges' strips in the screen's pass (GxCore::sideEdges, gx_fixed_shaders.h kEdgeFs): the strip's
// rectangle and the display's turn as kSwapVs, strip: the box's u at the strip's left end, its width in the box's widths
[[maybe_unused]] const char kEdgeSwapVs[] = "#version 450\n"
                       "layout(push_constant) uniform P { vec4 rect; vec4 rot; vec2 strip; };\n"
                       "layout(location = 0) out vec2 vUv;\n"
                       "void main() {\n"
                       "  vec2 p = vec2(float(gl_VertexIndex & 1), float(gl_VertexIndex >> 1));\n"
                       "  vUv = p;\n"
                       "  vec2 q = mix(rect.xy, rect.zw, p);\n"
                       "  gl_Position = vec4(rot.x * q.x + rot.y * q.y, rot.z * q.x + rot.w * q.y, 0.0, 1.0);\n"
                       "}\n";
[[maybe_unused]] const char kEdgeSwapFs[] =
    "#version 450\n"
    "layout(push_constant) uniform P { vec4 rect; vec4 rot; vec2 strip; };\n"
    "layout(set = 0, binding = 0) uniform sampler2D small;\n"
    "layout(location = 0) in vec2 vUv;\n"
    "layout(location = 0) out vec4 o;\n" RE4GX_EDGE_COLOUR
    "void main() { o = vec4(edgeColour(small, strip.x + vUv.x * strip.y, vUv.y, strip.y), 1.0); }\n";

// The SPIR-V of every shader the device compiled (E8): <RE4_GX_PROGRAM_CACHE>/vk-spirv.bin, records of the shader
// text's hash (FNV-1a over the compiler, the stage and the text), the word count and the words, appended as they
// come; the index (hash to place) in memory, the words read when wanted. At most kMaxBytes on disk (a GX shader is
// about 15 KB; a whole game's worth of them would be some hundred MB): beyond that, compiled as before. A record cut
// off at the end (the app ended while writing) is cut away. Shared by the renderers of the process.
struct SpirvStore {
  static constexpr long kMaxBytes = 160L << 20;
  std::mutex lock;
  std::unordered_map<std::uint64_t, std::pair<long, std::uint32_t>> index;
  FILE *file = nullptr;
  std::string path;
  long end = 0;
  bool full = false;
  void Open(const std::string &p) {
    std::lock_guard<std::mutex> g(lock);
    if (p == path)
      return;
    if (file)
      std::fclose(file);
    index.clear();
    path = p;
    full = false;
    end = 0;
    file = std::fopen(p.c_str(), "r+b");
    char magic[8] = {};
    if (!file || std::fread(magic, 8, 1, file) != 1 || std::memcmp(magic, "RE4SPV01", 8) != 0) {
      if (file)
        std::fclose(file);
      file = std::fopen(p.c_str(), "w+b");
      if (!file)
        return;
      std::fwrite("RE4SPV01", 8, 1, file);
      std::fflush(file);
      end = 8;
      return;
    }
    end = 8;
    for (;;) {
      std::uint32_t head[3];
      if (std::fread(head, sizeof(head), 1, file) != 1)
        break;
      const long words = end + 12;
      if (head[2] == 0 || head[2] > (1u << 20) || std::fseek(file, static_cast<long>(head[2]) * 4, SEEK_CUR) != 0 ||
          std::ftell(file) != words + static_cast<long>(head[2]) * 4)
        break;
      // (fseek past the end succeeds: a record cut off shows in the length)
      long size = 0;
      {
        const long at = std::ftell(file);
        std::fseek(file, 0, SEEK_END);
        size = std::ftell(file);
        std::fseek(file, at, SEEK_SET);
      }
      if (words + static_cast<long>(head[2]) * 4 > size)
        break;
      index[head[0] | static_cast<std::uint64_t>(head[1]) << 32] = {words, head[2]};
      end = words + static_cast<long>(head[2]) * 4;
    }
    std::fflush(file);
    if (ftruncate(fileno(file), end) != 0) {
    }  // (the end of a cut-off record goes)
  }
  bool Find(std::uint64_t h, std::vector<std::uint32_t> *out) {
    std::lock_guard<std::mutex> g(lock);
    auto it = index.find(h);
    if (it == index.end() || !file)
      return false;
    out->resize(it->second.second);
    return std::fseek(file, it->second.first, SEEK_SET) == 0 &&
           std::fread(out->data(), 4, out->size(), file) == out->size();
  }
  void Put(std::uint64_t h, const std::vector<std::uint32_t> &w) {
    std::lock_guard<std::mutex> g(lock);
    if (!file || full || w.empty() || index.count(h))
      return;
    const long bytes = 12 + static_cast<long>(w.size()) * 4;
    if (end + bytes > kMaxBytes) {
      full = true;
      return;
    }
    const std::uint32_t head[3] = {static_cast<std::uint32_t>(h), static_cast<std::uint32_t>(h >> 32),
                                   static_cast<std::uint32_t>(w.size())};
    if (std::fseek(file, end, SEEK_SET) != 0 || std::fwrite(head, sizeof(head), 1, file) != 1 ||
        std::fwrite(w.data(), 4, w.size(), file) != w.size()) {
      full = true;  // (a full storage: no more)
      return;
    }
    std::fflush(file);
    index[h] = {end + 12, static_cast<std::uint32_t>(w.size())};
    end += bytes;
  }
  std::size_t Count() {
    std::lock_guard<std::mutex> g(lock);
    return index.size();
  }
};
SpirvStore &Spirv() {
  static SpirvStore store;
  return store;
}

// a file whole into memory (at most `limit` bytes; empty when it is not there)
std::vector<char> ReadFileBytes(const std::string &path, std::size_t limit) {
  std::vector<char> data;
  FILE *f = std::fopen(path.c_str(), "rb");
  if (!f)
    return data;
  std::fseek(f, 0, SEEK_END);
  const long size = std::ftell(f);
  std::fseek(f, 0, SEEK_SET);
  if (size > 0 && static_cast<std::size_t>(size) <= limit) {
    data.resize(static_cast<std::size_t>(size));
    if (std::fread(data.data(), 1, data.size(), f) != data.size())
      data.clear();
  }
  std::fclose(f);
  return data;
}
// Whether the driver's pipeline cache of the last run is this device's and this driver's: its header
// (VkPipelineCacheHeaderVersionOne: length, version 1, vendor, device, the driver's pipelineCacheUUID) against the
// device's properties. The driver must refuse another one itself, but since 0.99.4 the file outlives Android and driver
// updates (it is no longer in the cache folder Android empties, CoreActivity / ShaderCache.java), and drivers have
// crashed on foreign data before: a file that does not fit is left out (and replaced at the next save). `why`: the
// reason for the log.
bool PipelineCacheFits(const std::vector<char> &data, const VkPhysicalDeviceProperties &p, const char **why) {
  struct Head {
    std::uint32_t length, version, vendor, device;
    std::uint8_t uuid[VK_UUID_SIZE];
  } h{};
  if (data.size() < sizeof(h)) {
    *why = "too short for its header";
    return false;
  }
  std::memcpy(&h, data.data(), sizeof(h));
  if (h.length < sizeof(h) || h.length > data.size() || h.version != VK_PIPELINE_CACHE_HEADER_VERSION_ONE) {
    *why = "no header of version 1";
    return false;
  }
  if (h.vendor != p.vendorID || h.device != p.deviceID) {
    *why = "another GPU";
    return false;
  }
  if (std::memcmp(h.uuid, p.pipelineCacheUUID, VK_UUID_SIZE) != 0) {
    *why = "another driver (an update)";
    return false;
  }
  return true;
}

// bytes to a file through a temporary one (never half written)
bool WriteFileBytes(const std::string &path, const std::vector<char> &data) {
  // (one at a time: the render thread, the threads that save the pipeline cache and AheadThread write the same files)
  static std::mutex writing;
  std::lock_guard<std::mutex> g(writing);
  const std::string temp = path + ".tmp";
  FILE *f = std::fopen(temp.c_str(), "wb");
  if (!f)
    return false;
  const bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
  if (std::fclose(f) != 0 || !ok) {
    std::remove(temp.c_str());
    return false;
  }
  return std::rename(temp.c_str(), path.c_str()) == 0;
}

// The device the renderers of a run share (vulkan-bauplan.md E4): new picture options make a new renderer
// (core_mode.cpp) while the one before still exists; on the same device it takes that one's EFB copies
// (HandOverCopies), with the same image memory and pipeline cache. The device goes with the last renderer.
struct SharedDevice {
  Context vk;
  ImageHeap heap;
  VkPipelineCache pipelineCache = VK_NULL_HANDLE;
  bool diskMerged = false;  // the pipeline cache of the last run merged in (SetProgramCache)
  ~SharedDevice() {
    if (pipelineCache && vk.device)
      vkDestroyPipelineCache(vk.device, pipelineCache, nullptr);
    heap.Destroy();
    vk.Destroy();
  }
};

std::shared_ptr<SharedDevice> TheDevice() {
  static std::weak_ptr<SharedDevice> held;
  std::shared_ptr<SharedDevice> d = held.lock();
  if (!d) {
    d = std::make_shared<SharedDevice>();
    held = d;
  }
  return d;
}

// the overlay over the screen's picture (the minimap, GxOverlay): its square (clip space, y down) and the display's
// turn, the vertices in the square's clip space with y up
const char kOverlayVs[] = "#version 450\n"
                          "layout(push_constant) uniform P { vec4 rect; vec4 rot; };\n"
                          "layout(location = 0) in vec2 aPos;\n"
                          "layout(location = 1) in vec4 aCol;\n"
                          "layout(location = 0) out vec4 vCol;\n"
                          "void main() {\n"
                          "  vCol = aCol;\n"
                          "  vec2 p = mix(rect.xy, rect.zw, vec2(aPos.x, -aPos.y) * 0.5 + 0.5);\n"
                          "  gl_Position = vec4(rot.x * p.x + rot.y * p.y, rot.z * p.x + rot.w * p.y, 0.0, 1.0);\n"
                          "}\n";
const char kOverlayFs[] = "#version 450\n"
                          "layout(location = 0) in vec4 vCol;\n"
                          "layout(location = 0) out vec4 o;\n"
                          "void main() { o = vCol; }\n";

// MSAA: the multisampled EFB depth's sample 0 into the resolved depth image (ResolveDepth; what GL's
// glBlitFramebuffer of the depth gives)
const char kDepthResolveVs[] = "#version 450\n"
                               "void main() {\n"
                               "  vec2 p = vec2(float(gl_VertexIndex & 1), float(gl_VertexIndex >> 1));\n"
                               "  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
                               "}\n";
const char kDepthResolveFs[] = "#version 450\n"
                               "layout(set = 0, binding = 0) uniform sampler2DMS src;\n"
                               "void main() { gl_FragDepth = texelFetch(src, ivec2(gl_FragCoord.xy), 0).r; }\n";
// without MSAA: the EFB's depth into the real-time shadows' own copy of it (ShadowSceneDepth, 1.1.3)
const char kDepthCopyFs[] = "#version 450\n"
                            "layout(set = 0, binding = 0) uniform sampler2D src;\n"
                            "void main() { gl_FragDepth = texelFetch(src, ivec2(gl_FragCoord.xy), 0).r; }\n";

} // namespace

struct VkRenderer final : GxCore {
  VkRenderer() : GxCore(GxApi::kVulkan), shared(TheDevice()), vk(shared->vk), heap(shared->heap) { GxSetSoftAlpha(true); }
  ~VkRenderer() override { Release(); }

  std::shared_ptr<SharedDevice> shared;
  Context &vk;
  ImageHeap &heap;
  VkDevice dev = VK_NULL_HANDLE;
  VkFormat depthFormat = VK_FORMAT_UNDEFINED;
  VkRenderPass efbPass = VK_NULL_HANDLE, copyPass = VK_NULL_HANDLE, screenPass = VK_NULL_HANDLE;
  Image efbColor, efbDepth;
  VkFramebuffer efbFb = VK_NULL_HANDLE;
  // MSAA (E4): the EFB drawn into multisampled images; their colour resolved into efbColor at each EFB pass's end
  // (a resolve attachment, on the tiles of a tiled GPU), their depth into efbDepth when something reads it
  // (ResolveDepth: a copy of the depth, the depth map)
  Image efbMsColor, efbMsDepth;
  // the display copy's filters (DisplayEffects): their pictures and pipelines
  Image fxaaImg, sharpImg, psxImg, psxPrevImg;
  // the upscaler (1.1.0, gx_upscale.h): its pictures at the box's size (SGSR or EASU; RCAS) and pipelines (SGSR,
  // EASU, RCAS), a shader that failed
  Image upImg[2];
  Fixed upFx[3];
  bool upFailed[3] = {false, false, false};
  // (1.3.3) "Side edges: Mirrored" (EdgeSmall, DrawEdges): the small picture of the box, its filter, the strips'
  // pipelines for the screenshot's pass and the swapchain's, a failure (black edges then)
  Image edgeImg;
  Fixed edgeSmallFx, edgeShotFx, edgeSwapFx;
  bool edgeFailed = false;
  // Colour and the CRT (0.99.9): the graded picture, the CRT's lines and glow; their pipelines (the CRT's screen: one
  // for the screenshot's pass, one for the swapchain's)
  Image colourImg, crtLineImg, crtGlowImg;
  Fixed colourFx, crtLineFx, crtGlowFx, crtShotFx, crtSwapFx;
  // the lens flares (FlarePass): the slots' visibility, this picture's and the one before
  Image flareVis[2];
  Fixed flareVisFx, flareFx;
  // bloom (0.99.13, as GlRenderer::BloomPass): its bright parts, the blur, the add; the bloom's two pictures
  Fixed bloomKeyFx, bloomPickFx, bloomBlurFx, bloomAddFx;
  // [0] the pick and the wide glow, [1] the blurs' half way, [2] the narrow glow (0.99.14); the scene's key (1 x 1)
  Image bloomImg[3], bloomKeyImg;
  int flareVisCur = 0;
  // the gameplay autofocus (Autofocus): the focus (this picture's and the one before), the blur at the full or at
  // half the resolution, their pipelines; the EFB's colour alone (the mix without MSAA)
  Image focusImg[2], blurImg, halfImg;
  // the overlay over the screen's picture (SetOverlay: the app's minimap), its pipelines (triangles, lines)
  GxOverlay overlay;
  VkPipeline overlayPipe[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE}, overlayShotPipe[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
  VkPipelineLayout overlayLayout = VK_NULL_HANDLE;
  bool overlayFailed = false;
  Fixed focusFx, blurFx, halfFx, mixFx, dofBackFx;
  VkRenderPass efbColorPass = VK_NULL_HANDLE;
  VkFramebuffer efbColorFb = VK_NULL_HANDLE;
  Fixed fxaaFx, sharpFx, psxFx;
  bool psxPrevValid = false;
  int psxGridW = 0, psxGridH = 0;
  VkRenderPass depthResolvePass = VK_NULL_HANDLE;
  VkFramebuffer depthResolveFb = VK_NULL_HANDLE;
  Fixed depthResolve;
  bool depthResolved = true;
  unsigned depthResolveCount = 0;  // (the log at the end)
  VkDescriptorSetLayout uboLayout = VK_NULL_HANDLE, texLayout = VK_NULL_HANDLE;
  VkPipelineLayout gxLayout = VK_NULL_HANDLE;
  VkDescriptorPool uboPool = VK_NULL_HANDLE;
  VkPipelineCache pipelineCache = VK_NULL_HANDLE;
  VkSampler linearClamp = VK_NULL_HANDLE, nearestClamp = VK_NULL_HANDLE;
  Fixed copy, present, palette, clearFixed[8];
  std::unordered_map<ShaderKey, Program, KeyHash, KeyEqual> programs;
  std::unordered_map<PipeKey, VkPipeline, PipeKeyHash, PipeKeyEqual> pipelines;
  std::unordered_map<std::uint64_t, VkSampler> samplers;
  std::vector<std::unique_ptr<Image>> images;  // a texture's handle is its index + 1
  std::vector<unsigned> freeIds;
  Frame frames[kFrames];
  int cur = 0;
  bool recording = false, continuing = false;
  enum { kNoPass, kEfbPass, kOtherPass } pass = kNoPass;
  bool ready = false;

  // what the draw command buffer has bound
  DrawState state;
  const Program *keyProgram = nullptr;
  VkPipeline boundPipeline = VK_NULL_HANDLE;
  VkDescriptorSet boundUbo = VK_NULL_HANDLE, boundTex = VK_NULL_HANDLE;
  std::uint32_t boundOffsets[kUboCount] = {};
  VkBuffer boundVb = VK_NULL_HANDLE, boundIb = VK_NULL_HANDLE;
  VkDeviceSize boundVbOffset = 0, boundIbOffset = 0;
  VkDrawConstants boundConstants{};
  bool constantsValid = false, scissorValid = false;
  // A fixed shader drew in the EFB pass since its viewport was set (the real-time shadows' mask times the colour, the
  // bloom, the flares, a clear's quad): the next GX draw sets the same viewport again first (1.1.5). Those pipelines
  // have GL's depth range off (VK_EXT_depth_clip_control), the GX pipelines on. An Adreno 735 (Xiaomi Poco F6, driver
  // 0.762, user reports of 26.11.2026) turns a viewport into its depth mapping at the first draw after
  // vkCmdSetViewport, with that draw's pipeline, and kept it when the GX pipelines came back: after the shadows' apply
  // every GX draw went to the depth test with GL's z as Vulkan's (nearer than it is), and what the game draws after
  // the shadow mark (the house's inside in r100, the fog's sheets) went over the walls in front of it. OpenGL ES, the
  // PC's lavapipe and the validation layers: fine (a viewport and a pipeline are to be combined at each draw); the
  // EFB's depth itself held there (the check of the 1.1.5 test build). After a new EFB pass the first draw is a GX
  // draw, so only a fixed draw within the pass (the shadows' apply in the middle of the picture) shows it.
  bool efbViewportStale = false;
  VkRect2D boundScissor{};
  float boundLineWidth = -1.0f;
  // where each uniform block lies now: the frame's uniform block and the offset per binding
  std::size_t uboBlock = 0;
  std::uint32_t uboOffset[kUboCount] = {};
  // this chunk's vertices and indices, an in-between draw's blended vertices
  VkBuffer vtxBuffer = VK_NULL_HANDLE, idxBuffer = VK_NULL_HANDLE, blendBuffer = VK_NULL_HANDLE;
  VkDeviceSize vtxBase = 0, idxBase = 0;
  std::int64_t blendAt = -1;
  unsigned xfbId = 0;
  // read-back (ReadXfb, ReadPresented)
  Block readback;
  Image screen;
  unsigned pipelineLog = 0;
  // the screen (Android): the window, the app's screen size (as drawGx counts), its surface and swapchain
  void *window = nullptr;
  int screenW = 0, screenH = 0;
  VkSurfaceKHR surfaceKhr = VK_NULL_HANDLE;
  VkSwapchainKHR swapchain = VK_NULL_HANDLE;
  VkFormat swapFormat = VK_FORMAT_UNDEFINED;
  VkExtent2D swapExtent{};
  VkSurfaceTransformFlagBitsKHR swapTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
  std::vector<VkImage> swapImages;
  std::vector<VkImageView> swapViews;
  std::vector<VkFramebuffer> swapFbs;
  std::vector<VkSemaphore> renderSem;  // per swapchain image: the picture done (the present waits)
  VkSemaphore acquireSem[kFrames] = {};  // per frame: the image acquired (the frame's submit waits)
  VkRenderPass swapPass = VK_NULL_HANDLE;
  Fixed swapPresent;
  bool swapStale = false;
  // "suboptimal" from acquire or present: the surface is looked at the next picture (swapCheck); made anew only when
  // its turn or size changed (swapSeenTurn, swapSeenExtent: as at the last making); after kSuboptimalLooks looks in
  // a row without a change, no more looks (an answer the swapchain cannot change)
  bool swapCheck = false;
  unsigned swapSeenTurn = 0, suboptimalLooks = 0, suboptimalSkipped = 0;
  unsigned presentsSinceLook = 0;  // the surface's turn looked at once a second as well (LookAtTurn)
  VkExtent2D swapSeenExtent{};
  static constexpr unsigned kSuboptimalLooks = 8;
  unsigned swapMade = 0;          // swapchains made (the timing line)
  // the present times (1.1.0, VK_GOOGLE_display_timing; GxRenderer::SetPresentHook): the core's hook before each
  // present, the presents' numbers, the screen's refresh period of this swapchain (0: not asked yet)
  GxPresentHook presentHook = nullptr;
  void *presentHookUser = nullptr;
  std::uint32_t presentId = 0;
  long long refreshNs = -1;
  std::vector<VkPastPresentationTimingGOOGLE> pastTimes;
  std::vector<GxShownPicture> shownPictures;
  std::string swapLogged;         // the screen's line as last logged
  std::string swapCountLogged;    // (1.2.2) the swapchain's image counts as last logged
  // every recording a number; done: the highest whose fence was seen signalled
  std::uint64_t serial = 0, done = 0;
  // the depth map for GXPeekZ (SnapshotDepth): its image, the pass, two read-back places
  Image peekImage;
  Fixed peek;
  bool peekReady = false;
  struct PeekSlot {
    Block buffer;
    std::uint64_t serial = 0;  // recorded in; 0: free
    std::uint32_t picture = 0;
  } peekSlot[2];

  // ---- objects ----
  bool Check(VkResult r, const char *what) {
    if (r == VK_SUCCESS)
      return true;
    static unsigned lines = 0;
    if (lines++ < 20)
      GXLOG("Vulkan: %s: %s", what, ResultName(r));
    return false;
  }
  Frame &F() { return frames[cur]; }

  bool MakeBuffer(VkDeviceSize size, VkBufferUsageFlags usage, Block *b) {
    auto bci = Make<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
    bci.size = size;
    bci.usage = usage;
    if (!Check(vkCreateBuffer(dev, &bci, nullptr, &b->buffer), "vkCreateBuffer"))
      return false;
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(dev, b->buffer, &req);
    auto mai = Make<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = vk.MemoryType(req.memoryTypeBits,
                                        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (mai.memoryTypeIndex == ~0u || !Check(vkAllocateMemory(dev, &mai, nullptr, &b->memory), "vkAllocateMemory")) {
      vkDestroyBuffer(dev, b->buffer, nullptr);
      b->buffer = VK_NULL_HANDLE;
      return false;
    }
    vkBindBufferMemory(dev, b->buffer, b->memory, 0);
    void *map = nullptr;
    vkMapMemory(dev, b->memory, 0, VK_WHOLE_SIZE, 0, &map);
    b->map = static_cast<std::uint8_t *>(map);
    b->size = size;
    b->used = 0;
    return true;
  }
  void FreeBuffer(Block &b) {
    if (b.uboSet)
      vkFreeDescriptorSets(dev, uboPool, 1, &b.uboSet);
    if (b.buffer)
      vkDestroyBuffer(dev, b.buffer, nullptr);
    if (b.memory)
      vkFreeMemory(dev, b.memory, nullptr);
    b = Block();
  }
  // the uniform blocks' set 0 on a new block's buffer
  bool MakeUboSet(Block &b) {
    auto ai = Make<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    ai.descriptorPool = uboPool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &uboLayout;
    if (!Check(vkAllocateDescriptorSets(dev, &ai, &b.uboSet), "vkAllocateDescriptorSets (uniforms)"))
      return false;
    VkDescriptorBufferInfo info[kUboCount];
    VkWriteDescriptorSet w[kUboCount];
    for (int i = 0; i < kUboCount; i++) {
      info[i] = {b.buffer, 0, kUboRange[i]};
      w[i] = Make<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
      w[i].dstSet = b.uboSet;
      w[i].dstBinding = static_cast<std::uint32_t>(i);
      w[i].descriptorCount = 1;
      w[i].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
      w[i].pBufferInfo = &info[i];
    }
    vkUpdateDescriptorSets(dev, kUboCount, w, 0, nullptr);
    return true;
  }
  // room for `bytes` in the frame's blocks of a kind: its block and offset (a new block when the last is full)
  bool Alloc(std::vector<Block> &blocks, VkDeviceSize bytes, VkDeviceSize align, VkBufferUsageFlags usage,
             std::size_t *block, VkDeviceSize *offset, bool ubo = false) {
    if (!blocks.empty()) {
      Block &b = blocks.back();
      const VkDeviceSize at = (b.used + align - 1) / align * align;
      if (at + bytes <= b.size) {
        b.used = at + bytes;
        *block = blocks.size() - 1;
        *offset = at;
        return true;
      }
    }
    Block b;
    if (!MakeBuffer(std::max(kBlockBytes, bytes * 2), usage, &b) || (ubo && !MakeUboSet(b)))
      return false;
    b.used = bytes;
    blocks.push_back(b);
    *block = blocks.size() - 1;
    *offset = 0;
    return true;
  }

  Image *ImageOf(unsigned id) { return id && id <= images.size() ? images[id - 1].get() : nullptr; }
  unsigned NewId(std::unique_ptr<Image> img) {
    if (!freeIds.empty()) {
      const unsigned id = freeIds.back();
      freeIds.pop_back();
      images[id - 1] = std::move(img);
      return id;
    }
    images.push_back(std::move(img));
    return static_cast<unsigned>(images.size());
  }
  bool MakeImage(Image &img, unsigned w, unsigned h, unsigned levels, VkFormat format, VkImageUsageFlags usage,
                 VkImageAspectFlags aspect, VkSampleCountFlagBits sampleCount = VK_SAMPLE_COUNT_1_BIT) {
    auto ici = Make<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = format;
    ici.extent = {std::max(1u, w), std::max(1u, h), 1};
    ici.mipLevels = levels;
    ici.arrayLayers = 1;
    ici.samples = sampleCount;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    const bool poison = PoisonOn() && sampleCount == VK_SAMPLE_COUNT_1_BIT &&
                        (usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT));
    if (poison)
      usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    ici.usage = usage;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (!Check(vkCreateImage(dev, &ici, nullptr, &img.image), "vkCreateImage"))
      return false;
    if (!heap.Bind(img.image, &img.memory)) {
      static unsigned lines = 0;
      if (lines++ < 10)
        GXLOG("Vulkan: no device memory for a %ux%u image (%u MB in use)", w, h,
              static_cast<unsigned>(heap.Used() >> 20));
      return false;
    }
    img.format = format;
    img.width = std::max(1u, w);
    img.height = std::max(1u, h);
    img.levels = levels;
    img.aspect = aspect;
    img.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    img.poisonable = poison;
    if (!(usage & VK_IMAGE_USAGE_SAMPLED_BIT) && !(usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) &&
        !(usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT))
      return true;
    img.view = MakeView(img, aspect & VK_IMAGE_ASPECT_DEPTH_BIT ? VK_IMAGE_ASPECT_DEPTH_BIT : aspect, levels);
    if (aspect != (aspect & VK_IMAGE_ASPECT_DEPTH_BIT ? VK_IMAGE_ASPECT_DEPTH_BIT : aspect))
      img.attach = MakeView(img, aspect, levels);
    return img.view != VK_NULL_HANDLE;
  }
  VkImageView MakeView(const Image &img, VkImageAspectFlags aspect, unsigned levels) {
    auto vci = Make<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
    vci.image = img.image;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = img.format;
    vci.subresourceRange = {aspect, 0, levels, 0, 1};
    VkImageView v = VK_NULL_HANDLE;
    Check(vkCreateImageView(dev, &vci, nullptr, &v), "vkCreateImageView");
    return v;
  }
  // into the trash of the frame being recorded (the GPU may still read it)
  void Trash(Image &img) {
    const VkDevice d = dev;
    ImageHeap *h = &heap;
    Image i = img;
    img = Image();
    F().trash.push_back([d, h, i]() mutable {
      if (i.fb)
        vkDestroyFramebuffer(d, i.fb, nullptr);
      if (i.attach)
        vkDestroyImageView(d, i.attach, nullptr);
      if (i.view)
        vkDestroyImageView(d, i.view, nullptr);
      if (i.image)
        vkDestroyImage(d, i.image, nullptr);
      h->Free(i.memory);
    });
  }
  void Destroy(Image &img) {
    if (img.fb)
      vkDestroyFramebuffer(dev, img.fb, nullptr);
    if (img.attach)
      vkDestroyImageView(dev, img.attach, nullptr);
    if (img.view)
      vkDestroyImageView(dev, img.view, nullptr);
    if (img.image)
      vkDestroyImage(dev, img.image, nullptr);
    heap.Free(img.memory);
    img = Image();
  }

  // a layout change of `img` outside a render pass, waiting for what used it before
  static void Access(VkImageLayout l, VkAccessFlags *access, VkPipelineStageFlags *stage) {
    switch (l) {
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
      *access = VK_ACCESS_TRANSFER_WRITE_BIT;
      *stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
      return;
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
      *access = VK_ACCESS_TRANSFER_READ_BIT;
      *stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
      return;
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
      *access = VK_ACCESS_SHADER_READ_BIT;
      *stage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
      return;
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
      *access = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
      *stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
      return;
    case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
      *access = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
      *stage = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
      return;
    default:
      *access = 0;
      *stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
      return;
    }
  }
  // RE4_GX_VK_POISON: `img`'s contents made garbage now (magenta, the depth nearest), as undefined contents may be
  void PoisonNow(VkCommandBuffer cb, Image &img) {
    if (!img.poisonable)
      return;
    auto b = Make<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
    VkPipelineStageFlags src = 0, dst = 0;
    Access(img.layout, &b.srcAccessMask, &src);
    Access(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &b.dstAccessMask, &dst);
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;  // (the contents go: as with a DONT_CARE load)
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img.image;
    b.subresourceRange = {img.aspect, 0, img.levels, 0, 1};
    vkCmdPipelineBarrier(cb, src | VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, dst, 0, 0, nullptr, 0, nullptr, 1, &b);
    if (img.aspect & VK_IMAGE_ASPECT_DEPTH_BIT) {
      const VkClearDepthStencilValue z{0.0f, 0};
      const VkImageSubresourceRange r{img.aspect, 0, img.levels, 0, 1};
      vkCmdClearDepthStencilImage(cb, img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &z, 1, &r);
    } else {
      const VkClearColorValue magenta{{1.0f, 0.0f, 1.0f, 1.0f}};
      const VkImageSubresourceRange r{VK_IMAGE_ASPECT_COLOR_BIT, 0, img.levels, 0, 1};
      vkCmdClearColorImage(cb, img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &magenta, 1, &r);
    }
    img.layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  }
  void Transition(VkCommandBuffer cb, Image &img, VkImageLayout to) {
    if (img.layout == VK_IMAGE_LAYOUT_UNDEFINED && img.poisonable)
      PoisonNow(cb, img);
    if (img.layout == to)
      return;
    auto b = Make<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
    VkPipelineStageFlags src = 0, dst = 0;
    Access(img.layout, &b.srcAccessMask, &src);
    Access(to, &b.dstAccessMask, &dst);
    b.oldLayout = img.layout;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img.image;
    b.subresourceRange = {img.aspect, 0, img.levels, 0, 1};
    vkCmdPipelineBarrier(cb, src, dst, 0, 0, nullptr, 0, nullptr, 1, &b);
    img.layout = to;
  }

  // ---- frames ----
  void ResetBound() {
    boundPipeline = VK_NULL_HANDLE;
    boundUbo = boundTex = VK_NULL_HANDLE;
    boundVb = boundIb = VK_NULL_HANDLE;
    constantsValid = scissorValid = false;
    boundLineWidth = -1.0f;
  }
  // the frame being recorded: its command buffers begun (after the GPU finished what it last held)
  void Begin() {
    if (recording || !ready)
      return;
    Frame &f = F();
    if (f.pending) {
      WaitFence(f.fence);
      f.pending = false;
      done = std::max(done, f.serial);
    }
    if (f.workPending) {
      WaitFence(f.workFence);  // (signalled with the frame's fence above, which comes after it)
      f.workPending = false;
    }
    ReadGpuTime(f);
    // (a submit in the middle of a chunk: its rest is the same picture's work)
    f.ran = continuing && f.ran;
    f.split = false;
    for (auto &t : f.trash)
      t();
    f.trash.clear();
    f.serial = ++serial;
    if (!continuing) {
      // the frame's blocks from the start; extra blocks of a heavy frame go
      for (std::vector<Block> *list : {&f.uniform, &f.vertex, &f.staging}) {
        while (list->size() > 1) {
          FreeBuffer(list->back());
          list->pop_back();
        }
        for (Block &b : *list)
          b.used = 0;
      }
      for (VkDescriptorPool p : f.pools)
        vkResetDescriptorPool(dev, p, 0);
      f.pool = 0;
      f.poolSets = 0;
      f.texSets.clear();
      // a chunk the in-between pass uploaded into another frame is uploaded again
      uploadedBy = nullptr;
    }
    continuing = false;
    vkResetCommandPool(dev, f.cmdPool, 0);
    auto bi = Make<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(f.upload, &bi);
    vkBeginCommandBuffer(f.draw, &bi);
    if (f.gpuTime) {
      vkCmdResetQueryPool(f.draw, f.gpuTime, 0, 2);
      vkCmdWriteTimestamp(f.draw, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, f.gpuTime, 0);
      f.gpuTimeOpen = true;
    }
    f.uploads = false;
    recording = true;
    pass = kNoPass;
    ResetBound();
    // every uniform block again (its place in another frame's block may be written over)
    streamMoved = true;
  }
  void EndPass() {
    if (pass != kNoPass)
      vkCmdEndRenderPass(F().draw);
    pass = kNoPass;
  }
  // the frame's work done (the timestamp after it, in `draw` before it ends: SubmitWork, Submit)
  void EndGpuTime(Frame &f) {
    if (!f.gpuTimeOpen)
      return;
    vkCmdWriteTimestamp(f.draw, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, f.gpuTime, 1);
    f.gpuTimeOpen = false;
    f.gpuTimeEnded = true;
    timing.gpuSubmits++;
  }
  // once the frame's fence was waited for: its work's GPU time into the timing line
  void ReadGpuTime(Frame &f) {
    if (!f.gpuTimeEnded || f.pending || f.workPending)
      return;
    f.gpuTimeEnded = false;
    std::uint64_t t[2] = {0, 0};
    if (vkGetQueryPoolResults(dev, f.gpuTime, 0, 2, sizeof(t), t, sizeof(t[0]), VK_QUERY_RESULT_64_BIT) != VK_SUCCESS)
      return;
    const std::uint64_t mask = vk.timestampBits >= 64 ? ~0ull : (1ull << vk.timestampBits) - 1;
    const std::uint64_t ticks = (t[1] - t[0]) & mask;
    const double ms = static_cast<double>(ticks) * vk.properties.limits.timestampPeriod / 1e6;
    if (ms >= 0.0 && ms < 1000.0) {
      timing.gpuMs += ms;
      timing.gpuMeasured++;
      // (0.99.14: also for "Dynamic", gx_auto_level.h: a picture's GPU time, as GL's timer queries.) 0.99.15: only a
      // frame with a Run; until then a refresh without a new chunk counted as a picture of almost no time, so at 30
      // FPS a picture read about half its time and Dynamic hardly stepped down (review of 0.99.14)
      if (f.ran) {
        stats.gpuMicros += static_cast<unsigned long long>(ms * 1000.0);
        stats.gpuTimed++;
      } else {
        stats.presentMicros += static_cast<unsigned long long>(ms * 1000.0);
        stats.presentTimed++;
      }
    }
  }
  // The frame to the GPU. wait: until it is done; next: the next frame is another one (else this frame goes on
  // with its blocks as they are: a submit in the middle of a chunk)
  // (waitSem: the swapchain's image acquired, before the colour output; signalSem: the picture done, for the present)
  void Submit(bool wait, bool next, VkSemaphore waitSem = VK_NULL_HANDLE, VkSemaphore signalSem = VK_NULL_HANDLE) {
    if (!recording)
      return;
    Frame &f = F();
    EndPass();
    if (!f.split)
      vkEndCommandBuffer(f.upload);  // (a split frame's went with its work: SubmitWork; `uploads` is false since)
    EndGpuTime(f);
    vkEndCommandBuffer(f.draw);
    VkCommandBuffer cbs[2] = {f.upload, f.draw};
    auto si = Make<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
    si.commandBufferCount = f.uploads ? 2 : 1;
    si.pCommandBuffers = f.uploads ? cbs : cbs + 1;
    const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    if (waitSem) {
      si.waitSemaphoreCount = 1;
      si.pWaitSemaphores = &waitSem;
      si.pWaitDstStageMask = &waitStage;
    }
    if (signalSem) {
      si.signalSemaphoreCount = 1;
      si.pSignalSemaphores = &signalSem;
    }
    vkResetFences(dev, 1, &f.fence);
    const auto t0 = std::chrono::steady_clock::now();
    const VkResult r = vkQueueSubmit(vk.queue, 1, &si, f.fence);
    timing.submitMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    Check(r, "vkQueueSubmit");
    f.pending = r == VK_SUCCESS;
    recording = false;
    if (wait && f.pending) {
      WaitFence(f.fence);
      f.pending = false;
      f.workPending = false;  // (its work came before)
      done = std::max(done, f.serial);
      ReadGpuTime(f);
      for (auto &t : f.trash)
        t();
      f.trash.clear();
    }
    if (next)
      cur = (cur + 1) % kFrames;
    else
      continuing = true;
  }
  // The frame's work so far (its uploads, the EFB's passes and copies: the chunk or the in-between picture) to the GPU
  // at once, with a fence of its own (workFence); the screen's commands then go into the frame's third command buffer,
  // and Submit sends them, waiting for the swapchain's image. Until 0.99.4 one batch held both and waited for that image
  // at the colour output: the GPU began a frame's EFB passes only when the display gave an image back, and RunEnd
  // counted that wait as the GPU behind (1.0 all the time with 60 FPS, also at 1x: "Dynamic" went down but never up
  // again; the project owner's Retroid report 08.11.2026; GL's fence after a chunk never waited for the screen)
  void SubmitWork() {
    Frame &f = F();
    if (!recording || f.split)
      return;
    EndPass();
    vkEndCommandBuffer(f.upload);
    EndGpuTime(f);
    vkEndCommandBuffer(f.draw);
    VkCommandBuffer cbs[2] = {f.upload, f.draw};
    auto si = Make<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
    si.commandBufferCount = f.uploads ? 2 : 1;
    si.pCommandBuffers = f.uploads ? cbs : cbs + 1;
    vkResetFences(dev, 1, &f.workFence);
    const auto t0 = std::chrono::steady_clock::now();
    const VkResult r = vkQueueSubmit(vk.queue, 1, &si, f.workFence);
    timing.submitMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    Check(r, "vkQueueSubmit (the frame's work)");
    f.workPending = r == VK_SUCCESS;
    // the screen's commands into the third buffer (begun after the pool's reset in Begin, as the other two)
    std::swap(f.draw, f.screen);
    auto bi = Make<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(f.draw, &bi);
    f.uploads = false;
    f.split = true;
    pass = kNoPass;
    ResetBound();  // (a new command buffer binds nothing)
    streamMoved = true;
  }

  // ---- render passes ----
  // (depthLoad: the depth's load, else `load`; the variants of the EFB pass for "Save bandwidth": EfbVariant)
  VkRenderPass MakePass(VkFormat color, VkFormat depth, VkAttachmentLoadOp load, VkImageLayout before,
                        VkImageLayout after, VkAttachmentLoadOp depthLoad = VK_ATTACHMENT_LOAD_OP_MAX_ENUM) {
    VkAttachmentDescription a[2]{};
    a[0].format = color;
    a[0].samples = VK_SAMPLE_COUNT_1_BIT;
    a[0].loadOp = load;
    a[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    a[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    a[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    a[0].initialLayout = before;
    a[0].finalLayout = after;
    a[1] = a[0];
    a[1].format = depth;
    a[1].initialLayout = a[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    if (depthLoad != VK_ATTACHMENT_LOAD_OP_MAX_ENUM)
      a[1].loadOp = depthLoad;
    VkAttachmentReference cref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkAttachmentReference dref{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &cref;
    sub.pDepthStencilAttachment = depth != VK_FORMAT_UNDEFINED ? &dref : nullptr;
    VkSubpassDependency dep[2]{};
    PassDependencies(dep);
    auto rci = Make<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
    rci.attachmentCount = depth != VK_FORMAT_UNDEFINED ? 2 : 1;
    rci.pAttachments = a;
    rci.subpassCount = 1;
    rci.pSubpasses = &sub;
    rci.dependencyCount = 2;
    rci.pDependencies = dep;
    VkRenderPass p = VK_NULL_HANDLE;
    Check(vkCreateRenderPass(dev, &rci, nullptr, &p), "vkCreateRenderPass");
    return p;
  }
  // a pass's dependencies. Before: what read or wrote the attachments earlier (the copies that sampled them);
  // after: the reads that follow (a texture, a copy, a transfer)
  static void PassDependencies(VkSubpassDependency dep[2]) {
    dep[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    dep[0].dstSubpass = 0;
    dep[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                          VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
    dep[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                          VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dep[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                           VK_ACCESS_TRANSFER_WRITE_BIT;
    dep[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                           VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dep[1].srcSubpass = 0;
    dep[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    dep[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    // (no vertex shader: VertexWait)
    dep[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT |
                          (VertexWait() ? VK_PIPELINE_STAGE_VERTEX_SHADER_BIT : 0);
    dep[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dep[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT;
  }
  // the EFB pass with MSAA: the multisampled colour and depth loaded and kept, the colour resolved into the EFB's
  // colour image (attachment 2) at the pass's end
  VkRenderPass MakeMsaaPass(VkFormat color, VkFormat depth, VkSampleCountFlagBits n) {
    VkAttachmentDescription a[3]{};
    for (VkAttachmentDescription &d : a) {
      d.samples = n;
      d.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
      d.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      d.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
      d.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
      d.initialLayout = d.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
      d.format = color;
    }
    a[1].format = depth;
    a[1].initialLayout = a[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    a[2].samples = VK_SAMPLE_COUNT_1_BIT;
    a[2].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;  // written whole by the resolve
    VkAttachmentReference cref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkAttachmentReference dref{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkAttachmentReference rref{2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &cref;
    sub.pResolveAttachments = &rref;
    sub.pDepthStencilAttachment = &dref;
    VkSubpassDependency dep[2]{};
    PassDependencies(dep);
    auto rci = Make<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
    rci.attachmentCount = 3;
    rci.pAttachments = a;
    rci.subpassCount = 1;
    rci.pSubpasses = &sub;
    rci.dependencyCount = 2;
    rci.pDependencies = dep;
    VkRenderPass p = VK_NULL_HANDLE;
    Check(vkCreateRenderPass(dev, &rci, nullptr, &p), "vkCreateRenderPass (MSAA)");
    return p;
  }
  // the depth resolve's pass: the resolved depth image alone, written whole
  VkRenderPass MakeDepthPass(VkFormat depth) {
    VkAttachmentDescription a{};
    a.format = depth;
    a.samples = VK_SAMPLE_COUNT_1_BIT;
    a.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    a.initialLayout = a.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    VkAttachmentReference dref{0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.pDepthStencilAttachment = &dref;
    VkSubpassDependency dep[2]{};
    PassDependencies(dep);
    auto rci = Make<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
    rci.attachmentCount = 1;
    rci.pAttachments = &a;
    rci.subpassCount = 1;
    rci.pSubpasses = &sub;
    rci.dependencyCount = 2;
    rci.pDependencies = dep;
    VkRenderPass p = VK_NULL_HANDLE;
    Check(vkCreateRenderPass(dev, &rci, nullptr, &p), "vkCreateRenderPass (depth resolve)");
    return p;
  }
  // MSAA: the depth resolved into efbDepth before something reads it (sample 0 of each pixel)
  void ResolveDepth() {
    if (samples <= 1 || depthResolved || !depthResolvePass || !depthResolve.pipeline)
      return;
    Begin();
    EndPass();
    VkCommandBuffer cb = F().draw;
    Transition(cb, efbMsDepth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    Transition(cb, efbDepth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    auto rbi = Make<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
    rbi.renderPass = depthResolvePass;
    rbi.framebuffer = depthResolveFb;
    rbi.renderArea = {{0, 0}, {efbDepth.width, efbDepth.height}};
    vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
    pass = kOtherPass;
    const VkViewport vp{0.0f, 0.0f, float(efbDepth.width), float(efbDepth.height), 0.0f, 1.0f};
    const VkRect2D sc{{0, 0}, {efbDepth.width, efbDepth.height}};
    vkCmdSetViewport(cb, 0, 1, &vp);
    vkCmdSetScissor(cb, 0, 1, &sc);
    scissorValid = false;
    const VkImageView view = efbMsDepth.view;
    BindFixed(depthResolve, &view, &nearestClamp, 1, {});
    vkCmdDraw(cb, 4, 1, 0, 0);
    EndPass();
    depthResolved = true;
    depthResolveCount++;
  }
  VkFramebuffer MakeFb(VkRenderPass p, std::initializer_list<VkImageView> views, unsigned w, unsigned h) {
    std::vector<VkImageView> v(views);
    auto fci = Make<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
    fci.renderPass = p;
    fci.attachmentCount = static_cast<std::uint32_t>(v.size());
    fci.pAttachments = v.data();
    fci.width = w;
    fci.height = h;
    fci.layers = 1;
    VkFramebuffer fb = VK_NULL_HANDLE;
    Check(vkCreateFramebuffer(dev, &fci, nullptr, &fb), "vkCreateFramebuffer");
    return fb;
  }
  void BeginEfbPass() { BeginEfbArea(0, 0, static_cast<int>(efbColor.width), static_cast<int>(efbColor.height)); }
  // The EFB pass on a part of the EFB (0.99.7): its render area. A tiling GPU loads the area's colour and depth at the
  // pass's beginning and stores them at its end, the rest of the EFB stays as it is. The rifle scope's blur draws 24
  // times a picture into a 128x112 corner, each time after a copy of it that ended the pass: with the whole EFB as the
  // area a Mali-G52 MC2 loaded and stored it 24 times more a picture (12-15 pictures a second in the scope, report of
  // 09.11.2026), now the corner. A draw outside the area begins the pass again on both. Not with MSAA (the resolve);
  // RE4_GX_VK_PART=0: always the whole EFB (the comparison). A part's edges lie on the driver's render-area
  // granularity (1.2.6: vkGetRenderAreaGranularity, `efbGranularity`, logged once).
  VkRect2D efbArea{};
  VkExtent2D efbGranularity{1, 1};
  // (1.2.6) Black blocks on an Adreno: a user's nubia NX709S (Adreno 730, driver 0.615 of 2022) showed rows of dark
  // blocks over the picture with Vulkan (r10c, r10e, r11b, r120; reports of 04.12.2026). Not the passes on a part: with
  // every EFB pass on the whole EFB there (a first 1.2.6, `efbWhole`, taken out again) the blocks stayed. They are
  // dark blocks of 32 x 16 EFB pixels where the game draws see-through things over the scene: the torches' big lens
  // glows (esp 0x0E) with "Shadows & light" on, none with it off (the user's finding, 04.12.2026); the rain's mist in
  // 1.2.3. The PC finds our commands clean (validation with synchronization, poison, no NaN or infinity in the GX
  // shaders: RE4_GX_VK_NAN_CHECK), so most likely the driver's fast depth test is wrong there (LRZ: a coarse copy of
  // the depth that drops whole blocks of a draw before its fragment shader runs): each picture resets the depth with
  // draws it cannot follow (the game's depth-clearing quads with compare ALWAYS, our masked clears, ClearRect) in
  // passes it carries its copy across. On an Adreno (vendor 0x5143) a see-through draw (depth test on, no depth write)
  // gets the fragment shader that writes its own depth (gl_FragDepth = gl_FragCoord.z, the same test: FragmentFor),
  // which takes it out of LRZ (Qualcomm's Adreno guide); cost: those draws without the early depth test.
  // (1.2.7) Not on the Adreno 610 to 619 and 630 (AdrenoLrzAcrossPasses): an OPPO A53 (Adreno 610, driver 0.502)
  // ran slower with Vulkan since 1.2.6, its GPU time a picture rising with these draws (40 a picture: 8 ms, 156: 28 ms,
  // 238: 34 ms in the village; report of 05.12.2026). Those older Adrenos keep their LRZ within a pass only (Mesa's
  // turnip: before the A650 the GPU does not track LRZ's direction, so LRZ cannot be reused between render passes),
  // and within a pass a draw with compare ALWAYS and depth write turns LRZ off for the rest of it.
  // RE4_GX_VK_LRZ=0: off; RE4_GX_VK_LRZ=1: on any GPU (the PC check).
  bool lrzSafe = false;
  // RE4_GX_VK_GRANULARITY=WxH: a driver's granularity of W x H (the PC check: lavapipe has 1x1)
  static void GranularityTest(VkExtent2D &g) {
    unsigned w = 0, h = 0;
    if (const char *e = std::getenv("RE4_GX_VK_GRANULARITY"))
      if (std::sscanf(e, "%ux%u", &w, &h) == 2 && w > 0 && h > 0)
        g = {w, h};
  }
  // a render area's edges on a granularity: the offset a multiple of it, the end too or the image's edge
  static void Granular(int &x0, int &y0, int &x1, int &y1, VkExtent2D g, int w, int h) {
    const int gw = std::max(1, static_cast<int>(g.width)), gh = std::max(1, static_cast<int>(g.height));
    x0 = std::max(0, x0 / gw * gw);
    y0 = std::max(0, y0 / gh * gh);
    x1 = std::min(w, (x1 + gw - 1) / gw * gw);
    y1 = std::min(h, (y1 + gh - 1) / gh * gh);
  }
  // an EFB pass's area: in steps of 32 pixels (the GPUs' tiles are 16 or 32 wide), then on the driver's granularity
  void EfbAlign(int &x0, int &y0, int &x1, int &y1) const {
    const int w = static_cast<int>(efbColor.width), h = static_cast<int>(efbColor.height);
    x0 = std::max(0, x0 & ~31);
    y0 = std::max(0, y0 & ~31);
    x1 = std::min(w, (x1 + 31) & ~31);
    y1 = std::min(h, (y1 + 31) & ~31);
    Granular(x0, y0, x1, y1, efbGranularity, w, h);
  }
  // "Save bandwidth (Vulkan)" (GxCore::bwSave, the menu, 0.99.8) for a tiling GPU (Mali, Adreno): the clear after a
  // copy (most: the display copy's) no longer begins a pass of its own that loads the whole EFB (colour and depth),
  // clears and stores it for the next pass to load it again. DeferClear keeps it, and the next pass begins on the
  // clear's rect with the load op CLEAR (nothing loaded there, nothing stored before). A pass that needs more than
  // the rect begins as before (loaded, the clear in it); what reads the EFB first (a copy, the flares, the
  // autofocus, the depth for GXPeekZ, a new scale) has it done first (FlushClear).
  // Checked and left out (10.11.2026): copies right after each other already share one end of the EFB pass
  // (CopyPass: the second finds no pass open), and the rifle scope's 24 copies each read the one before; the
  // depth of a picture's last pass left unstored (store op DONT_CARE up to the display copy's clear) is not safe:
  // draws outside the copy's rect follow the last copy for a texture (r101, r104, r222), and the PC's Vulkan
  // (lavapipe) stores it all the same, so its pictures cannot show a mistake.
  struct PendingClear {
    bool on = false, color = false, depth = false;
    float rgba[4] = {0, 0, 0, 0};
    float z = 1.0f;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  } pend;
  VkRenderPass efbVariants[4] = {};  // bit 0 colour cleared at the load, 1 depth cleared
  VkRenderPass EfbVariant(unsigned bits) {
    if (!bits)
      return efbPass;
    VkRenderPass &v = efbVariants[bits & 3];
    if (!v)
      v = MakePass(VK_FORMAT_R8G8B8A8_UNORM, depthFormat,
                   (bits & 1) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD,
                   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                   (bits & 2) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD);
    return v ? v : efbPass;
  }
  bool DeferClear(const GxClearRect &r) override {
    if (!bwSave || samples > 1 || pass == kEfbPass || r.color != r.alpha || !ready)
      return false;
    const int w = static_cast<int>(efbColor.width), h = static_cast<int>(efbColor.height);
    const int x0 = std::max(0, r.rect[0]), y0 = std::max(0, r.rect[1]);
    const int x1 = std::min(w, r.rect[0] + r.rect[2]), y1 = std::min(h, r.rect[1] + r.rect[3]);
    if (x1 <= x0 || y1 <= y0)
      return false;
    if (pend.on && (pend.x0 != x0 || pend.y0 != y0 || pend.x1 != x1 || pend.y1 != y1))
      FlushClear();  // (another rect: the one kept first is done first)
    if (!pend.on) {
      pend = PendingClear();
      pend.x0 = x0;
      pend.y0 = y0;
      pend.x1 = x1;
      pend.y1 = y1;
    }
    pend.on = true;
    if (r.color) {
      pend.color = true;
      std::memcpy(pend.rgba, r.rgba, sizeof(pend.rgba));
    }
    if (r.depth) {
      pend.depth = true;
      pend.z = r.z;
    }
    timing.clearsKept++;
    return true;
  }
  // RE4_GX_BANDWIDTH=log: why a clear is not folded (the PC check)
  static bool BwLog() {
    static const bool on = std::getenv("RE4_GX_BANDWIDTH") && !std::strcmp(std::getenv("RE4_GX_BANDWIDTH"), "log");
    return on;
  }
  // the kept clear done now, on its rect (for what reads the EFB other than a pass's draws)
  void FlushClear() {
    if (pend.on)
      BeginEfbArea(pend.x0, pend.y0, pend.x1, pend.y1);
  }
  void BeginEfbArea(int x0, int y0, int x1, int y1) {
    Begin();
    static const bool partsOff = std::getenv("RE4_GX_VK_PART") && *std::getenv("RE4_GX_VK_PART") == '0';
    const int w = static_cast<int>(efbColor.width), h = static_cast<int>(efbColor.height);
    EfbAlign(x0, y0, x1, y1);
    if (samples > 1 || partsOff || x1 <= x0 || y1 <= y0) {
      x0 = y0 = 0;
      x1 = w;
      y1 = h;
    }
    if (pend.on) {
      // a kept clear (DeferClear): no pass is open
      const PendingClear c = pend;
      pend.on = false;
      // (1.2.3) cleared at the load only where the clear is the whole EFB: a pass on a part of it begun with the load
      // op CLEAR showed a user's nubia NX709S (Adreno 730, driver 0.615 of 2022, "Save bandwidth" on) boxes 16 pixels
      // wide on the 16-pixel grid where the rain's mist was missing over the lake's dock, while the benchmark's view
      // went round (report 01.12.2026; most likely the driver kept its quick depth test, Adreno's low-resolution Z,
      // of the frame before; the PC's lavapipe has none, its pictures never showed it). On a part the clear goes into the pass
      // (loaded), as without "Save bandwidth"; it still begins with the next pass, not with a pass of its own.
      // RE4_GX_BANDWIDTH_PART=1: on parts too, as until 1.2.2 (the PC comparison).
      static const bool partsToo = std::getenv("RE4_GX_BANDWIDTH_PART") && *std::getenv("RE4_GX_BANDWIDTH_PART") == '1';
      const bool whole = c.x0 == 0 && c.y0 == 0 && c.x1 == w && c.y1 == h;
      if (x0 >= c.x0 && y0 >= c.y0 && x1 <= c.x1 && y1 <= c.y1 && (whole || partsToo)) {
        // the pass on the clear's rect, cleared at its load
        BeginEfbRaw(c.x0, c.y0, c.x1, c.y1, (c.color ? 1u : 0u) | (c.depth ? 2u : 0u), &c);
        timing.clearsFolded++;
        return;
      }
      // more than the rect (or a part of the EFB): loaded, the clear in the pass (as before)
      if (BwLog())
        GXLOG("save bandwidth: the clear on %d,%d..%d,%d not folded: the pass wants %d,%d..%d,%d (op %u)%s", c.x0, c.y0,
              c.x1, c.y1, x0, y0, x1, y1, curOpAt, whole ? "" : ", the clear on a part");
      int ux0 = std::min(x0, c.x0), uy0 = std::min(y0, c.y0), ux1 = std::max(x1, c.x1), uy1 = std::max(y1, c.y1);
      EfbAlign(ux0, uy0, ux1, uy1);
      BeginEfbRaw(ux0, uy0, ux1, uy1, 0, nullptr);
      VkClearAttachment a[2]{};
      std::uint32_t n = 0;
      if (c.color) {
        a[n].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        a[n].colorAttachment = 0;
        a[n].clearValue.color = {{c.rgba[0], c.rgba[1], c.rgba[2], c.rgba[3]}};
        n++;
      }
      if (c.depth) {
        a[n].aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        a[n].clearValue.depthStencil = {c.z, 0};
        n++;
      }
      const VkClearRect cr{{{c.x0, c.y0}, {static_cast<std::uint32_t>(c.x1 - c.x0), static_cast<std::uint32_t>(c.y1 - c.y0)}},
                           0, 1};
      vkCmdClearAttachments(F().draw, n, a, 1, &cr);
      return;
    }
    if (pass == kEfbPass) {
      const int ax0 = efbArea.offset.x, ay0 = efbArea.offset.y, ax1 = ax0 + static_cast<int>(efbArea.extent.width),
                ay1 = ay0 + static_cast<int>(efbArea.extent.height);
      if (x0 >= ax0 && y0 >= ay0 && x1 <= ax1 && y1 <= ay1)
        return;
      x0 = std::min(x0, ax0);
      y0 = std::min(y0, ay0);
      x1 = std::max(x1, ax1);
      y1 = std::max(y1, ay1);
      timing.efbWidened++;
    }
    BeginEfbRaw(x0, y0, x1, y1, 0, nullptr);
  }
  // A new EFB pass on x0..x1, y0..y1 (the pass open ends). bits: EfbVariant's (clear: the kept clear's values)
  void BeginEfbRaw(int x0, int y0, int x1, int y1, unsigned bits, const PendingClear *clear) {
    const int w = static_cast<int>(efbColor.width), h = static_cast<int>(efbColor.height);
    efbArea = {{x0, y0}, {static_cast<std::uint32_t>(x1 - x0), static_cast<std::uint32_t>(y1 - y0)}};
    timing.efbPasses++;
    if (x1 - x0 < w || y1 - y0 < h) {
      timing.efbParts++;
      timing.efbPartShare += static_cast<double>(x1 - x0) * (y1 - y0) / (static_cast<double>(w) * h);
      // RE4_GX_VK_PART=log: the first 64 parts in the log (the PC check)
      static const bool logParts = std::getenv("RE4_GX_VK_PART") && !std::strcmp(std::getenv("RE4_GX_VK_PART"), "log");
      static unsigned logged;
      if (logParts && logged < 64) {
        logged++;
        GXLOG("Vulkan: EFB pass on %d,%d..%d,%d of %dx%d (draw %u)", x0, y0, x1, y1, w, h, stats.draws);
      }
    }
    EndPass();
    VkCommandBuffer cb = F().draw;
    Transition(cb, efbColor, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);  // (with MSAA: the resolve's target)
    if (samples > 1) {
      Transition(cb, efbMsColor, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
      Transition(cb, efbMsDepth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
      depthResolved = false;
    } else {
      Transition(cb, efbDepth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    }
    auto rbi = Make<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
    rbi.renderPass = samples > 1 ? efbPass : EfbVariant(bits);
    rbi.framebuffer = efbFb;
    rbi.renderArea = efbArea;
    VkClearValue cv[2]{};
    if (clear && (bits & 3)) {
      cv[0].color = {{clear->rgba[0], clear->rgba[1], clear->rgba[2], clear->rgba[3]}};
      cv[1].depthStencil = {clear->z, 0};
      rbi.clearValueCount = 2;
      rbi.pClearValues = cv;
    }
    vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport vp{0.0f, 0.0f, float(efbColor.width), float(efbColor.height), 0.0f, 1.0f};
    vkCmdSetViewport(cb, 0, 1, &vp);
    efbViewportStale = false;
    pass = kEfbPass;
    boundPipeline = VK_NULL_HANDLE;
    scissorValid = false;
    boundLineWidth = -1.0f;
  }
  // a pass of a fixed shader into `target` (its whole image; load: clear to black, else don't care)
  void BeginTargetPass(VkRenderPass p, Image &target) {
    Begin();
    EndPass();
    if (p == copyPass && PoisonOn())
      PoisonNow(F().draw, target);  // (its DONT_CARE load: what it had is gone)
    if (!target.fb)
      target.fb = MakeFb(p, {target.attach ? target.attach : target.view}, target.width, target.height);
    auto rbi = Make<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
    rbi.renderPass = p;
    rbi.framebuffer = target.fb;
    rbi.renderArea = {{0, 0}, {target.width, target.height}};
    VkClearValue black{};
    black.color = {{0.0f, 0.0f, 0.0f, 1.0f}};
    rbi.clearValueCount = 1;
    rbi.pClearValues = &black;
    vkCmdBeginRenderPass(F().draw, &rbi, VK_SUBPASS_CONTENTS_INLINE);
    pass = kOtherPass;
    boundPipeline = VK_NULL_HANDLE;
    scissorValid = false;
  }

  // ---- shaders and pipelines ----
  VkShaderModule Module(const std::string &glsl, bool vertex, std::string *log) {
    // (made on the render thread: loading for "Dynamic", GxStats::loadUs)
    struct Loading {
      std::uint64_t &us;
      const std::chrono::steady_clock::time_point at = std::chrono::steady_clock::now();
      ~Loading() {
        us += static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - at).count());
      }
    } loading{stats.loadUs};
    std::vector<std::uint32_t> spirv;
    // the SPIR-V a run before compiled (E8), else compiled now and kept
    static const std::uint64_t compiler = Fnv(CompilerName(), std::strlen(CompilerName()));
    const std::uint64_t h = Fnv(glsl.data(), glsl.size(), compiler ^ (vertex ? 0x5653ull : 0x4653ull));
    if (Spirv().Find(h, &spirv)) {
      timing.spirvFound++;
    } else {
      const auto t0 = std::chrono::steady_clock::now();
      if (!CompileGlsl(vertex ? ShaderStage::kVertex : ShaderStage::kFragment, glsl, &spirv, log))
        return VK_NULL_HANDLE;
      timing.compiled++;
      timing.compileMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      Spirv().Put(h, spirv);
    }
    auto sci = Make<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    sci.codeSize = spirv.size() * 4;
    sci.pCode = spirv.data();
    VkShaderModule m = VK_NULL_HANDLE;
    Check(vkCreateShaderModule(dev, &sci, nullptr, &m), "vkCreateShaderModule");
    return m;
  }
  // (from the key with the fields its shaders do not use set to 0, CanonicalShaderKey, 0.99.5: the same shader no
  // longer becomes several programs and pipelines by what earlier draws left in the registers)
  Program *ProgramFor(const ShaderKey &drawn) {
    const ShaderKey k = CanonicalShaderKey(drawn);
    auto it = programs.find(k);
    if (it != programs.end()) {
      it->second.lastUse = stats.chunks;
      return it->second.ok ? &it->second : nullptr;
    }
    Program &p = programs[k];
    p.lastUse = stats.chunks;
    p.key = k;
    std::string log;
    const std::string vs = VulkanGlsl(GxVertexShader(k), true, vk.depthClipControl), fs = GxFragmentGlsl(k, false);
    p.vs = Module(vs, true, &log);
    if (p.vs)
      p.fs = Module(fs, false, &log);
    p.ok = p.vs && p.fs;
    if (!p.ok) {
      stats.shaderErrors++;
      if (stats.shaderErrors <= 4)
        GXLOG("Vulkan shader failed: %s\n--- vertex ---\n%s\n--- fragment ---\n%s", log.c_str(), vs.c_str(), fs.c_str());
      return nullptr;
    }
    stats.programs++;
    stats.programsLive = static_cast<unsigned>(programs.size());
    return &p;
  }
  // the fragment module of a pipeline: a see-through draw's (depth test on, no depth write) writes its own depth where
  // `lrzSafe` is on
  bool DepthOut(const PipeKey &k) const {
    return lrzSafe && k.depthTest && !k.depthWrite && k.depthFunc != VK_COMPARE_OP_ALWAYS;
  }
  VkShaderModule FragmentFor(Program &p, const PipeKey &k) {
    if (!DepthOut(k))
      return p.fs;
    if (!p.fsDepthTried) {
      p.fsDepthTried = true;
      std::string log;
      p.fsDepth = Module(GxFragmentGlsl(p.key, true), false, &log);
      if (!p.fsDepth)
        GXLOG("Vulkan fragment shader with its own depth failed: %s", log.c_str());
    }
    return p.fsDepth ? p.fsDepth : p.fs;
  }
  bool MergedModule(Program &p) {
    if (!p.mergedTried) {
      p.mergedTried = true;
      std::string log;
      p.merged = Module(VulkanGlsl(GxMergedVertexShader(p.key), true, vk.depthClipControl), true, &log);
      if (!p.merged)
        GXLOG("Vulkan merged vertex shader failed: %s", log.c_str());
    }
    return p.merged != VK_NULL_HANDLE;
  }
  VkPipeline PipelineFor(const Program *p, bool merged, unsigned primitive, std::uint32_t layout, std::uint32_t stride) {
    PipeKey k;
    std::memset(&k, 0, sizeof(k));
    k.program = p;
    k.layout = layout;
    k.stride = stride;
    k.merged = merged;
    k.topology = static_cast<std::uint8_t>(primitive);
    k.depthTest = state.depthTest;
    k.depthWrite = state.depthWrite;
    k.depthFunc = static_cast<std::uint8_t>(state.depthTest ? state.depthFunc : 7);
    k.colorWrite = state.colorWrite;
    k.alphaWrite = state.alphaWrite;
    k.blend = state.blend;
    if (state.blend) {
      k.eqColor = state.eqColor;
      k.eqAlpha = state.eqAlpha;
      k.srcColor = state.srcColor;
      k.dstColor = state.dstColor;
      k.srcAlpha = state.srcAlpha;
      k.dstAlpha = state.dstAlpha;
    }
    k.cull = static_cast<std::uint8_t>(primitive == RE4_GX_TRIANGLES ? state.cull : 0);
    if (DepthOut(k))
      timing.depthOut++;
    auto it = pipelines.find(k);
    if (it != pipelines.end())
      return it->second;
    return MakePipeline(k);
  }
  // a GX pipeline from its key (a draw's, or a room's list ahead of its first draw: Prewarm)
  VkPipeline MakePipeline(const PipeKey &k) {
    const auto t0 = std::chrono::steady_clock::now();
    Program *p = const_cast<Program *>(k.program);
    const VkPipeline made = CreateGxPipeline(k, k.merged ? p->merged : p->vs, FragmentFor(*p, k));
    pipelines[k] = made;
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    timing.pipelines++;
    timing.pipelineMs += ms;
    stats.loadUs += static_cast<std::uint64_t>(ms * 1000.0);
    timing.pipelineMax = std::max(timing.pipelineMax, ms);
    // made anew, not from the driver's cache (at least 2 ms): what the app's list missed or had not made yet
    if (ms >= 2.0)
      timing.pipelinesAnew++;
    if (made)
      NotePipe(p->key, k);
    // the driver's cache to disk now and then (the app may end without Release)
    if (++pipelinesSinceSave >= 64 &&
        std::chrono::steady_clock::now() - pipelinesSavedAt > std::chrono::seconds(20))
      SavePipelines(false);
    return made;
  }
  // The pipeline of a GX key with its vertex and fragment modules (`k.program` is not read). Any thread: it reads only
  // what Init made (the EFB's pass, the layout, the samples) and creates into the shared pipeline cache, which the
  // driver keeps safe across threads (AheadThread).
  VkPipeline CreateGxPipeline(const PipeKey &k, VkShaderModule vertexModule, VkShaderModule fragmentModule) {
    const unsigned primitive = k.topology;
    const std::uint32_t layout = k.layout, stride = k.stride;
    // vertex attributes as GL's SetAttributes (gx_gl.cpp)
    VkVertexInputAttributeDescription attrs[15];
    std::uint32_t n = 0, off = 0;
    attrs[n++] = {0, 0, VK_FORMAT_R32G32B32_SFLOAT, off};
    off += 12;
    if (layout & RE4_GX_V_NORMAL) {
      attrs[n++] = {1, 0, VK_FORMAT_R32G32B32_SFLOAT, off};
      off += 12;
      if (layout & RE4_GX_V_BINORMAL_TANGENT) {
        attrs[n++] = {2, 0, VK_FORMAT_R32G32B32_SFLOAT, off};
        attrs[n++] = {3, 0, VK_FORMAT_R32G32B32_SFLOAT, off + 12};
        off += 24;
      }
    }
    for (int c = 0; c < 2; c++)
      if (layout & (c == 0 ? RE4_GX_V_COLOR0 : RE4_GX_V_COLOR1)) {
        attrs[n++] = {static_cast<std::uint32_t>(4 + c), 0, VK_FORMAT_R8G8B8A8_UNORM, off};
        off += 4;
      }
    for (int t = 0; t < 8; t++)
      if (layout & (RE4_GX_V_TEX0 << t)) {
        attrs[n++] = {static_cast<std::uint32_t>(6 + t), 0, VK_FORMAT_R32G32_SFLOAT, off};
        off += 8;
      }
    if (layout & RE4_GX_V_MATRIX)
      attrs[n++] = {14, 0, VK_FORMAT_R32G32B32_UINT, off};
    const VkVertexInputBindingDescription binding{0, std::max<std::uint32_t>(stride, 4), VK_VERTEX_INPUT_RATE_VERTEX};
    auto vin = Make<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
    vin.vertexBindingDescriptionCount = 1;
    vin.pVertexBindingDescriptions = &binding;
    vin.vertexAttributeDescriptionCount = n;
    vin.pVertexAttributeDescriptions = attrs;
    auto ia = Make<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
    ia.topology = primitive == RE4_GX_LINES    ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST
                  : primitive == RE4_GX_POINTS ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST
                                               : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    auto rs = Make<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    static const VkCullModeFlags cull[4] = {VK_CULL_MODE_NONE, VK_CULL_MODE_BACK_BIT, VK_CULL_MODE_FRONT_BIT,
                                            VK_CULL_MODE_FRONT_AND_BACK};
    rs.cullMode = cull[k.cull & 3];
    // GL draws with glFrontFace(GL_CCW) in window coordinates that run upwards; Vulkan's run downwards with the same
    // numbers (the EFB's rows lie in memory alike): the same triangles face the front clockwise here. (Rendering the
    // EFB upside down for GL's edge rule was tried, 08.11.2026: Mesa keeps GL's FBOs unflipped with another edge rule,
    // and the flip moved the vertices' rounding instead: the pictures differed more from GL's.)
    rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
    rs.lineWidth = 1.0f;
    std::vector<VkPipelineShaderStageCreateInfo> stages(2);
    for (auto &s : stages)
      s = Make<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertexModule;
    stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragmentModule;
    stages[1].pName = "main";
    auto ds = Make<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
    ds.depthTestEnable = k.depthTest;
    ds.depthWriteEnable = k.depthTest && k.depthWrite;
    ds.depthCompareOp = static_cast<VkCompareOp>(k.depthFunc);
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = (k.colorWrite ? VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT : 0) |
                         (k.alphaWrite ? VK_COLOR_COMPONENT_A_BIT : 0);
    cba.blendEnable = k.blend;
    // DrawState's factors are in VkBlendFactor's order
    cba.srcColorBlendFactor = static_cast<VkBlendFactor>(k.srcColor);
    cba.dstColorBlendFactor = static_cast<VkBlendFactor>(k.dstColor);
    cba.srcAlphaBlendFactor = static_cast<VkBlendFactor>(k.srcAlpha);
    cba.dstAlphaBlendFactor = static_cast<VkBlendFactor>(k.dstAlpha);
    cba.colorBlendOp = k.eqColor == DrawState::kReverseSubtract ? VK_BLEND_OP_REVERSE_SUBTRACT : VK_BLEND_OP_ADD;
    cba.alphaBlendOp = k.eqAlpha == DrawState::kReverseSubtract ? VK_BLEND_OP_REVERSE_SUBTRACT : VK_BLEND_OP_ADD;
    return MakeGraphics(stages, vin, ia, rs, ds, cba, gxLayout, efbPass, true, vk.depthClipControl);
  }
  // ---- E8: the caches on disk, the room's pipelines ahead ----
  // a room's pipelines: the program's key and the pipeline's state (the key without its program)
  struct PipeRecord {
    ShaderKey key;
    PipeKey k;
  };
  static constexpr std::size_t kPipeStateBytes = 16;  // PipeKey's bytes from `merged` on
  std::string pipelineFile;
  unsigned pipelinesSinceSave = 0;
  std::chrono::steady_clock::time_point pipelinesSavedAt{};
  unsigned pipesRoom = ~0u;
  std::vector<PipeRecord> pipesAhead, roomPipes;
  std::size_t pipesNext = 0;
  std::unordered_set<std::string> roomPipeSeen;
  bool roomPipesDirty = false, aheadLogged = false;
  unsigned aheadPipes = 0, aheadPrograms = 0;
  double aheadSpentMs = 0.0;
  std::string RoomPipesFile(unsigned r) const {
    char name[40];
    std::snprintf(name, sizeof(name), "/room-%03x.vkpipes", r);
    return programCache + name;
  }
  // one record of a pipeline list (PipeBytes: a room's list, the app's list)
  static void ReadPipeRecord(const char *at, PipeRecord *r) {
    std::memset(&r->k, 0, sizeof(r->k));
    std::memcpy(&r->key, at, sizeof(ShaderKey));
    std::memcpy(&r->k.layout, at + sizeof(ShaderKey), 4);
    std::memcpy(&r->k.stride, at + sizeof(ShaderKey) + 4, 4);
    std::memcpy(&r->k.merged, at + sizeof(ShaderKey) + 8, kPipeStateBytes);
  }
  static std::string PipeBytes(const ShaderKey &key, const PipeKey &k) {
    std::string b(reinterpret_cast<const char *>(&key), sizeof(key));
    b.append(reinterpret_cast<const char *>(&k.layout), 4);
    b.append(reinterpret_cast<const char *>(&k.stride), 4);
    b.append(reinterpret_cast<const char *>(&k.merged), kPipeStateBytes);
    return b;
  }
  void NotePipe(const ShaderKey &key, const PipeKey &k) {
    if (programCache.empty() || room == ~0u)
      return;
    if (room != pipesRoom)
      SwitchPipesRoom();
    if (!roomPipeSeen.insert(PipeBytes(key, k)).second)
      return;
    PipeRecord r{key, k};
    r.k.program = nullptr;
    roomPipes.push_back(r);
    roomPipesDirty = true;
  }
  void SaveRoomPipes() {
    roomPipesDirty = false;
    if (programCache.empty() || pipesRoom == ~0u || roomPipes.empty())
      return;
    std::vector<char> data;
    const std::uint32_t head[2] = {static_cast<std::uint32_t>(sizeof(ShaderKey)),
                                   static_cast<std::uint32_t>(roomPipes.size())};
    static const char kMagic[] = "RE4VKP01";
    data.insert(data.end(), kMagic, kMagic + 8);
    data.insert(data.end(), reinterpret_cast<const char *>(head), reinterpret_cast<const char *>(head) + sizeof(head));
    for (const PipeRecord &r : roomPipes) {
      const std::string b = PipeBytes(r.key, r.k);
      data.insert(data.end(), b.begin(), b.end());
    }
    WriteFileBytes(RoomPipesFile(pipesRoom), data);
  }
  // another room: the one before's list saved, the new one's read (its pipelines ahead, and kept when it grows)
  void SwitchPipesRoom() {
    if (roomPipesDirty)
      SaveRoomPipes();
    pipesRoom = room;
    roomPipes.clear();
    roomPipeSeen.clear();
    pipesAhead.clear();
    pipesNext = 0;
    aheadLogged = false;
    aheadPipes = aheadPrograms = 0;
    aheadSpentMs = 0.0;
    if (programCache.empty() || room == ~0u)
      return;
    const std::vector<char> data = ReadFileBytes(RoomPipesFile(room), 16u << 20);
    const std::size_t recordBytes = sizeof(ShaderKey) + 8 + kPipeStateBytes;
    if (data.size() < 16 || std::memcmp(data.data(), "RE4VKP01", 8) != 0)
      return;
    std::uint32_t head[2];
    std::memcpy(head, data.data() + 8, sizeof(head));
    if (head[0] != sizeof(ShaderKey) || data.size() < 16 + static_cast<std::size_t>(head[1]) * recordBytes)
      return;
    for (std::uint32_t i = 0; i < head[1]; i++) {
      PipeRecord r;
      ReadPipeRecord(data.data() + 16 + static_cast<std::size_t>(i) * recordBytes, &r);
      if (roomPipeSeen.insert(PipeBytes(r.key, r.k)).second) {
        roomPipes.push_back(r);
        pipesAhead.push_back(r);
      }
    }
  }
  // the driver's pipeline cache to disk (now: at once, at the end; else on a thread of its own). Since 0.99.5 also its
  // reading (vkGetPipelineCacheData) is off the render thread: with the app's list made ahead the cache holds tens of
  // MB, and reading it every 64 new pipelines was a hitch of its own (found by the Vulkan session, 08.11.2026). One
  // save at a time; Release waits for it before the device goes.
  std::thread saveThread;
  std::atomic<bool> saveBusy{false};
  void SavePipelines(bool now) {
    pipelinesSinceSave = 0;
    pipelinesSavedAt = std::chrono::steady_clock::now();
    if (roomPipesDirty)
      SaveRoomPipes();
    if (pipelineFile.empty() || !pipelineCache || !dev)
      return;
    if (now) {
      JoinSave();
      SaveCacheFile(pipelineFile);
      return;
    }
    if (saveBusy.load())
      return;
    JoinSave();
    saveBusy = true;
    saveThread = std::thread([this, file = pipelineFile] {
      SaveCacheFile(file);
      saveBusy = false;
    });
  }
  void JoinSave() {
    if (saveThread.joinable())
      saveThread.join();
  }
  // ---- the app's pipeline list made ahead on a thread of its own (0.99.5) ----
  // A device made a pipeline when a draw first needed it, ahead only from its own lists of the rooms it saw with
  // Vulkan (room-NNN.vkpipes): every other room stuttered at its first visit, 20-54 ms a pipeline on the Retroid's
  // Adreno 650 (the project owner's report 08.11.2026: r300 246 pipelines in 3.6 s, 38-47 pictures a second; GLES makes
  // all its programs at the start, startWarm in core_mode.cpp). The app's list (asset gx-vkpipes.keys,
  // RE4_GX_VK_PIPE_LIST from CoreActivity; made from the PC's room tours with Vulkan and the devices' reports,
  // port/tools/gx_vkpipe_list.py) goes through AheadThread, below the game's priority: each pipeline is made into the
  // shared pipeline cache and let go, so the draw that needs it later finds it in the driver's cache (under a
  // millisecond). The room the render thread is in comes first (aheadWantRoom). A list gone through to its end is
  // marked (vk-ahead.done: the list's hash, the driver, the samples, centroid and merged draws) and not again.
  // List: "RE4VKL01", the key's size, the pipelines, the rooms; the pipelines (PipeBytes); per room its number,
  // the count and the pipelines' indices (all little-endian 32 bit).
  std::thread aheadThread;
  std::atomic<bool> aheadStop{false};
  std::atomic<unsigned> aheadWantRoom{~0u};  // the render thread's room (Prewarm): its pipelines first
  std::atomic<unsigned> aheadMade{0};        // pipelines made by AheadThread so far (the timing line)
  // At the first chunk (RunBegin), not in SetProgramCache: core_mode applies the menu's PSone demake and merged draws
  // to a new renderer only before its first Run, and both change the pipelines the list needs. The list is read and
  // checked on the thread (a few MB: no hitch on the render thread).
  bool aheadTried = false;
  void StartAhead() {
    aheadTried = true;
    const char *list = std::getenv("RE4_GX_VK_PIPE_LIST");
    if (!list || !*list || programCache.empty() || aheadThread.joinable() || !dev)
      return;
    AheadSettings a;
    a.list = list;
    a.markFile = programCache + "/vk-ahead.done";
    a.cacheFile = pipelineFile;
    a.centroid = options.centroid && samples > 1 ? 1 : 0;
    a.merge = mergeOn;
    a.psx = psxOn;
    a.tevMath = GetTevMath();
    aheadStop = false;
    aheadThread = std::thread([this, a] { AheadThread(a); });
  }
  // what AheadThread works with, taken on the render thread at its start
  struct AheadSettings {
    std::string list, markFile, cacheFile;
    std::uint32_t centroid = 0;
    bool merge = false, psx = false;
    int tevMath = kTevMathShift;  // the way of writing the lerp (gx_selfcheck.cpp picked it for this driver)
  };
  void StopAhead() {
    if (!aheadThread.joinable())
      return;
    // (RE4_GX_AHEAD_WAIT=1, the PC's checks: the renderer waits for the whole list)
    static const bool wait = std::getenv("RE4_GX_AHEAD_WAIT") && *std::getenv("RE4_GX_AHEAD_WAIT") == '1';
    if (!wait)
      aheadStop = true;
    aheadThread.join();  // (at most the pipeline being made: some 50 ms)
  }
  // a shader module of the app's list (AheadThread): its SPIR-V from the store or compiled and kept (as Module, without
  // the render thread's counts)
  VkShaderModule AheadModule(const std::string &glsl, bool vertex, unsigned *compiled) {
    std::vector<std::uint32_t> spirv;
    static const std::uint64_t compiler = Fnv(CompilerName(), std::strlen(CompilerName()));
    const std::uint64_t h = Fnv(glsl.data(), glsl.size(), compiler ^ (vertex ? 0x5653ull : 0x4653ull));
    if (!Spirv().Find(h, &spirv)) {
      std::string log;
      if (!CompileGlsl(vertex ? ShaderStage::kVertex : ShaderStage::kFragment, glsl, &spirv, &log))
        return VK_NULL_HANDLE;
      (*compiled)++;
      Spirv().Put(h, spirv);
    }
    auto sci = Make<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    sci.codeSize = spirv.size() * 4;
    sci.pCode = spirv.data();
    VkShaderModule m = VK_NULL_HANDLE;
    return vkCreateShaderModule(dev, &sci, nullptr, &m) == VK_SUCCESS ? m : VK_NULL_HANDLE;
  }
  // the driver's pipeline cache to `file` (AheadThread, the saving thread of SavePipelines, Release: never in the middle
  // of drawing; it is tens of MB once the app's list is made)
  void SaveCacheFile(const std::string &file) {
    std::size_t size = 0;
    if (file.empty() || vkGetPipelineCacheData(dev, pipelineCache, &size, nullptr) != VK_SUCCESS || !size)
      return;
    if (size > kPipelineFileMost) {
      static std::atomic<bool> told{false};
      if (!told.exchange(true))
        GXLOG("Vulkan caches: the driver's pipeline cache (%zu MB) is over %zu MB: not saved", size >> 20,
              kPipelineFileMost >> 20);
      return;
    }
    std::vector<char> data(size);
    if (vkGetPipelineCacheData(dev, pipelineCache, &size, data.data()) == VK_SUCCESS) {
      data.resize(size);
      WriteFileBytes(file, data);
    }
  }
  void AheadThread(const AheadSettings &a) {
#ifdef __linux__
    pthread_setname_np(pthread_self(), "re4-vk-ahead");
    setpriority(PRIO_PROCESS, 0, 10);  // (this thread: below the game and the renderer)
#endif
    const auto start = std::chrono::steady_clock::now();
    const std::vector<char> data = ReadFileBytes(a.list, 64u << 20);
    std::uint32_t head[3] = {};
    if (data.size() < 20 || std::memcmp(data.data(), "RE4VKL01", 8) != 0) {
      GXLOG("Vulkan pipelines ahead: no list of the app (%s)", a.list.c_str());
      ShaderPrep().state = 2;
      return;
    }
    std::memcpy(head, data.data() + 8, sizeof(head));
    const std::size_t recordBytes = sizeof(ShaderKey) + 8 + kPipeStateBytes;
    if (head[0] != sizeof(ShaderKey) || head[1] > (data.size() - 20) / recordBytes) {
      GXLOG("Vulkan pipelines ahead: the app's list does not fit this renderer (key of %u bytes, %u pipelines)",
            head[0], head[1]);
      ShaderPrep().state = 2;
      return;
    }
    // the mark: the list, the driver, what changes the pipelines (samples, centroid, merged draws, PSone demake, the
    // lerp's way of writing when the movie check chose another one: 0.99.13, the marks before it stay valid; the
    // see-through draws' own fragment shaders on an Adreno: 1.2.6, `lrzSafe`)
    char markText[160];
    std::snprintf(markText, sizeof(markText), "%016llx %016llx%016llx %d %u %d %d",
                  static_cast<unsigned long long>(Fnv(data.data(), data.size())),
                  static_cast<unsigned long long>(Fnv(vk.properties.pipelineCacheUUID, VK_UUID_SIZE)),
                  static_cast<unsigned long long>(vk.properties.vendorID) << 32 | vk.properties.deviceID, samples,
                  a.centroid, a.merge ? 1 : 0, a.psx ? 1 : 0);
    std::string mark = markText;
    if (a.tevMath != kTevMathShift)
      mark += " lerp " + std::to_string(a.tevMath);
    if (lrzSafe)
      mark += " depth-out";
    const std::vector<char> was = ReadFileBytes(a.markFile, 1024);
    if (std::string(was.begin(), was.end()) == mark) {
      GXLOG("Vulkan pipelines ahead: the app's list (%u pipelines) was made on this driver before", head[1]);
      ShaderPrep().total = head[1];
      ShaderPrep().done = head[1];
      ShaderPrep().state = 2;
      return;
    }
    const std::uint32_t count = head[1];
    const char *records = data.data() + 20;
    // the rooms' lists: indices into the pipelines
    std::unordered_map<unsigned, std::vector<std::uint32_t>> byRoom;
    std::size_t at = 20 + static_cast<std::size_t>(count) * recordBytes;
    for (std::uint32_t r = 0; r < head[2] && at + 8 <= data.size(); r++) {
      std::uint32_t room = 0, n = 0;
      std::memcpy(&room, data.data() + at, 4);
      std::memcpy(&n, data.data() + at + 4, 4);
      at += 8;
      if (n > (data.size() - at) / 4)
        break;
      std::vector<std::uint32_t> &v = byRoom[room];
      for (std::uint32_t i = 0; i < n; i++) {
        std::uint32_t index = 0;
        std::memcpy(&index, data.data() + at + static_cast<std::size_t>(i) * 4, 4);
        if (index < count)
          v.push_back(index);
      }
      at += static_cast<std::size_t>(n) * 4;
    }
    std::vector<std::uint8_t> done(count, 0);
    ShaderPrepProgress &prep = ShaderPrep();
    prep.total = count;
    prep.done = 0;
    prep.state = 1;
    struct Modules {
      VkShaderModule vs = VK_NULL_HANDLE, fs = VK_NULL_HANDLE, merged = VK_NULL_HANDLE, fsDepth = VK_NULL_HANDLE;
      bool mergedTried = false, fsDepthTried = false;
    };
    std::unordered_map<ShaderKey, Modules, KeyHash, KeyEqual> modules;
    auto dropModules = [&] {
      for (auto &m : modules)
        for (VkShaderModule s : {m.second.vs, m.second.fs, m.second.merged, m.second.fsDepth})
          if (s)
            vkDestroyShaderModule(dev, s, nullptr);
      modules.clear();
    };
    unsigned made = 0, fresh = 0, failed = 0, skipped = 0, compiled = 0, roomsFirst = 0, freshSinceSave = 0;
    double freshMs = 0.0;
    auto savedAt = std::chrono::steady_clock::now();
    std::size_t next = 0, roomNext = 0;
    unsigned room = ~0u;
    bool finished = false;
    const std::vector<std::uint32_t> *roomList = nullptr;
    while (!aheadStop.load()) {
      // the render thread's room first, then the list in its order
      const unsigned want = aheadWantRoom.load();
      if (want != room) {
        room = want;
        auto it = byRoom.find(room);
        roomList = it != byRoom.end() ? &it->second : nullptr;
        roomNext = 0;
        if (roomList)
          roomsFirst++;
      }
      std::uint32_t i = count;
      while (roomList && roomNext < roomList->size() && i == count) {
        const std::uint32_t c = (*roomList)[roomNext++];
        if (!done[c])
          i = c;
      }
      while (i == count && next < count) {
        if (!done[next])
          i = static_cast<std::uint32_t>(next);
        next++;
      }
      if (i == count) {
        finished = true;  // (the whole list: marked even when the renderer ends right now)
        break;
      }
      done[i] = 1;
      prep.done++;
      PipeRecord r;
      ReadPipeRecord(records + static_cast<std::size_t>(i) * recordBytes, &r);
      // (merged draws without them on: another setting; the list holds no PSone keys)
      if ((r.key.centroid & 2) || (r.k.merged && !a.merge)) {
        skipped++;
        continue;
      }
      // this device's MSAA setting, and the PSone demake's bit for the 3D draws as MakeKey sets it; the key cleaned as
      // ProgramFor cleans it (lists of earlier versions hold the keys as drawn)
      r.key.centroid = a.centroid | (a.psx && !(r.key.orthographic & 1) ? 2u : 0u);
      r.key = CanonicalShaderKey(r.key);
      if (modules.size() >= 256)
        dropModules();  // (the list runs room by room: a program's pipelines lie close together)
      auto found = modules.find(r.key);
      if (found == modules.end()) {
        Modules m;
        m.vs = AheadModule(VulkanGlsl(GxVertexShader(r.key), true, vk.depthClipControl), true, &compiled);
        m.fs = AheadModule(GxFragmentGlsl(r.key, false), false, &compiled);
        found = modules.emplace(r.key, m).first;
      }
      Modules &m = found->second;
      if (r.k.merged && !m.mergedTried) {
        m.mergedTried = true;
        m.merged = AheadModule(VulkanGlsl(GxMergedVertexShader(r.key), true, vk.depthClipControl), true, &compiled);
      }
      // (a see-through draw's fragment shader as MakePipeline takes it: FragmentFor)
      if (DepthOut(r.k) && !m.fsDepthTried) {
        m.fsDepthTried = true;
        m.fsDepth = AheadModule(GxFragmentGlsl(r.key, true), false, &compiled);
      }
      const VkShaderModule vertex = r.k.merged ? m.merged : m.vs;
      const VkShaderModule fragment = DepthOut(r.k) && m.fsDepth ? m.fsDepth : m.fs;
      if (!vertex || !fragment) {
        failed++;
        continue;
      }
      const auto t0 = std::chrono::steady_clock::now();
      const VkPipeline p = CreateGxPipeline(r.k, vertex, fragment);
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      if (!p) {
        failed++;
        continue;
      }
      vkDestroyPipeline(dev, p, nullptr);
      made++;
      aheadMade++;
      // made anew (not from the driver's cache): at least 2 ms
      if (ms >= 2.0) {
        fresh++;
        freshSinceSave++;
        freshMs += ms;
      }
      // the driver's cache to disk now and then (the app may be ended any time)
      if (freshSinceSave >= 200 && std::chrono::steady_clock::now() - savedAt > std::chrono::seconds(30)) {
        SaveCacheFile(a.cacheFile);
        freshSinceSave = 0;
        savedAt = std::chrono::steady_clock::now();
      }
    }
    dropModules();
    const bool all = finished;
    prep.state = 2;
    if (freshSinceSave)
      SaveCacheFile(a.cacheFile);
    if (all)
      WriteFileBytes(a.markFile, std::vector<char>(mark.begin(), mark.end()));
    GXLOG("Vulkan pipelines ahead (the app's list, a thread of its own): %u of %u made (%u anew, %.0f ms; %u from the "
          "driver's cache), %u left out (other settings), %u failed, %u shaders compiled, %u times a room's first, "
          "%.1f s%s",
          made, count, fresh, freshMs, made - fresh, skipped, failed, compiled, roomsFirst,
          std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(),
          all ? "" : " (stopped: the renderer ends)");
  }
  VkPipeline MakeGraphics(const std::vector<VkPipelineShaderStageCreateInfo> &stages,
                          const VkPipelineVertexInputStateCreateInfo &vin,
                          const VkPipelineInputAssemblyStateCreateInfo &ia,
                          const VkPipelineRasterizationStateCreateInfo &rs,
                          const VkPipelineDepthStencilStateCreateInfo &ds, const VkPipelineColorBlendAttachmentState &cba,
                          VkPipelineLayout layout, VkRenderPass renderPass, bool lines, bool glDepth = false) {
    auto vp = Make<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    // GL's clip range for the depth (the GX shaders' depth as GL computes it, VK_EXT_depth_clip_control)
    auto clip = Make<VkPipelineViewportDepthClipControlCreateInfoEXT>(
        VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_DEPTH_CLIP_CONTROL_CREATE_INFO_EXT);
    clip.negativeOneToOne = VK_TRUE;
    if (glDepth)
      vp.pNext = &clip;
    auto ms = Make<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
    ms.rasterizationSamples =
        renderPass == efbPass && samples > 1 ? static_cast<VkSampleCountFlagBits>(samples) : VK_SAMPLE_COUNT_1_BIT;
    auto cb = Make<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
    cb.attachmentCount =
        renderPass == depthResolvePass || renderPass == shadowMapPass || renderPass == shadowScenePass ? 0 : 1;
    cb.pAttachments = &cba;
    VkDynamicState dyn[3] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_LINE_WIDTH};
    auto dy = Make<VkPipelineDynamicStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
    dy.dynamicStateCount = lines && vk.enabled.wideLines ? 3 : 2;
    dy.pDynamicStates = dyn;
    auto gci = Make<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
    gci.stageCount = static_cast<std::uint32_t>(stages.size());
    gci.pStages = stages.data();
    gci.pVertexInputState = &vin;
    gci.pInputAssemblyState = &ia;
    gci.pViewportState = &vp;
    gci.pRasterizationState = &rs;
    gci.pMultisampleState = &ms;
    gci.pDepthStencilState = &ds;
    gci.pColorBlendState = &cb;
    gci.pDynamicState = &dy;
    gci.layout = layout;
    gci.renderPass = renderPass;
    VkPipeline p = VK_NULL_HANDLE;
    if (!Check(vkCreateGraphicsPipelines(dev, pipelineCache, 1, &gci, nullptr, &p), "vkCreateGraphicsPipelines"))
      return VK_NULL_HANDLE;
    return p;
  }
  // a fixed shader's pipeline: the quad (4 vertices, a strip) with `fs`, its constants as push constants, its
  // textures in set 0; plain state with the colour mask `mask`, depth always (written when `depthWrite`)
  bool MakeFixed(Fixed &f, const std::string &vsEs, const std::string &fsEs, VkRenderPass renderPass,
                 VkColorComponentFlags mask, bool depthWrite, std::string *error, bool vkGlsl = false,
                 const VkFixedLayout *given = nullptr, int blend = 0,
                 VkPrimitiveTopology topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP) {
    VkFixedLayout fl;
    std::string vs = vsEs, fs = fsEs;
    if (!vkGlsl) {
      fl = VulkanFixedProgram(vsEs, fsEs, &vs, &fs);
    } else if (given) {
      fl = *given;
    } else {
      fl.constants = {{"color", 0, 16}, {"z", 16, 4}};
      fl.bytes = 32;
    }
    f.constants = fl;
    std::string log;
    VkShaderModule v = Module(vs, true, &log), m = v ? Module(fs, false, &log) : VK_NULL_HANDLE;
    if (!v || !m) {
      *error = "a fixed Vulkan shader: " + log + "\n" + (v ? fs : vs);
      if (v)
        vkDestroyShaderModule(dev, v, nullptr);
      return false;
    }
    // the textures (both stages may read them), then the uniform block (VulkanFixedProgram)
    const VkShaderStageFlags both = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    std::vector<VkDescriptorSetLayoutBinding> b(fl.samplers.size() + (fl.ubo ? 1 : 0));
    for (std::size_t i = 0; i < fl.samplers.size(); i++)
      b[i] = {static_cast<std::uint32_t>(i), VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, both, nullptr};
    if (fl.ubo)
      b.back() = {static_cast<std::uint32_t>(fl.samplers.size()), VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, both, nullptr};
    auto dl = Make<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    dl.bindingCount = static_cast<std::uint32_t>(b.size());
    dl.pBindings = b.data();
    vkCreateDescriptorSetLayout(dev, &dl, nullptr, &f.setLayout);
    VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, std::max(16u, fl.bytes)};
    auto pl = Make<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &f.setLayout;
    pl.pushConstantRangeCount = fl.bytes && !fl.ubo ? 1 : 0;
    pl.pPushConstantRanges = &range;
    vkCreatePipelineLayout(dev, &pl, nullptr, &f.layout);
    std::vector<VkPipelineShaderStageCreateInfo> stages(2);
    for (auto &s : stages)
      s = Make<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = v;
    stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = m;
    stages[1].pName = "main";
    auto vin = Make<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
    auto ia = Make<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
    ia.topology = topology;
    auto rs = Make<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    auto ds = Make<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
    ds.depthTestEnable = depthWrite;
    ds.depthWriteEnable = depthWrite;
    ds.depthCompareOp = VK_COMPARE_OP_ALWAYS;
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = mask;
    if (blend == 1) {  // added to what is there (the lens flares)
      cba.blendEnable = VK_TRUE;
      cba.srcColorBlendFactor = cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
      cba.srcAlphaBlendFactor = cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
      cba.colorBlendOp = cba.alphaBlendOp = VK_BLEND_OP_ADD;
    } else if (blend == 3) {  // a screen over what is there: one + one minus the source's colour (the bloom, 0.99.14)
      cba.blendEnable = VK_TRUE;
      cba.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
      cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
      cba.srcAlphaBlendFactor = cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
      cba.colorBlendOp = cba.alphaBlendOp = VK_BLEND_OP_ADD;
    } else if (blend == 4) {  // what is there times the source's colour (the real-time shadows' mask)
      cba.blendEnable = VK_TRUE;
      cba.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR;
      cba.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO;
      cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
      cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
      cba.colorBlendOp = cba.alphaBlendOp = VK_BLEND_OP_ADD;
    } else if (blend == 2) {  // over what is there by the source's alpha (the autofocus's mix)
      cba.blendEnable = VK_TRUE;
      cba.srcColorBlendFactor = cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
      cba.dstColorBlendFactor = cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
      cba.colorBlendOp = cba.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    f.pipeline = MakeGraphics(stages, vin, ia, rs, ds, cba, f.layout, renderPass, false);
    vkDestroyShaderModule(dev, v, nullptr);
    vkDestroyShaderModule(dev, m, nullptr);
    if (!f.pipeline)
      *error = "a fixed Vulkan pipeline";
    return f.pipeline != VK_NULL_HANDLE;
  }
  void FreeFixed(Fixed &f) {
    if (f.pipeline)
      vkDestroyPipeline(dev, f.pipeline, nullptr);
    if (f.layout)
      vkDestroyPipelineLayout(dev, f.layout, nullptr);
    if (f.setLayout)
      vkDestroyDescriptorSetLayout(dev, f.setLayout, nullptr);
    f = Fixed();
  }
  // a set of combined image samplers from the frame's pools
  VkDescriptorSet TexSet(VkDescriptorSetLayout layout) {
    Frame &f = F();
    if (f.pool >= f.pools.size() || f.poolSets >= kTexSetsPerPool) {
      if (f.pool < f.pools.size() && f.poolSets >= kTexSetsPerPool)
        f.pool++;
      if (f.pool >= f.pools.size()) {
        // (the fixed passes' uniform blocks too, VulkanFixedProgram)
        const VkDescriptorPoolSize size[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kTexSetsPerPool * 8},
                                              {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kTexSetsPerPool / 4}};
        auto pci = Make<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
        pci.maxSets = kTexSetsPerPool;
        pci.poolSizeCount = 2;
        pci.pPoolSizes = size;
        VkDescriptorPool p = VK_NULL_HANDLE;
        if (!Check(vkCreateDescriptorPool(dev, &pci, nullptr, &p), "vkCreateDescriptorPool"))
          return VK_NULL_HANDLE;
        f.pools.push_back(p);
      }
      f.poolSets = 0;
    }
    auto ai = Make<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    ai.descriptorPool = f.pools[f.pool];
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &layout;
    VkDescriptorSet s = VK_NULL_HANDLE;
    if (!Check(vkAllocateDescriptorSets(dev, &ai, &s), "vkAllocateDescriptorSets (textures)"))
      return VK_NULL_HANDLE;
    f.poolSets++;
    return s;
  }
  void WriteImages(VkDescriptorSet set, const VkImageView *views, const VkSampler *samp, std::uint32_t n) {
    VkDescriptorImageInfo info[8];
    VkWriteDescriptorSet w[8];
    for (std::uint32_t i = 0; i < n; i++) {
      info[i] = {samp[i], views[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
      w[i] = Make<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
      w[i].dstSet = set;
      w[i].dstBinding = i;
      w[i].descriptorCount = 1;
      w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      w[i].pImageInfo = &info[i];
    }
    vkUpdateDescriptorSets(dev, n, w, 0, nullptr);
  }
  // lodShift: an HD replacement's (Bound::lodShift), in sixteenths in the key
  // made: the levels below level 0 made by the renderer (Bound::made, 1.1.0), with the levels' count in the key
  VkSampler SamplerOf(std::uint32_t mode0, std::uint32_t mode1, unsigned levels, bool point, float lodShift = 0.0f,
                      bool made = false) {
    const std::uint64_t shift16 = static_cast<std::uint64_t>(std::lround(std::min(15.0f, lodShift) * 16.0f)) & 0xFF;
    const std::uint64_t k = (static_cast<std::uint64_t>(mode1 & 0xFFFF) << 32) | (mode0 & 0x1FF) |
                            (static_cast<std::uint64_t>(levels > 1) << 48) | (static_cast<std::uint64_t>(point) << 49) |
                            shift16 << 50 | static_cast<std::uint64_t>(made ? std::min(levels, 15u) : 0u) << 9;
    auto it = samplers.find(k);
    if (it != samplers.end())
      return it->second;
    const GxSamplerDesc d = SamplerFor(mode0, mode1, levels, point, static_cast<float>(shift16) / 16.0f, made);
    auto sci = Make<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
    static const VkSamplerAddressMode wrap[3] = {VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                                 VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT};
    sci.addressModeU = wrap[d.wrapS];
    sci.addressModeV = wrap[d.wrapT];
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.magFilter = d.magLinear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    sci.minFilter = d.minLinear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    sci.mipmapMode = d.mip == 2 ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.minLod = d.minLod;
    sci.maxLod = d.maxLod;
    if (d.mip == 0) {
      // only the base level (Vulkan has no such mode): the level of the nearest below 0.5, the choice between
      // magnification and minification as with GL's clamp
      sci.maxLod = std::min(d.maxLod, 0.25f);
      sci.minLod = std::min(d.minLod, sci.maxLod);
    }
    sci.anisotropyEnable = d.anisotropy > 1.0f && vk.enabled.samplerAnisotropy;
    sci.maxAnisotropy = std::min(d.anisotropy, vk.properties.limits.maxSamplerAnisotropy);
    VkSampler s = VK_NULL_HANDLE;
    Check(vkCreateSampler(dev, &sci, nullptr, &s), "vkCreateSampler");
    samplers[k] = s;
    return s;
  }
  VkSampler PlainSampler(bool linear) {
    auto sci = Make<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
    sci.magFilter = sci.minFilter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.maxLod = 0.25f;
    VkSampler s = VK_NULL_HANDLE;
    Check(vkCreateSampler(dev, &sci, nullptr, &s), "vkCreateSampler");
    return s;
  }
  // a fixed pass's constants by name (VkFixedLayout)
  template <class T> static void Put(std::vector<std::uint8_t> &pc, const Fixed &f, const char *name, const T &v) {
    if (const VkFixedLayout::Constant *c = f.constants.Find(name))
      std::memcpy(pc.data() + c->offset, &v, std::min<std::size_t>(sizeof(T), c->size));
  }
  // a fixed pass's textures by their names (VulkanFixedProgram numbers them as both stages declare them)
  struct NamedTexture {
    const char *name;
    VkImageView view;
    VkSampler sampler;
  };
  void BindFixedNamed(const Fixed &f, std::initializer_list<NamedTexture> textures, const std::vector<std::uint8_t> &pc) {
    VkImageView views[8]{};
    VkSampler samp[8]{};
    const std::uint32_t n = static_cast<std::uint32_t>(std::min<std::size_t>(8, f.constants.samplers.size()));
    for (std::uint32_t i = 0; i < n; i++)
      for (const NamedTexture &t : textures)
        if (f.constants.samplers[i] == t.name) {
          views[i] = t.view;
          samp[i] = t.sampler;
        }
    BindFixed(f, views, samp, n, pc);
  }
  // an array of `n` elements of `elem` bytes each, at the array's stride (VkFixedLayout)
  static void PutArray(std::vector<std::uint8_t> &pc, const Fixed &f, const char *name, const void *data,
                       std::size_t elem, std::size_t n) {
    if (const VkFixedLayout::Constant *c = f.constants.Find(name))
      for (std::size_t i = 0; i < n && i < c->count; i++)
        std::memcpy(pc.data() + c->offset + i * c->stride, static_cast<const std::uint8_t *>(data) + i * elem,
                    std::min<std::size_t>(elem, c->size));
  }
  void BindFixed(const Fixed &f, const VkImageView *views, const VkSampler *samp, std::uint32_t n,
                 const std::vector<std::uint8_t> &pc) {
    VkCommandBuffer cb = F().draw;
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, f.pipeline);
    boundPipeline = VK_NULL_HANDLE;
    if (pass == kEfbPass)
      efbViewportStale = true;  // (the viewport again before the next GX draw: efbViewportStale)
    if (n || f.constants.ubo) {
      const VkDescriptorSet set = TexSet(f.setLayout);
      if (n)
        WriteImages(set, views, samp, n);
      if (f.constants.ubo) {
        // the constants as a uniform block in the frame's uniform stream (a new buffer there: the GX blocks follow)
        Frame &fr = F();
        const VkDeviceSize align = std::max<VkDeviceSize>(16, vk.properties.limits.minUniformBufferOffsetAlignment);
        std::size_t b = 0;
        VkDeviceSize at = 0;
        const std::size_t before = fr.uniform.size();
        if (!Alloc(fr.uniform, f.constants.bytes, align, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, &b, &at, true))
          return;
        if (fr.uniform.size() != before)
          streamMoved = true;
        std::memcpy(fr.uniform[b].map + at, pc.data(), std::min<std::size_t>(pc.size(), f.constants.bytes));
        VkDescriptorBufferInfo info{fr.uniform[b].buffer, at, f.constants.bytes};
        auto w = Make<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        w.dstSet = set;
        w.dstBinding = static_cast<std::uint32_t>(f.constants.samplers.size());
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        w.pBufferInfo = &info;
        vkUpdateDescriptorSets(dev, 1, &w, 0, nullptr);
      }
      vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, f.layout, 0, 1, &set, 0, nullptr);
      boundTex = boundUbo = VK_NULL_HANDLE;
    }
    if (!pc.empty() && !f.constants.ubo)
      vkCmdPushConstants(cb, f.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                         static_cast<std::uint32_t>(pc.size()), pc.data());
    constantsValid = false;
  }

  // ---- GxCore: Run's GPU side ----
  std::uintptr_t ProgramTag() const override { return reinterpret_cast<std::uintptr_t>(keyProgram); }
  // the frames the GPU finished (their fences), without waiting
  void Poll() {
    for (Frame &f : frames)
      if (f.pending && vkGetFenceStatus(dev, f.fence) == VK_SUCCESS)
        done = std::max(done, f.serial);
  }
  void RunBegin() override {
    if (!aheadTried && !interpPass)
      StartAhead();  // the app's pipeline list (RE4_GX_VK_PIPE_LIST) on a thread of its own
    stats.pipelinesAhead = aheadMade.load();
    if (!interpPass && peekReady)
      DeliverDepth();  // the depth maps the GPU finished since the last chunk go to the core
    Begin();
    F().ran = true;  // its GPU time is a picture's (ReadGpuTime)
  }
  void UploadChunk(const Re4GxChunk &chunk) override {
    Begin();
    Frame &f = F();
    const VkDeviceSize vbytes = std::max<VkDeviceSize>(chunk.vertexBytes, 4);
    const VkDeviceSize own = static_cast<VkDeviceSize>(chunk.indexCount) * 2, moved = mergeIndices.size() * 2;
    std::size_t vb = 0, ib = 0;
    VkDeviceSize vo = 0, io = 0;
    const VkBufferUsageFlags usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    if (!Alloc(f.vertex, vbytes, 64, usage, &vb, &vo) || !Alloc(f.vertex, std::max<VkDeviceSize>(own + moved, 4), 64, usage, &ib, &io))
      return;
    if (chunk.vertexBytes)
      std::memcpy(f.vertex[vb].map + vo, chunk.vertices, chunk.vertexBytes);
    if (own)
      std::memcpy(f.vertex[ib].map + io, chunk.indices, own);
    if (moved)
      std::memcpy(f.vertex[ib].map + io + own, mergeIndices.data(), moved);
    vtxBuffer = f.vertex[vb].buffer;
    vtxBase = vo;
    idxBuffer = f.vertex[ib].buffer;
    idxBase = io;
    stats.ringChunks++;
  }
  void RunState() override {
    // every uniform block again at its first draw (as GL's uniform stream)
    Dirty(0, static_cast<int>(sizeof(XfBlock) / 16));
    for (bool &v : xfSentValid)
      v = false;
    pxDirty = true;
    pxValid = false;
  }
  void RunEnd() override {
    // how far the GPU is behind: frames submitted and not finished; of a split frame its work (SubmitWork), as GL's
    // fence after a chunk: its screen's commands wait for the display's image, not for the GPU
    unsigned behind = 0;
    for (Frame &f : frames) {
      const bool late = f.workPending ? vkGetFenceStatus(dev, f.workFence) == VK_NOT_READY
                                      : f.pending && vkGetFenceStatus(dev, f.fence) == VK_NOT_READY;
      if (late)
        behind++;
    }
    stats.behindSum += behind;
    stats.behindChecks++;
    stats.behindCount[std::min(behind, 8u)]++;
  }
  void RunLeave() override {}
  // ---- the lens flares (E5, as GlRenderer::FlarePass): after the scene's last 3D draw the visibility pass (each
  // slot's followed visibility and colour from the picture's depth and colour, into a 32 x 2 image), then the
  // flares added into the EFB's colour ----
  bool MakeFlares() {
    std::string error;
    const VkColorComponentFlags rgb = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    if (!MakeFixed(flareVisFx, fixed::kFlareQuadVs, fixed::kFlareVisFs, copyPass, rgb | VK_COLOR_COMPONENT_A_BIT,
                   false, &error) ||
        !MakeFixed(flareFx, fixed::kFlareVs, fixed::kFlareFs, efbPass, rgb, false, &error, false, nullptr, 1,
                   VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)) {
      GXLOG("lens flares (Vulkan): shader failed: %s", error.c_str());
      return false;
    }
    Begin();
    EndPass();
    VkCommandBuffer cb = F().draw;
    const VkClearColorValue zero{{0.0f, 0.0f, 0.0f, 0.0f}};
    const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    for (Image &v : flareVis) {
      if (!MakeImage(v, kFlareSlots, 2, 1, VK_FORMAT_R8G8B8A8_UNORM,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                     VK_IMAGE_ASPECT_COLOR_BIT))
        return false;
      Transition(cb, v, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
      vkCmdClearColorImage(cb, v.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &all);
      Transition(cb, v, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    return true;
  }
  void FlarePass() override {
    FlushClear();
    flareDone = true;
    FlareTrack();
    flareCands.clear();
    bool any = false;
    for (const FlareSlot &sl : flareSlot)
      any = any || sl.lost >= 0;
    if (!any || flareFailed)
      return;
    if (!flareFx.pipeline && !MakeFlares()) {
      flareFailed = true;
      return;
    }
    static const char *flareLogEnv = std::getenv("RE4_GX_FLARE_LOG");
    const bool log2 = flareLogEnv && *flareLogEnv == '2';
    const int fw = Lo(kEfbWidth), fh = Lo(kEfbHeight);
    const float sc = Sf(1);
    float slots[kFlareSlots][4], lights[kFlareSlots][4];
    for (int i = 0; i < kFlareSlots; i++) {
      const FlareSlot &sl = flareSlot[i];
      slots[i][0] = sl.x * sc;
      slots[i][1] = sl.y * sc;
      slots[i][2] = sl.z;
      // state (0 free, 1 seen, 2 new, 3 lost, 4 seen but not yet in 4 pictures, 5 missing for one or two pictures
      // but still flaring: halos, 1.3.1) + 8 x the radius in EFB texels
      slots[i][3] = (sl.lost < 0    ? 0.0f
                     : sl.lost > 0 ? (sl.age >= 4 ? 5.0f : 3.0f)
                     : sl.fresh    ? 2.0f
                     : sl.age < 4  ? 4.0f
                                   : 1.0f) +
                    (sl.lost < 0 ? 0.0f : 8.0f * std::floor(sl.r * sc));
      // where its light itself is (halos, 1.3.1: the star stays put while the light jitters)
      lights[i][0] = (flareHalos ? sl.lightX : sl.x) * sc;
      lights[i][1] = (flareHalos ? sl.lightY : sl.y) * sc;
      lights[i][2] = lights[i][3] = 0.0f;
    }
    // the picture's depth and colour (MSAA: resolved), as the autofocus reads them
    ResolveDepth();
    Begin();
    EndPass();
    VkCommandBuffer cb = F().draw;
    Transition(cb, efbDepth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    Transition(cb, efbColor, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    const int next = flareVisCur ^ 1;
    Transition(cb, flareVis[flareVisCur], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    BeginTargetPass(copyPass, flareVis[next]);
    flareVis[next].layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    const VkViewport vvp{0.0f, 0.0f, float(kFlareSlots), 2.0f, 0.0f, 1.0f};
    const VkRect2D vsc{{0, 0}, {static_cast<std::uint32_t>(kFlareSlots), 2}};
    vkCmdSetViewport(cb, 0, 1, &vvp);
    vkCmdSetScissor(cb, 0, 1, &vsc);
    std::vector<std::uint8_t> pc(flareVisFx.constants.bytes, 0);
    PutArray(pc, flareVisFx, "slot", slots, sizeof(slots[0]), kFlareSlots);
    PutArray(pc, flareVisFx, "light", lights, sizeof(lights[0]), kFlareSlots);
    const float visSize[4] = {static_cast<float>(fw), static_cast<float>(fh), std::max(1.0f, 1.5f * sc),
                              log2 ? 1.0f : 0.0f};
    Put(pc, flareVisFx, "size", visSize);
    const VkImageView views[3] = {efbDepth.view, efbColor.view, flareVis[flareVisCur].view};
    const VkSampler samp[3] = {nearestClamp, nearestClamp, nearestClamp};
    BindFixed(flareVisFx, views, samp, 3, pc);
    vkCmdDraw(cb, 4, 1, 0, 0);
    EndPass();
    // the flares' vertex shader reads the visibility (the pass's end lets only fragment shaders wait: VertexWait)
    {
      auto mb = Make<VkMemoryBarrier>(VK_STRUCTURE_TYPE_MEMORY_BARRIER);
      mb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
      mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, 0, 1,
                           &mb, 0, nullptr, 0, nullptr);
    }
    flareVisCur = next;
    // the flares: their radius in EFB texels in slot.z; strength: at most about a third of white
    float ghosts[kFlareSlots], crowds[kFlareSlots];
    for (int i = 0; i < kFlareSlots; i++) {
      slots[i][2] = flareSlot[i].r * sc;
      ghosts[i] = flareSlot[i].ghost;
      crowds[i] = flareSlot[i].crowd;
    }
    BeginEfbPass();
    const VkRect2D whole{{0, 0}, {efbColor.width, efbColor.height}};
    vkCmdSetScissor(cb, 0, 1, &whole);
    scissorValid = false;
    std::vector<std::uint8_t> pf(flareFx.constants.bytes, 0);
    PutArray(pf, flareFx, "slot", slots, sizeof(slots[0]), kFlareSlots);
    PutArray(pf, flareFx, "ghost", ghosts, sizeof(float), kFlareSlots);
    PutArray(pf, flareFx, "crowd", crowds, sizeof(float), kFlareSlots);
    const float flareSize[4] = {static_cast<float>(fw), static_cast<float>(fh), flareHalos ? 0.0f : 1.0f, 0.5f};
    Put(pf, flareFx, "size", flareSize);
    const VkImageView vis = flareVis[flareVisCur].view;
    BindFixed(flareFx, &vis, &nearestClamp, 1, pf);
    vkCmdDraw(cb, 36 * kFlareSlots, 1, 0, 0);
  }
  // ---- bloom (0.99.13, as GlRenderer::BloomPass): after the scene's last 3D draw its bright parts into
  // bloomImg[0] (one texel per 2 x `halves` EFB texels each way), blurred there, added into the EFB's colour ----
  bool MakeBloom() {
    std::string error;
    const VkColorComponentFlags rgb = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    if (!FilterProgram(bloomKeyFx, fixed::kQuadVs, fixed::kBloomKeyFs, "bloom") ||
        !FilterProgram(bloomPickFx, fixed::kQuadVs, fixed::kBloomPickFs, "bloom") ||
        !FilterProgram(bloomBlurFx, fixed::kQuadVs, fixed::kBloomBlurFs, "bloom") ||
        !MakeFixed(bloomAddFx, fixed::kQuadVs, fixed::kBloomAddFs, efbPass, rgb, false, &error, false, nullptr, 3)) {
      if (!error.empty())
        GXLOG("bloom (Vulkan): shader failed: %s", error.c_str());
      for (Fixed *f : {&bloomKeyFx, &bloomPickFx, &bloomBlurFx, &bloomAddFx})
        FreeFixed(*f);
      return false;
    }
    return true;
  }
  void BloomPass() override {
    FlushClear();
    int region[4];
    if (bloomFailed || !BloomRegion(region))
      return;
    if (!bloomAddFx.pipeline && !MakeBloom()) {
      bloomFailed = true;  // off for good on this driver (the menu's choice stays)
      return;
    }
    const BloomLook &look = BloomLookOf(bloomLevel);
    const int f = 2 * std::max(1, halves);  // a texel per 4 x 4 game pixels (halves: texels per 2 game pixels)
    const int taps = std::min(f, 4);
    const int bw = (region[2] + f - 1) / f, bh = (region[3] + f - 1) / f;
    if (!FilterImage(bloomImg[0], bw, bh) || !FilterImage(bloomImg[1], bw, bh) || !FilterImage(bloomImg[2], bw, bh) ||
        !FilterImage(bloomKeyImg, 1, 1)) {
      bloomFailed = true;
      return;
    }
    float halos[8][4];
    BloomHalos(halos);
    const float rf[4] = {float(region[0]), float(region[1]), float(region[2]), float(region[3])};
    const float keep[4] = {look.keepMax, look.cap, look.least, look.power};
    {
      // the scene's key: the threshold and the budget's scale (kBloomKeyFs)
      std::vector<std::uint8_t> pc(bloomKeyFx.constants.bytes, 0);
      Put(pc, bloomKeyFx, "region", rf);
      const float pick[4] = {look.base, look.slope, look.lo, look.hi};
      Put(pc, bloomKeyFx, "pick", pick);
      Put(pc, bloomKeyFx, "keep", keep);
      Image *from[1] = {&efbColor};
      FilterPass(bloomKeyFx, bloomKeyImg, from, 1, pc);
    }
    {
      std::vector<std::uint8_t> pc(bloomPickFx.constants.bytes, 0);
      Put(pc, bloomPickFx, "region", rf);
      const float size[4] = {float(bw), float(bh), float(f), float(taps)};
      Put(pc, bloomPickFx, "size", size);
      Put(pc, bloomPickFx, "keep", keep);
      PutArray(pc, bloomPickFx, "halo", halos, sizeof(halos[0]), 8);
      Image *from[2] = {&efbColor, &bloomKeyImg};  // (src, key: as the shader declares them)
      FilterPass(bloomPickFx, bloomImg[0], from, 2, pc);
    }
    // the first pair into bloomImg[2] (the narrow glow, kept), the others from there into bloomImg[0] (the wide one)
    for (int b = 0; b < look.blurs; b++) {
      const float spread = BloomLook::Spread(b);
      std::vector<std::uint8_t> pc(bloomBlurFx.constants.bytes, 0);
      const float h[4] = {spread / float(bw), 0.0f, float(bw), float(bh)};
      Put(pc, bloomBlurFx, "dir", h);
      Image *a[1] = {b == 1 ? &bloomImg[2] : &bloomImg[0]};
      FilterPass(bloomBlurFx, bloomImg[1], a, 1, pc);
      const float v[4] = {0.0f, spread / float(bh), float(bw), float(bh)};
      Put(pc, bloomBlurFx, "dir", v);
      Image *c[1] = {&bloomImg[1]};
      FilterPass(bloomBlurFx, b == 0 ? bloomImg[2] : bloomImg[0], c, 1, pc);
    }
    Image &wide = look.blurs >= 2 ? bloomImg[0] : bloomImg[2];
    // added into the EFB's colour over the scene's part (the EFB pass goes on with the full viewport)
    VkCommandBuffer cb = F().draw;
    BeginEfbPass();
    const VkRect2D sc{{region[0], region[1]}, {static_cast<std::uint32_t>(region[2]), static_cast<std::uint32_t>(region[3])}};
    vkCmdSetScissor(cb, 0, 1, &sc);
    scissorValid = false;
    std::vector<std::uint8_t> pa(bloomAddFx.constants.bytes, 0);
    Put(pa, bloomAddFx, "region", rf);
    const float size[4] = {float(bw), float(bh), float(f), look.strength};
    Put(pa, bloomAddFx, "size", size);
    const float glow[4] = {look.core, 0.0f, 0.0f, 0.0f};
    Put(pa, bloomAddFx, "glow", glow);
    BindFixedNamed(bloomAddFx, {{"bloom", wide.view, linearClamp}, {"core", bloomImg[2].view, linearClamp}}, pa);
    vkCmdDraw(cb, 4, 1, 0, 0);
    stats.bloomPasses++;
  }
  // ---- real-time shadows of the figures and objects (GxCore::ShadowMark; as
  // GlRenderer::ShadowPass, the same shaders) ----
  Fixed shadowDepthFx, shadowMarkFx, shadowMaskFx, shadowApplyFx;
  // the depth maps (the figures', the objects'), the casters' marks (the EFB's size; red the figures, green the
  // objects), the mask (a texel per GameCube pixel of the scene's part)
  Image shadowAtlas, shadowMarks, shadowMask;
  // the depth map's pass (its depth only), the marks' pass (their colour, the EFB's depth loaded and kept)
  VkRenderPass shadowMapPass = VK_NULL_HANDLE, shadowMarkPass = VK_NULL_HANDLE;
  VkExtent2D shadowGranularity{1, 1};  // (1.2.6) vkGetRenderAreaGranularity of shadowMapPass
  VkFramebuffer shadowMarkFb = VK_NULL_HANDLE;
  VkImageView shadowMarkFbDepth = VK_NULL_HANDLE;  // the EFB depth view shadowMarkFb was made with
  VkSampler shadowCompare = VK_NULL_HANDLE;        // the map compared (sampler2DShadow), linear where it can
  // (1.2.2) the figures' alpha-cut parts (ShadowCut): their pipelines (none: they cast nothing on this driver) and the
  // textures read linearly and repeated
  Fixed shadowCutFx, shadowCutMarkFx;
  VkSampler shadowCutSampler = VK_NULL_HANDLE;
  VkFormat shadowFormat = VK_FORMAT_UNDEFINED;
  // Without MSAA the marks' pass tests against a copy of the EFB's depth (1.1.3), never the EFB's own: with the
  // EFB's depth image a depth attachment of the marks' framebuffer too, an Adreno 735 (Xiaomi Poco F6, driver
  // 0.762, user report of 26.11.2026) gave the EFB pass after the shadows a depth as if cleared to the far plane:
  // what the game draws after the shadow mark (the house's inside in r100, the fog's sheets) showed through the
  // walls in front of it. The PC's lavapipe and the validation layers (also the synchronisation's) found nothing.
  // The copy is drawn as the MSAA path resolves its depth (the EFB's depth sampled, as the autofocus and GXPeekZ
  // read it in the middle of a picture on every GPU); with MSAA efbDepth is such a copy already.
  // 1.1.5: not the cause there. A test build (e6e5a968) put the depth back after the shadows and checked it twice a
  // run: on that Adreno 735 the EFB's depth after the shadows was the same as before them ("the depth held"), and the
  // walls stayed see-through; the putting back and the check are out again. The cause is still open (the project
  // owner parked it, 26.11.2026).
  Image shadowScene;
  VkRenderPass shadowScenePass = VK_NULL_HANDLE;
  Fixed shadowSceneFx;

  // a pipeline of the casters' triangles (three floats a corner at location 0): the depth maps' (test LESS, written,
  // pushed back) or the marks' (test LEQUAL against the EFB's depth, not written, pulled forward; blended by the
  // larger, so that a figure's red and an object's green both stay)
  bool MakeShadowPipe(Fixed &f, const char *vsEs, const char *fsEs, VkRenderPass renderPass, bool map,
                      std::string *error, bool cut = false) {
    std::string vs, fs;
    f.constants = VulkanFixedProgram(vsEs, fsEs, &vs, &fs);
    std::string log;
    VkShaderModule v = Module(vs, true, &log), m = v ? Module(fs, false, &log) : VK_NULL_HANDLE;
    if (!v || !m) {
      *error = "a shadow shader: " + log + "\n" + (v ? fs : vs);
      if (v)
        vkDestroyShaderModule(dev, v, nullptr);
      return false;
    }
    // (1.2.2) a cut part's texture (kShadowCutFs's cut)
    std::vector<VkDescriptorSetLayoutBinding> tb(f.constants.samplers.size());
    for (std::size_t i = 0; i < tb.size(); i++)
      tb[i] = {static_cast<std::uint32_t>(i), VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    auto dl = Make<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    dl.bindingCount = static_cast<std::uint32_t>(tb.size());
    dl.pBindings = tb.empty() ? nullptr : tb.data();
    vkCreateDescriptorSetLayout(dev, &dl, nullptr, &f.setLayout);
    VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                              std::max(16u, f.constants.bytes)};
    auto pl = Make<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &f.setLayout;
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &range;
    vkCreatePipelineLayout(dev, &pl, nullptr, &f.layout);
    std::vector<VkPipelineShaderStageCreateInfo> stages(2);
    for (auto &s : stages)
      s = Make<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = v;
    stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = m;
    stages[1].pName = "main";
    const VkVertexInputBindingDescription bind{0, cut ? 20u : 12u, VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputAttributeDescription attr[2] = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
                                                       {1, 0, VK_FORMAT_R32G32_SFLOAT, 12}};
    auto vin = Make<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
    vin.vertexBindingDescriptionCount = 1;
    vin.pVertexBindingDescriptions = &bind;
    vin.vertexAttributeDescriptionCount = cut ? 2 : 1;
    vin.pVertexAttributeDescriptions = attr;
    auto ia = Make<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    auto rs = Make<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    rs.depthBiasEnable = VK_TRUE;
    rs.depthBiasConstantFactor = map ? 2.0f : -4.0f;
    rs.depthBiasSlopeFactor = map ? 1.5f : -1.0f;
    auto ds = Make<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = map ? VK_TRUE : VK_FALSE;
    ds.depthCompareOp = map ? VK_COMPARE_OP_LESS : VK_COMPARE_OP_LESS_OR_EQUAL;
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                         VK_COLOR_COMPONENT_A_BIT;
    if (!map) {
      cba.blendEnable = VK_TRUE;
      cba.srcColorBlendFactor = cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
      cba.srcAlphaBlendFactor = cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
      cba.colorBlendOp = cba.alphaBlendOp = VK_BLEND_OP_MAX;
    }
    // (1.1.0) the marks in GL's clip range where the GX pipelines draw in it (VK_EXT_depth_clip_control): the same
    // depth as the EFB's to the last bit, as with OpenGL ES; the map keeps Vulkan's 0..1 (only the mask reads it)
    f.pipeline = MakeGraphics(stages, vin, ia, rs, ds, cba, f.layout, renderPass, false, !map && vk.depthClipControl);
    vkDestroyShaderModule(dev, v, nullptr);
    vkDestroyShaderModule(dev, m, nullptr);
    if (!f.pipeline)
      *error = "a shadow pipeline";
    return f.pipeline != VK_NULL_HANDLE;
  }

  bool MakeShadow() {
    // the map's format: 16 bits are plenty (its depth spans a few metres), drawn into and sampled; linear filtering
    // for the comparison where the format allows it
    const VkFormat formats[] = {VK_FORMAT_D16_UNORM, VK_FORMAT_D32_SFLOAT, depthFormat};
    shadowFormat = vk.PickFormat(formats, 3, VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT |
                                                 VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT);
    if (shadowFormat == VK_FORMAT_UNDEFINED) {
      GXLOG("real-time shadows (Vulkan): no depth format for the map");
      return false;
    }
    VkFormatProperties fp{};
    vkGetPhysicalDeviceFormatProperties(vk.physical, shadowFormat, &fp);
    const bool linear = (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0;
    {
      VkAttachmentDescription a{};
      a.format = shadowFormat;
      a.samples = VK_SAMPLE_COUNT_1_BIT;
      a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
      a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
      a.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
      a.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      VkAttachmentReference dref{0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
      VkSubpassDescription sub{};
      sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
      sub.pDepthStencilAttachment = &dref;
      VkSubpassDependency dep[2]{};
      PassDependencies(dep);
      auto rci = Make<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
      rci.attachmentCount = 1;
      rci.pAttachments = &a;
      rci.subpassCount = 1;
      rci.pSubpasses = &sub;
      rci.dependencyCount = 2;
      rci.pDependencies = dep;
      if (!Check(vkCreateRenderPass(dev, &rci, nullptr, &shadowMapPass), "vkCreateRenderPass (shadow map)"))
        return false;
      shadowGranularity = {1, 1};
      if (vkGetRenderAreaGranularity)
        vkGetRenderAreaGranularity(dev, shadowMapPass, &shadowGranularity);  // (1.2.6: the atlas's part, efbArea)
      GranularityTest(shadowGranularity);
    }
    // the marks: their colour cleared, the EFB's depth (single-sampled: with MSAA the resolved copy) loaded and kept
    shadowMarkPass = MakePass(VK_FORMAT_R8G8B8A8_UNORM, depthFormat, VK_ATTACHMENT_LOAD_OP_CLEAR,
                              VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                              VK_ATTACHMENT_LOAD_OP_LOAD);
    auto sci = Make<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
    sci.magFilter = sci.minFilter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.compareEnable = VK_TRUE;
    sci.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    sci.maxLod = 0.25f;
    if (!shadowMarkPass || !Check(vkCreateSampler(dev, &sci, nullptr, &shadowCompare), "vkCreateSampler (shadow)"))
      return false;
    std::string error;
    const VkColorComponentFlags rgb = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    const VkColorComponentFlags all = rgb | VK_COLOR_COMPONENT_A_BIT;
    {
      // (made with MSAA too: the menu may turn it off while the shadows stay)
      shadowScenePass = MakeDepthPass(depthFormat);
      VkFixedLayout l;
      l.samplers = {"src"};
      if (!shadowScenePass ||
          !MakeFixed(shadowSceneFx, kDepthResolveVs, kDepthCopyFs, shadowScenePass, 0, true, &error, true, &l)) {
        GXLOG("real-time shadows (Vulkan): the depth's copy: %s", error.c_str());
        return false;
      }
    }
    if (!MakeShadowPipe(shadowDepthFx, fixed::kShadowDepthVs, fixed::kShadowDepthFs, shadowMapPass, true, &error) ||
        !MakeShadowPipe(shadowMarkFx, fixed::kShadowMarkVs, fixed::kShadowMarkFs, shadowMarkPass, false, &error) ||
        !MakeFixed(shadowMaskFx, fixed::kQuadVs, fixed::kShadowMaskFs, copyPass, all, false, &error) ||
        !MakeFixed(shadowApplyFx, fixed::kQuadVs, fixed::kShadowApplyFs, efbPass, rgb, false, &error, false, nullptr,
                   4)) {
      GXLOG("real-time shadows (Vulkan): %s", error.c_str());
      return false;
    }
    // (1.2.2) the alpha-cut parts' pipelines: without them the hair casts nothing, as before (the rest stays)
    std::string cutError;
    if (!MakeShadowPipe(shadowCutFx, fixed::kShadowCutVs, fixed::kShadowCutFs, shadowMapPass, true, &cutError, true) ||
        !MakeShadowPipe(shadowCutMarkFx, fixed::kShadowCutMarkVs, fixed::kShadowCutMarkFs, shadowMarkPass, false,
                        &cutError, true)) {
      GXLOG("real-time shadows (Vulkan): the cut parts (hair casts no shadow): %s", cutError.c_str());
      FreeFixed(shadowCutFx);
      FreeFixed(shadowCutMarkFx);
    } else {
      auto cs = Make<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
      cs.magFilter = cs.minFilter = VK_FILTER_LINEAR;
      cs.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
      cs.addressModeU = cs.addressModeV = cs.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
      cs.maxLod = 0.25f;
      if (!Check(vkCreateSampler(dev, &cs, nullptr, &shadowCutSampler), "vkCreateSampler (shadow cut)")) {
        FreeFixed(shadowCutFx);
        FreeFixed(shadowCutMarkFx);
      }
    }
    return true;
  }

  // (1.2.2) the figures' alpha-cut parts (ShadowCut) with `f` (`pc` its constants but the cut's least alpha), each
  // cut by its texture (one the GPU reads now); `shownOnly`: only those in the EFB already (the marks)
  int ShadowCuts(const Fixed &f, std::vector<std::uint8_t> pc, VkBuffer vb, VkDeviceSize offset, bool shownOnly) {
    VkCommandBuffer cb = F().draw;
    bool bound = false;
    int drawn = 0;
    for (const ShadowCut &c : shadowCuts) {
      if (shownOnly && !c.shown)
        continue;
      const Image *img = ImageOf(c.tex);
      if (!img || !img->view || img->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
        continue;
      const float least[4] = {c.least, 0.0f, 0.0f, 0.0f};
      Put(pc, f, "cutAlpha", least);
      const VkImageView view = img->view;
      BindFixed(f, &view, &shadowCutSampler, 1, pc);
      if (!bound) {
        vkCmdBindVertexBuffers(cb, 0, 1, &vb, &offset);
        bound = true;
      }
      vkCmdDraw(cb, c.corners, 1, c.first, 0);
      drawn++;
    }
    return drawn;
  }

  // the depth atlas (2 x 2 tiles, stage 5) at its size
  bool ShadowAtlasImage(int size) {
    Image &m = shadowAtlas;
    if (m.image && m.width != static_cast<unsigned>(size))
      Trash(m);
    if (!m.image) {
      if (!MakeImage(m, static_cast<unsigned>(size), static_cast<unsigned>(size), 1, shadowFormat,
                     VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT))
        return false;
      m.fb = MakeFb(shadowMapPass, {m.view}, m.width, m.height);
    }
    return m.fb != VK_NULL_HANDLE;
  }

  // the atlas, the marks (the EFB's size) and the mask at their sizes
  bool ShadowImages(const ShadowParams &s) {
    if (!ShadowAtlasImage(s.atlas))
      return false;
    if (shadowMarks.image && (shadowMarks.width != efbColor.width || shadowMarks.height != efbColor.height)) {
      Trash(shadowMarks);
      if (shadowMarkFb) {
        const VkDevice d = dev;
        const VkFramebuffer fb = shadowMarkFb;
        F().trash.push_back([d, fb]() { vkDestroyFramebuffer(d, fb, nullptr); });
      }
      shadowMarkFb = VK_NULL_HANDLE;
    }
    if (!shadowMarks.image &&
        !MakeImage(shadowMarks, efbColor.width, efbColor.height, 1, VK_FORMAT_R8G8B8A8_UNORM,
                   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT))
      return false;
    // the marks' depth: with MSAA the resolved one (efbDepth), else the shadows' own copy (shadowScene)
    VkImageView depthView = efbDepth.attach ? efbDepth.attach : efbDepth.view;
    if (samples <= 1) {
      if (shadowScene.image && (shadowScene.width != efbDepth.width || shadowScene.height != efbDepth.height))
        Trash(shadowScene);
      if (!shadowScene.image) {
        if (!MakeImage(shadowScene, efbDepth.width, efbDepth.height, 1, depthFormat,
                       VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, efbDepth.aspect))
          return false;
        shadowScene.fb = MakeFb(shadowScenePass, {shadowScene.attach ? shadowScene.attach : shadowScene.view},
                                shadowScene.width, shadowScene.height);
        if (!shadowScene.fb)
          return false;
      }
      depthView = shadowScene.attach ? shadowScene.attach : shadowScene.view;
    }
    if (!shadowMarkFb || shadowMarkFbDepth != depthView) {
      if (shadowMarkFb) {
        const VkDevice d = dev;
        const VkFramebuffer fb = shadowMarkFb;
        F().trash.push_back([d, fb]() { vkDestroyFramebuffer(d, fb, nullptr); });
      }
      shadowMarkFb = MakeFb(shadowMarkPass, {shadowMarks.view, depthView}, efbColor.width, efbColor.height);
      shadowMarkFbDepth = depthView;
    }
    return shadowMarkFb && FilterImage(shadowMask, s.maskW, s.maskH);
  }

  void ShadowPass(const ShadowParams &s) override {
    FlushClear();
    if (shadowFailed)
      return;
    static const bool timed = std::getenv("RE4_GX_SHADOW_TIME") && *std::getenv("RE4_GX_SHADOW_TIME") == '1';
    const auto from = std::chrono::steady_clock::now();
    if ((!shadowApplyFx.pipeline && !MakeShadow()) || !ShadowImages(s)) {
      shadowFailed = true;  // off for good on this driver (the menu's choice stays)
      GXLOG("real-time shadows (Vulkan): could not be set up; left out from now on");
      return;
    }
    ResolveDepth();  // MSAA: the depth into efbDepth
    Begin();
    EndPass();
    VkCommandBuffer cb = F().draw;
    // the casters' corners in the frame's vertex stream: the figures', then the objects' (when tile 1 casts)
    Frame &fr = F();
    std::size_t blk = 0;
    VkDeviceSize at = 0;
    const std::size_t figTris = s.figTriangles, objTris = s.objTriangles;
    const std::size_t figBytes = figTris * 9 * sizeof(float), bytes = figBytes + objTris * 9 * sizeof(float);
    // (1.2.2) the alpha-cut parts' corners after them (five floats each)
    const bool cuts = shadowCutFx.pipeline && shadowCutMarkFx.pipeline && shadowCutSampler && s.cutCorners &&
                      !shadowCuts.empty();
    const std::size_t cutBytes = cuts ? s.cutCorners * 5 * sizeof(float) : 0;
    int cutsDrawn = 0;  // (the log: those whose texture the GPU reads now)
    if (!Alloc(fr.vertex, bytes + cutBytes, 64, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
               &blk, &at))
      return;
    if (figTris)
      std::memcpy(fr.vertex[blk].map + at, shadowTris.data(), figBytes);
    if (objTris)
      std::memcpy(fr.vertex[blk].map + at + figBytes, objectTris.data(), bytes - figBytes);
    if (cuts)
      std::memcpy(fr.vertex[blk].map + at + bytes, shadowCutTris.data(), cutBytes);
    const VkBuffer vb = fr.vertex[blk].buffer;
    const std::uint32_t figCorners = static_cast<std::uint32_t>(figTris * 3);
    const std::uint32_t objCorners = static_cast<std::uint32_t>(objTris * 3);
    const float glz[4] = {0.0f, 0.0f, 0.0f, 0.0f};  // Vulkan's depth 0..1 (kShadowDepthVs)
    // the marks' depth as the GX pipelines compute the EFB's (1.1.0): with VK_EXT_depth_clip_control GL's clip range
    // (2 z - w, then the viewport's (z / w + 1) / 2), as OpenGL ES does. Before, the marks went the shorter way (z / w
    // at once): the same value on paper, but a GPU may round the two ways apart by more than the marks' bias of 4 steps
    // of the 24-bit depth; then a figure's pixels lost their mark and took its own shadow (stripes on the body; a
    // user's Adreno 825, 20.11.2026; never on the PC's lavapipe, which rounds both alike)
    const float markGlz[4] = {vk.depthClipControl ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f};
    // 1. the depth atlas: each casting tile's casters from its light (one pass, a viewport per tile; the pass covers
    // and clears only the casting tiles' rectangle: one light without objects a quarter of it)
    {
      Image &map = shadowAtlas;
      const std::uint32_t half = map.width / 2;
      std::uint32_t ax0 = map.width, ay0 = map.height, ax1 = 0, ay1 = 0;
      for (int t = 0; t < kShadowTiles; t++)
        if (s.tile[t].casts) {
          ax0 = std::min<std::uint32_t>(ax0, (t & 1) * half);
          ay0 = std::min<std::uint32_t>(ay0, (t >> 1) * half);
          ax1 = std::max<std::uint32_t>(ax1, (t & 1) * half + half);
          ay1 = std::max<std::uint32_t>(ay1, (t >> 1) * half + half);
        }
      if (ax1 <= ax0 || ay1 <= ay0) {
        ax0 = ay0 = 0;
        ax1 = map.width;
        ay1 = map.height;
      }
      {
        // (1.2.6) on the driver's render-area granularity
        int gx0 = static_cast<int>(ax0), gy0 = static_cast<int>(ay0), gx1 = static_cast<int>(ax1),
            gy1 = static_cast<int>(ay1);
        Granular(gx0, gy0, gx1, gy1, shadowGranularity, static_cast<int>(map.width), static_cast<int>(map.height));
        ax0 = static_cast<std::uint32_t>(gx0);
        ay0 = static_cast<std::uint32_t>(gy0);
        ax1 = static_cast<std::uint32_t>(gx1);
        ay1 = static_cast<std::uint32_t>(gy1);
      }
      auto rbi = Make<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
      rbi.renderPass = shadowMapPass;
      rbi.framebuffer = map.fb;
      rbi.renderArea = {{static_cast<std::int32_t>(ax0), static_cast<std::int32_t>(ay0)}, {ax1 - ax0, ay1 - ay0}};
      VkClearValue clear{};
      clear.depthStencil = {1.0f, 0};
      rbi.clearValueCount = 1;
      rbi.pClearValues = &clear;
      vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
      pass = kOtherPass;
      const std::uint32_t tile = map.width / 2;
      for (int t = 0; t < kShadowTiles; t++) {
        const ShadowMapParams &m = s.tile[t];
        if (!m.casts)
          continue;
        const VkViewport vp{float((t & 1) * tile), float((t >> 1) * tile), float(tile), float(tile), 0.0f, 1.0f};
        const VkRect2D sc{{static_cast<std::int32_t>((t & 1) * tile), static_cast<std::int32_t>((t >> 1) * tile)},
                          {tile, tile}};
        vkCmdSetViewport(cb, 0, 1, &vp);
        vkCmdSetScissor(cb, 0, 1, &sc);
        std::vector<std::uint8_t> pc(shadowDepthFx.constants.bytes, 0);
        Put(pc, shadowDepthFx, "lx", m.row[0]);
        Put(pc, shadowDepthFx, "ly", m.row[1]);
        Put(pc, shadowDepthFx, "lz", m.row[2]);
        Put(pc, shadowDepthFx, "lw", m.row[3]);
        Put(pc, shadowDepthFx, "glz", glz);
        BindFixed(shadowDepthFx, nullptr, nullptr, 0, pc);
        const VkDeviceSize offset = at + (m.objects ? figBytes : 0);
        vkCmdBindVertexBuffers(cb, 0, 1, &vb, &offset);
        if (m.objects ? objCorners : figCorners)
          vkCmdDraw(cb, m.objects ? objCorners : figCorners, 1, 0, 0);
        // (1.2.2) the figures' alpha-cut parts into their tiles
        if (cuts && !m.objects) {
          std::vector<std::uint8_t> cpc(shadowCutFx.constants.bytes, 0);
          Put(cpc, shadowCutFx, "lx", m.row[0]);
          Put(cpc, shadowCutFx, "ly", m.row[1]);
          Put(cpc, shadowCutFx, "lz", m.row[2]);
          Put(cpc, shadowCutFx, "lw", m.row[3]);
          Put(cpc, shadowCutFx, "glz", glz);
          cutsDrawn += ShadowCuts(shadowCutFx, cpc, vb, at + bytes, false);
        }
      }
      EndPass();
      map.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;  // the pass's final layout
    }
    // 1b. without MSAA: the EFB's depth into the shadows' own copy (shadowScene: why there)
    if (samples <= 1) {
      Transition(cb, efbDepth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
      Transition(cb, shadowScene, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
      auto rbi = Make<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
      rbi.renderPass = shadowScenePass;
      rbi.framebuffer = shadowScene.fb;
      rbi.renderArea = {{0, 0}, {shadowScene.width, shadowScene.height}};
      vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
      pass = kOtherPass;
      const VkViewport vp{0.0f, 0.0f, float(shadowScene.width), float(shadowScene.height), 0.0f, 1.0f};
      const VkRect2D sc{{0, 0}, {shadowScene.width, shadowScene.height}};
      vkCmdSetViewport(cb, 0, 1, &vp);
      vkCmdSetScissor(cb, 0, 1, &sc);
      const VkImageView view = efbDepth.view;
      BindFixed(shadowSceneFx, &view, &nearestClamp, 1, {});
      vkCmdDraw(cb, 4, 1, 0, 0);
      EndPass();
      scissorValid = false;
    }
    // 2. the casters' marks: where a figure (red) or an object (green) is the visible surface (the EFB's depth, or
    // its copy)
    {
      if (samples > 1)
        Transition(cb, efbDepth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
      auto rbi = Make<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
      rbi.renderPass = shadowMarkPass;
      rbi.framebuffer = shadowMarkFb;
      rbi.renderArea = {{0, 0}, {shadowMarks.width, shadowMarks.height}};
      VkClearValue clear[2]{};
      clear[0].color = {{0.0f, 0.0f, 0.0f, 0.0f}};
      clear[1].depthStencil = {1.0f, 0};
      rbi.clearValueCount = 2;
      rbi.pClearValues = clear;
      vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
      pass = kOtherPass;
      const VkViewport vp{0.0f, 0.0f, float(shadowMarks.width), float(shadowMarks.height), 0.0f, 1.0f};
      const VkRect2D sc{{s.region[0], s.region[1]},
                        {static_cast<std::uint32_t>(s.region[2]), static_cast<std::uint32_t>(s.region[3])}};
      vkCmdSetViewport(cb, 0, 1, &vp);
      vkCmdSetScissor(cb, 0, 1, &sc);
      for (int i = 0; i < 2; i++) {
        const std::uint32_t corners = i ? objCorners : figCorners;
        if (!corners)
          continue;
        const float mark[4] = {i ? 0.0f : 1.0f, i ? 1.0f : 0.0f, 0.0f, 1.0f};
        std::vector<std::uint8_t> pc(shadowMarkFx.constants.bytes, 0);
        Put(pc, shadowMarkFx, "vp0", s.vp0);
        Put(pc, shadowMarkFx, "vp1", s.markVp1);
        Put(pc, shadowMarkFx, "pr0", s.pr0);
        Put(pc, shadowMarkFx, "pr1", s.pr1);
        Put(pc, shadowMarkFx, "glz", markGlz);
        Put(pc, shadowMarkFx, "mark", mark);
        BindFixed(shadowMarkFx, nullptr, nullptr, 0, pc);
        const VkDeviceSize offset = at + (i ? figBytes : 0);
        vkCmdBindVertexBuffers(cb, 0, 1, &vb, &offset);
        vkCmdDraw(cb, corners, 1, 0, 0);
      }
      // (1.2.2) the alpha-cut parts the EFB has already (drawn before the mark) as the figure's, where kept
      if (cuts) {
        const float red[4] = {1.0f, 0.0f, 0.0f, 1.0f};
        std::vector<std::uint8_t> cpc(shadowCutMarkFx.constants.bytes, 0);
        Put(cpc, shadowCutMarkFx, "vp0", s.vp0);
        Put(cpc, shadowCutMarkFx, "vp1", s.markVp1);
        Put(cpc, shadowCutMarkFx, "pr0", s.pr0);
        Put(cpc, shadowCutMarkFx, "pr1", s.pr1);
        Put(cpc, shadowCutMarkFx, "glz", markGlz);
        Put(cpc, shadowCutMarkFx, "mark", red);
        ShadowCuts(shadowCutMarkFx, cpc, vb, at + bytes, true);
      }
      EndPass();
      shadowMarks.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    boundVb = VK_NULL_HANDLE;
    scissorValid = false;
    // 3. the mask from the EFB's depth, the atlas (compared, and read as it is) and the marks
    {
      Transition(cb, efbDepth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
      BeginTargetPass(copyPass, shadowMask);
      shadowMask.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      const VkViewport vp{0.0f, 0.0f, float(s.maskW), float(s.maskH), 0.0f, 1.0f};
      const VkRect2D sc{{0, 0}, {static_cast<std::uint32_t>(s.maskW), static_cast<std::uint32_t>(s.maskH)}};
      vkCmdSetViewport(cb, 0, 1, &vp);
      vkCmdSetScissor(cb, 0, 1, &sc);
      std::vector<std::uint8_t> pc(shadowMaskFx.constants.bytes, 0);
      const float region[4] = {float(s.region[0]), float(s.region[1]), float(s.region[2]), float(s.region[3])};
      Put(pc, shadowMaskFx, "region", region);
      Put(pc, shadowMaskFx, "grid", s.grid);
      Put(pc, shadowMaskFx, "vp0", s.vp0);
      Put(pc, shadowMaskFx, "vp1", s.vp1);
      Put(pc, shadowMaskFx, "pr0", s.pr0);
      Put(pc, shadowMaskFx, "pr1", s.pr1);
      Put(pc, shadowMaskFx, "look", s.look);
      for (int t = 0; t < kShadowTiles; t++) {
        const std::string n = std::to_string(t);
        Put(pc, shadowMaskFx, ("lx" + n).c_str(), s.tile[t].row[0]);
        Put(pc, shadowMaskFx, ("ly" + n).c_str(), s.tile[t].row[1]);
        Put(pc, shadowMaskFx, ("lz" + n).c_str(), s.tile[t].row[2]);
        Put(pc, shadowMaskFx, ("b" + n).c_str(), s.tile[t].bias);
        Put(pc, shadowMaskFx, ("t" + n).c_str(), s.tileInfo[t]);
        Put(pc, shadowMaskFx, ("lw" + n).c_str(), s.tile[t].row[3]);
        Put(pc, shadowMaskFx, ("tp" + n).c_str(), s.tile[t].tp);
      }
      for (int i = 0; i < kShadowLights; i++) {
        const std::string n = std::to_string(i);
        Put(pc, shadowMaskFx, ("lp" + n).c_str(), s.light[i].lp);
        Put(pc, shadowMaskFx, ("la" + n).c_str(), s.light[i].la);
        Put(pc, shadowMaskFx, ("lb" + n).c_str(), s.light[i].lb);
        Put(pc, shadowMaskFx, ("lc" + n).c_str(), s.light[i].lc);
      }
      Put(pc, shadowMaskFx, "amb", s.amb);
      BindFixedNamed(shadowMaskFx,
                     {{"src", efbDepth.view, nearestClamp},
                      {"shd", shadowAtlas.view, shadowCompare},
                      {"fig", shadowMarks.view, nearestClamp},
                      {"raw", shadowAtlas.view, nearestClamp}},
                     pc);
      vkCmdDraw(cb, 4, 1, 0, 0);
      EndPass();
    }
    // 4. the mask times the EFB's colour over the scene's part (the EFB pass goes on, as after the bloom)
    {
      BeginEfbPass();
      const VkRect2D sc{{s.region[0], s.region[1]},
                        {static_cast<std::uint32_t>(s.region[2]), static_cast<std::uint32_t>(s.region[3])}};
      vkCmdSetScissor(cb, 0, 1, &sc);
      scissorValid = false;
      std::vector<std::uint8_t> pa(shadowApplyFx.constants.bytes, 0);
      const float region[4] = {float(s.region[0]), float(s.region[1]), float(s.region[2]), float(s.region[3])};
      Put(pa, shadowApplyFx, "region", region);
      BindFixedNamed(shadowApplyFx, {{"mask", shadowMask.view, linearClamp}}, pa);
      vkCmdDraw(cb, 4, 1, 0, 0);
    }
    stats.shadowPasses++;
    if (timed)
      GXLOG("real-time shadows (Vulkan): %.2f ms recorded (CPU), %zu + %zu triangles (figures + objects), %zu cut "
            "parts (%zu corners%s, %d drawn), %d light(s), atlas %d, mask %d x %d",
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count(), figTris,
            objTris, shadowCuts.size(), s.cutCorners, cuts ? "" : ", not drawn", cutsDrawn, s.lights, s.atlas, s.maskW,
            s.maskH);
  }

  void ShadowRelease() {
    for (Fixed *f : {&shadowDepthFx, &shadowMarkFx, &shadowMaskFx, &shadowApplyFx, &shadowCutFx, &shadowCutMarkFx})
      FreeFixed(*f);
    if (shadowCutSampler)
      vkDestroySampler(dev, shadowCutSampler, nullptr);
    shadowCutSampler = VK_NULL_HANDLE;
    FreeFixed(shadowSceneFx);
    for (Image *img : {&shadowAtlas, &shadowMarks, &shadowMask, &shadowScene})
      Destroy(*img);
    if (shadowMarkFb)
      vkDestroyFramebuffer(dev, shadowMarkFb, nullptr);
    shadowMarkFb = VK_NULL_HANDLE;
    shadowMarkFbDepth = VK_NULL_HANDLE;
    for (VkRenderPass *p : {&shadowMapPass, &shadowMarkPass, &shadowScenePass})
      if (*p)
        vkDestroyRenderPass(dev, *p, nullptr);
    shadowMapPass = shadowMarkPass = shadowScenePass = VK_NULL_HANDLE;
    if (shadowCompare)
      vkDestroySampler(dev, shadowCompare, nullptr);
    shadowCompare = VK_NULL_HANDLE;
  }

  // ---- the gameplay autofocus (E5, as GlRenderer::Autofocus; the comment there says what it does) ----
  bool MakeAutofocus() {
    std::string error;
    const VkColorComponentFlags rgb = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    const VkColorComponentFlags all = rgb | VK_COLOR_COMPONENT_A_BIT;
    const std::string head = std::string(fixed::kDofHead) + fixed::kDofDistance;
    // the mix reads the depth image: without MSAA not in the EFB pass, whose attachment it is
    if (samples <= 1 && !efbColorPass)
      efbColorPass = MakePass(VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_UNDEFINED, VK_ATTACHMENT_LOAD_OP_LOAD,
                              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    const VkRenderPass mixPass = samples > 1 ? efbPass : efbColorPass;
    if (!MakeFixed(focusFx, fixed::kDofQuadVs, head + fixed::kDofFocusFs, copyPass, all, false, &error) ||
        !MakeFixed(blurFx, fixed::kDofQuadVs, head + fixed::kDofBlurFs, copyPass, all, false, &error) ||
        !MakeFixed(halfFx, fixed::kDofQuadVs, head + fixed::kDofHalfFs, copyPass, all, false, &error) ||
        !MakeFixed(mixFx, fixed::kDofQuadVs, head + fixed::kDofMixFs, mixPass, rgb, false, &error, false, nullptr, 2) ||
        !MakeFixed(dofBackFx, fixed::kQuadVs, fixed::kCopyFs, efbPass, rgb, false, &error)) {
      GXLOG("autofocus shader (Vulkan): %s", error.c_str());
      return false;
    }
    Begin();
    EndPass();
    VkCommandBuffer cb = F().draw;
    const VkClearColorValue zero{{0.0f, 0.0f, 0.0f, 0.0f}};
    const VkImageSubresourceRange whole{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    for (Image &f : focusImg) {
      if (!MakeImage(f, 3, 1, 1, VK_FORMAT_R8G8B8A8_UNORM,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                     VK_IMAGE_ASPECT_COLOR_BIT))
        return false;
      Transition(cb, f, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
      vkCmdClearColorImage(cb, f.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &whole);
      Transition(cb, f, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    return true;
  }
  // a pass of the autofocus into `target` (a region of it: the viewport x, y, w, h)
  void DofPass(const Fixed &f, Image &target, int x, int y, int w, int h, std::initializer_list<NamedTexture> textures,
               const std::vector<std::uint8_t> &pc) {
    VkCommandBuffer cb = F().draw;
    BeginTargetPass(copyPass, target);
    target.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    const VkViewport vp{float(x), float(y), float(w), float(h), 0.0f, 1.0f};
    const VkRect2D sc{{x, y}, {static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h)}};
    vkCmdSetViewport(cb, 0, 1, &vp);
    vkCmdSetScissor(cb, 0, 1, &sc);
    BindFixedNamed(f, textures, pc);
    vkCmdDraw(cb, 4, 1, 0, 0);
    EndPass();
  }
  // the region, the size and the depth mapping into a pass's constants
  static void DofConstants(std::vector<std::uint8_t> &pc, const Fixed &f, const float region[4], const float size[2],
                           const float zmap[4]) {
    pc.assign(f.constants.bytes, 0);
    Put(pc, f, "region", *reinterpret_cast<const float(*)[4]>(region));
    Put(pc, f, "size", *reinterpret_cast<const float(*)[2]>(size));
    Put(pc, f, "zmap", *reinterpret_cast<const float(*)[4]>(zmap));
  }
  void Autofocus(std::uint32_t player) override {
    FlushClear();
    if (autofocusFailed || !havePerspective)
      return;
    const int fw = Lo(kEfbWidth), fh = Lo(kEfbHeight);
    if (!dofBackFx.pipeline && !MakeAutofocus()) {
      autofocusFailed = true;
      GXLOG("gameplay autofocus could not be set up; left out");
      return;
    }
    // the picture: the XF viewport, in EFB pixels
    const float halfW = AsFloat(xfReg[0x1A]), halfH = -AsFloat(xfReg[0x1B]);
    const float cx = AsFloat(xfReg[0x1D]) - 342.0f, cy = AsFloat(xfReg[0x1E]) - 342.0f;
    int x0 = static_cast<int>(std::lround(cx - halfW)), y0 = static_cast<int>(std::lround(cy - halfH));
    int x1 = static_cast<int>(std::lround(cx + halfW)), y1 = static_cast<int>(std::lround(cy + halfH));
    x0 = std::max(0, x0);
    y0 = std::max(0, y0);
    x1 = std::min(kEfbWidth, x1);
    y1 = std::min(kEfbHeight, y1);
    if (!(halfW > 0.0f && halfH > 0.0f) || x1 - x0 < 16 || y1 - y0 < 16) {
      x0 = y0 = 0;
      x1 = kEfbWidth;
      y1 = kEfbHeight;
    }
    const float rx = static_cast<float>(Lo(x0)), ry = static_cast<float>(Lo(y0));
    const float rw = static_cast<float>(Lo(x1) - Lo(x0)), rh = static_cast<float>(Lo(y1) - Lo(y0));
    float zRange = AsFloat(xfReg[0x1C]);
    if (!(std::fabs(zRange) > 1.0f))
      zRange = 16777215.0f;
    const float zFar = AsFloat(xfReg[0x1F]);
    const float region[4] = {rx, ry, rw, rh}, size[2] = {static_cast<float>(fw), static_cast<float>(fh)};
    const float zmap[4] = {perspA, perspB, zRange, zFar};
    // the picture's depth and colour (MSAA: resolved)
    ResolveDepth();
    Begin();
    EndPass();
    VkCommandBuffer cb = F().draw;
    Transition(cb, efbDepth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    Transition(cb, efbColor, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    // the focus (as GL: it follows the measurements from the chunk before, else it starts anew)
    bool restart = focusChunk + 1 != stats.chunks + (interpPass ? 1u : 0u);
    if (!interpPass)
      focusChunk = stats.chunks;
    const float fixedFocus = StaticFocus(restart);  // "Static": a fixed distance instead of the measurement
    const int next = focusCur ^ 1;
    std::vector<std::uint8_t> pc;
    DofConstants(pc, focusFx, region, size, zmap);
    const float playerDepth = static_cast<float>(player), again = restart ? 1.0f : 0.0f;
    Put(pc, focusFx, "player", playerDepth);
    Put(pc, focusFx, "restart", again);
    Put(pc, focusFx, "fixedFocus", fixedFocus);
    DofPass(focusFx, focusImg[next], 0, 0, 3, 1,
            {{"depths", efbDepth.view, nearestClamp}, {"history", focusImg[focusCur].view, nearestClamp}}, pc);
    focusCur = next;
    const float radius = dofStrong ? std::min(6.0f, std::max(1.5f, rh / 480.0f * 2.5f))
                                   : std::min(4.0f, std::max(1.0f, rh / 480.0f * 1.5f));
    const float strength = dofStrong ? 0.8f : 0.6f;
    const VkViewport efbVp{0.0f, 0.0f, float(efbColor.width), float(efbColor.height), 0.0f, 1.0f};
    const VkViewport regionVp{rx, ry, rw, rh, 0.0f, 1.0f};
    const VkRect2D regionSc{{Lo(x0), Lo(y0)}, {static_cast<std::uint32_t>(rw), static_cast<std::uint32_t>(rh)}};
    if (options.halfDof) {
      // the blur at half the resolution, then mixed in at the full one by each pixel's own distance
      if (!DofImage(halfImg, fw / 2, fh / 2))
        return;
      const int hx0 = Lo(x0) / 2, hy0 = Lo(y0) / 2;
      const int hx1 = (Lo(x1) + 1) / 2, hy1 = (Lo(y1) + 1) / 2;
      DofConstants(pc, halfFx, region, size, zmap);
      Put(pc, halfFx, "radius", radius);
      DofPass(halfFx, halfImg, hx0, hy0, hx1 - hx0, hy1 - hy0,
              {{"frame", efbColor.view, linearClamp},
               {"depths", efbDepth.view, nearestClamp},
               {"focus", focusImg[focusCur].view, nearestClamp}},
              pc);
      if (samples > 1) {
        BeginEfbPass();  // (the multisampled EFB: the resolved depth is another image)
      } else {
        Transition(cb, efbColor, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        if (!efbColorFb)
          efbColorFb = MakeFb(efbColorPass, {efbColor.view}, efbColor.width, efbColor.height);
        auto rbi = Make<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
        rbi.renderPass = efbColorPass;
        rbi.framebuffer = efbColorFb;
        rbi.renderArea = {{0, 0}, {efbColor.width, efbColor.height}};
        vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
        pass = kOtherPass;
      }
      vkCmdSetViewport(cb, 0, 1, &regionVp);
      vkCmdSetScissor(cb, 0, 1, &regionSc);
      DofConstants(pc, mixFx, region, size, zmap);
      Put(pc, mixFx, "strength", strength);
      BindFixedNamed(mixFx,
                     {{"blurred", halfImg.view, linearClamp},
                      {"depths", efbDepth.view, nearestClamp},
                      {"focus", focusImg[focusCur].view, nearestClamp}},
                     pc);
      vkCmdDraw(cb, 4, 1, 0, 0);
      if (samples > 1)
        vkCmdSetViewport(cb, 0, 1, &efbVp);  // (the EFB pass goes on with the full viewport)
      else
        EndPass();
      scissorValid = false;
      stats.autofocus++;
      return;
    }
    // the blurred picture at the full resolution, then back into the EFB: colour only, alpha and depth stay
    if (!DofImage(blurImg, fw, fh))
      return;
    DofConstants(pc, blurFx, region, size, zmap);
    Put(pc, blurFx, "radius", radius);
    Put(pc, blurFx, "strength", strength);
    DofPass(blurFx, blurImg, Lo(x0), Lo(y0), static_cast<int>(rw), static_cast<int>(rh),
            {{"frame", efbColor.view, linearClamp},
             {"depths", efbDepth.view, nearestClamp},
             {"focus", focusImg[focusCur].view, nearestClamp}},
            pc);
    BeginEfbPass();
    vkCmdSetViewport(cb, 0, 1, &regionVp);
    vkCmdSetScissor(cb, 0, 1, &regionSc);
    pc.assign(dofBackFx.constants.bytes, 0);
    const std::int32_t mode = 0, half = 0;
    const float gain = 1.0f, limit[2] = {-1e9f, 1e9f}, taps[3] = {0.0f, -1.0f, 0.0f}, step = 0.0f;
    Put(pc, dofBackFx, "mode", mode);
    Put(pc, dofBackFx, "rect", region);
    Put(pc, dofBackFx, "size", size);
    Put(pc, dofBackFx, "halfScale", half);
    Put(pc, dofBackFx, "gain", gain);
    Put(pc, dofBackFx, "limitY", limit);
    Put(pc, dofBackFx, "taps", taps);  // no TV filter
    Put(pc, dofBackFx, "lineStep", step);
    const VkImageView view = blurImg.view;
    BindFixed(dofBackFx, &view, &nearestClamp, 1, pc);
    vkCmdDraw(cb, 4, 1, 0, 0);
    vkCmdSetViewport(cb, 0, 1, &efbVp);
    scissorValid = false;
    stats.autofocus++;
  }
  bool DofImage(Image &img, int w, int h) {
    if (img.image && img.width == static_cast<unsigned>(w) && img.height == static_cast<unsigned>(h))
      return true;
    if (img.image)
      Trash(img);
    return MakeImage(img, static_cast<unsigned>(std::max(1, w)), static_cast<unsigned>(std::max(1, h)), 1,
                     VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                     VK_IMAGE_ASPECT_COLOR_BIT);
  }
  void ClearAfterCopyPlain(std::uint32_t control, int x, int y, int w, int h) override {
    ClearAfterCopy(control, x, y, w, h);
  }
  void GpuFinish() override { Submit(true, false); }
  // a copy read through a palette (GxCore::PalettedCopy): the palette as a small texture, the copy through it into a
  // new image of the copy's size in GameCube pixels (as GL)
  unsigned DrawPaletted(const Copy &copy, const Re4GxTexture &t, const std::uint8_t *rgba, unsigned pw,
                        unsigned ph) override {
    Image *src = ImageOf(copy.id);
    if (!src || !src->view)
      return whiteTex;
    const unsigned pal = BeginTexture(pw, ph, 1);
    TextureLevel(pal, 0, pw, ph, rgba);
    EndTexture(pal, 1);
    const unsigned out = NewTarget(copy.width, copy.height);
    Image *dst = ImageOf(out), *p = ImageOf(pal);
    if (!dst || !p) {
      DeleteTexture(pal);
      return out ? out : whiteTex;
    }
    VkCommandBuffer cb = F().draw;
    BeginTargetPass(copyPass, *dst);
    dst->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    const VkViewport vp{0.0f, 0.0f, float(copy.width), float(copy.height), 0.0f, 1.0f};
    const VkRect2D sc{{0, 0}, {copy.width, copy.height}};
    vkCmdSetViewport(cb, 0, 1, &vp);
    vkCmdSetScissor(cb, 0, 1, &sc);
    std::vector<std::uint8_t> pc(palette.constants.bytes, 0);
    const float size[2] = {static_cast<float>(pw), static_cast<float>(ph)};
    const std::int32_t kind = static_cast<std::int32_t>(copy.kind), format = static_cast<std::int32_t>(t.format);
    Put(pc, palette, "palSize", size);
    Put(pc, palette, "kind", kind);
    Put(pc, palette, "format", format);
    const VkImageView views[2] = {src->view, p->view};
    const VkSampler samp[2] = {nearestClamp, nearestClamp};
    BindFixed(palette, views, samp, 2, pc);
    vkCmdDraw(cb, 4, 1, 0, 0);
    EndPass();
    DeleteTexture(pal);
    return out;
  }
  void Touched() override {}
  void DeleteTexture(unsigned id) override {
    if (Image *img = ImageOf(id)) {
      Begin();
      Trash(*img);
      images[id - 1].reset();
      freeIds.push_back(id);
    }
  }

  // ---- draws ----
  bool KeyProgram() override {
    keyProgram = ProgramFor(key);
    return keyProgram != nullptr;
  }
  bool KeyProgramReady() const override { return keyProgram != nullptr; }
  bool MergedProgramReady() override {
    Program *p = const_cast<Program *>(keyProgram);
    return p && MergedModule(*p);
  }
  const void *DrawProgram(bool merged) override {
    Begin();
    // room for all of this draw's uniform blocks in one block (set 0 holds one buffer)
    Frame &f = F();
    if (f.uniform.empty() || f.uniform.back().used + kDrawUniformsMost > f.uniform.back().size) {
      std::size_t b = 0;
      VkDeviceSize o = 0;
      if (Alloc(f.uniform, kDrawUniformsMost, 256, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, &b, &o, true))
        f.uniform.back().used = 0;
      streamMoved = true;
    }
    Program *p = const_cast<Program *>(keyProgram);
    if (!p)
      return nullptr;
    p->lastUse = stats.chunks;
    if (merged && !MergedModule(*p))
      return nullptr;
    return p;
  }
  void UseEfb() override { BeginEfbPass(); }
  void UseEfbArea(int x0, int y0, int x1, int y1) override { BeginEfbArea(x0, y0, x1, y1); }
  void ApplyDrawState(const DrawState &s) override { state = s; }
  void UploadUniform(int binding, const void *data, std::size_t, std::size_t, std::size_t blockBytes,
                     std::size_t copyBytes) override {
    if (binding < 0 || binding >= kUboCount)
      return;
    Begin();
    Frame &f = F();
    const VkDeviceSize align = std::max<VkDeviceSize>(16, vk.properties.limits.minUniformBufferOffsetAlignment);
    std::size_t b = 0;
    VkDeviceSize at = 0;
    const std::size_t before = f.uniform.size();
    if (!Alloc(f.uniform, kUboRange[binding], align, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, &b, &at, true))
      return;
    if (f.uniform.size() != before)
      streamMoved = true;  // a new buffer: the other blocks must follow into it (DrawProgram keeps room, so rarely)
    const std::size_t copyN = copyBytes ? std::min(copyBytes, blockBytes) : blockBytes;
    std::memcpy(f.uniform[b].map + at, data, std::min<std::size_t>(copyN, kUboRange[binding]));
    uboBlock = b;
    uboOffset[binding] = static_cast<std::uint32_t>(at);
    stats.uniformUploads++;
    stats.uniformBytes += static_cast<unsigned>(copyN);
  }
  bool PutBlendedVertices(const std::uint8_t *data, std::size_t bytes, std::uint32_t) override {
    Begin();
    Frame &f = F();
    std::size_t b = 0;
    VkDeviceSize at = 0;
    if (!Alloc(f.vertex, bytes, 64, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT, &b, &at))
      return false;
    std::memcpy(f.vertex[b].map + at, data, bytes);
    blendBuffer = f.vertex[b].buffer;
    blendAt = static_cast<std::int64_t>(at);
    return true;
  }
  void SubmitDraw(const Re4GxDraw &d, const void *program, const MergeCall *merge) override {
    const Program *p = static_cast<const Program *>(program);
    const ShaderKey &k = key;
    const unsigned primitive = d.primitive & 0xFF;
    if (pass != kEfbPass)
      BeginEfbPass();  // (the core's UseEfb / UseEfbArea began it: its area stays)
    VkCommandBuffer cb = F().draw;
    const VkPipeline pipeline = PipelineFor(p, merge != nullptr, primitive, d.layout, d.stride);
    if (!pipeline)
      return;
    if (pipeline != boundPipeline) {
      vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
      // a pipeline of another layout before (BindFixed, the overlay, a new pass or command buffer: each of them sets
      // boundPipeline to null): the sets and the constants again. From one GX pipeline to another they stay: every GX
      // pipeline has gxLayout (CreateGxPipeline), and bound sets and push constants stay valid across pipelines of one
      // layout (1.2.2, an idea from a user's profiling, issue 389: ~110 texture sets and constants a chunk again in
      // r10f until then)
      if (boundPipeline == VK_NULL_HANDLE) {
        boundUbo = boundTex = VK_NULL_HANDLE;
        constantsValid = false;
      }
      boundPipeline = pipeline;
      stats.programSwitches++;
    }
    if (efbViewportStale) {
      // the EFB pass's viewport again, now with a GX pipeline bound (efbViewportStale: why)
      const VkViewport vp{0.0f, 0.0f, float(efbColor.width), float(efbColor.height), 0.0f, 1.0f};
      vkCmdSetViewport(cb, 0, 1, &vp);
      efbViewportStale = false;
      static bool logged = false;
      if (!logged) {
        logged = true;
        GXLOG("Vulkan: the EFB pass's viewport set again for the GX draws after a fixed shader's draw in it (1.1.5)");
      }
    }
    // the scissor within the pass's area (Vulkan: nothing may be drawn outside it)
    const int ax0 = efbArea.offset.x, ay0 = efbArea.offset.y, ax1 = ax0 + static_cast<int>(efbArea.extent.width),
              ay1 = ay0 + static_cast<int>(efbArea.extent.height);
    const int cx0 = std::max(ax0, state.scissor[0]), cy0 = std::max(ay0, state.scissor[1]);
    const int cx1 = std::min(ax1, state.scissor[0] + std::max(0, state.scissor[2])),
              cy1 = std::min(ay1, state.scissor[1] + std::max(0, state.scissor[3]));
    const VkRect2D sc{{cx0, cy0},
                      {static_cast<std::uint32_t>(std::max(0, cx1 - cx0)),
                       static_cast<std::uint32_t>(std::max(0, cy1 - cy0))}};
    if (!scissorValid || std::memcmp(&sc, &boundScissor, sizeof(sc)) != 0) {
      vkCmdSetScissor(cb, 0, 1, &sc);
      boundScissor = sc;
      scissorValid = true;
    }
    if (vk.enabled.wideLines && (primitive == RE4_GX_LINES)) {
      const float lw = std::max(1.0f, std::min(state.lineWidth, LineMax()));
      if (lw != boundLineWidth) {
        vkCmdSetLineWidth(cb, lw);
        boundLineWidth = lw;
      }
    } else if (vk.enabled.wideLines && boundLineWidth != 1.0f) {
      vkCmdSetLineWidth(cb, 1.0f);
      boundLineWidth = 1.0f;
    }
    // the uniform blocks: set 0 of the block they lie in, their places as dynamic offsets
    Frame &f = F();
    if (uboBlock < f.uniform.size()) {
      const VkDescriptorSet ubo = f.uniform[uboBlock].uboSet;
      if (ubo != boundUbo || std::memcmp(boundOffsets, uboOffset, sizeof(uboOffset)) != 0) {
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gxLayout, kVkSetBlocks, 1, &ubo, kUboCount,
                                uboOffset);
        boundUbo = ubo;
        std::memcpy(boundOffsets, uboOffset, sizeof(uboOffset));
      }
    }
    // the textures: the maps the shader samples, white elsewhere
    VkImageView views[8];
    VkSampler samp[8];
    const Image *white = ImageOf(whiteTex);
    std::uint64_t h = 1469598103934665603ull;
    for (int m = 0; m < 8; m++) {
      const Image *img = nullptr;
      if (k.texMaps & (1u << m))
        img = ImageOf(bound[m].id ? bound[m].id : whiteTex);
      if (!img || !img->view)
        img = white;
      views[m] = img->view;
      if (k.texMaps & (1u << m)) {
        const std::uint32_t mode0 = bp[(m < 4 ? 0x80 : 0xA0) + (m & 3)], mode1 = bp[(m < 4 ? 0x84 : 0xA4) + (m & 3)];
        samp[m] = SamplerOf(mode0, mode1, bound[m].levels, (k.centroid & 2) != 0, bound[m].lodShift, bound[m].made);
      } else {
        samp[m] = nearestClamp;
      }
      h = Fnv(&views[m], sizeof(views[m]), h);
      h = Fnv(&samp[m], sizeof(samp[m]), h);
    }
    auto ts = f.texSets.find(h);
    VkDescriptorSet tex = VK_NULL_HANDLE;
    if (ts != f.texSets.end()) {
      tex = ts->second;
    } else {
      tex = TexSet(texLayout);
      if (!tex)
        return;
      WriteImages(tex, views, samp, 8);
      f.texSets[h] = tex;
    }
    if (tex != boundTex) {
      vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gxLayout, kVkSetTextures, 1, &tex, 0, nullptr);
      boundTex = tex;
      stats.textureBinds++;
    }
    // uMtx and uWiden
    VkDrawConstants c{};
    if (!merge)
      std::memcpy(c.mtx, d.matrices, sizeof(c.mtx));
    c.widen = WidenFor(k);
    if (!constantsValid || std::memcmp(&c, &boundConstants, sizeof(c)) != 0) {
      vkCmdPushConstants(cb, gxLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(c), &c);
      if (constantsValid)
        mergeMatrix = true;
      boundConstants = c;
      constantsValid = true;
    }
    // the vertices: the chunk's, or an in-between picture's blended ones; a base vertex as GL's
    const VkBuffer vbuf = blendAt >= 0 ? blendBuffer : vtxBuffer;
    const std::uint32_t at = blendAt >= 0 ? 0 : d.vertexOffset;
    VkDeviceSize voff = blendAt >= 0 ? static_cast<VkDeviceSize>(blendAt) : vtxBase + at;
    std::int32_t baseVertex = 0;
    if (d.stride && blendAt < 0) {
      voff = vtxBase + at % d.stride;
      baseVertex = static_cast<std::int32_t>(merge ? merge->base : at / d.stride);
    }
    blendAt = -1;
    if (vbuf != boundVb || voff != boundVbOffset) {
      vkCmdBindVertexBuffers(cb, 0, 1, &vbuf, &voff);
      boundVb = vbuf;
      boundVbOffset = voff;
      stats.attributeSetups++;
    }
    if (idxBuffer != boundIb || idxBase != boundIbOffset) {
      vkCmdBindIndexBuffer(cb, idxBuffer, idxBase, VK_INDEX_TYPE_UINT16);
      boundIb = idxBuffer;
      boundIbOffset = idxBase;
    }
    const std::uint32_t indexAt = merge ? merge->index : d.indexOffset;
    const std::uint32_t indexCount = merge ? merge->count : d.indexCount;
    Split(GxStats::kSplitBind);
    vkCmdDrawIndexed(cb, indexCount, 1, indexAt, baseVertex, 0);
    // a line wider than this GPU draws (GxCore::lineAxis): again, the EFB's viewport moved by whole pixels across it
    if (primitive == RE4_GX_LINES) {
      const float can = vk.enabled.wideLines ? std::max(1.0f, LineMax()) : 1.0f;
      const int copies = WideLineCopies(state.lineWidth, can);
      if (copies > 0) {
        const float w = float(efbColor.width), h = float(efbColor.height);
        for (int i = 1; i <= copies; i++) {
          const float move = WideLineMove(i, can);
          for (int axis = 0; axis < 2; axis++) {
            // axis 0: up and down (for lines across), 1: sideways
            if (lineAxis != 2 && lineAxis != axis)
              continue;
            const VkViewport vp{axis == 1 ? move : 0.0f, axis == 0 ? move : 0.0f, w, h, 0.0f, 1.0f};
            vkCmdSetViewport(cb, 0, 1, &vp);
            vkCmdDrawIndexed(cb, indexCount, 1, indexAt, baseVertex, 0);
          }
        }
        const VkViewport whole{0.0f, 0.0f, w, h, 0.0f, 1.0f};
        vkCmdSetViewport(cb, 0, 1, &whole);
        stats.wideLineCopies += static_cast<unsigned>(copies);
      }
    }
    Split(GxStats::kSplitDraw);
  }
  /** The widest line this device draws (RE4_GX_NO_WIDE_LINES: 1). */
  float LineMax() const { return NoWideLines() ? 1.0f : vk.properties.limits.lineWidthRange[1]; }
  void InterpBegin(const Re4GxChunk &) override { blendAt = -1; }
  void InterpEnd() override { blendAt = -1; }

  // ---- textures ----
  unsigned BeginTexture(unsigned w, unsigned h, unsigned levels) override {
    Begin();
    auto img = std::make_unique<Image>();
    if (!MakeImage(*img, w, h, std::max(1u, levels), VK_FORMAT_R8G8B8A8_UNORM,
                   VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT)) {
      Destroy(*img);
      return 0;
    }
    // (its view again at the end, with the levels that came)
    vkDestroyImageView(dev, img->view, nullptr);
    img->view = VK_NULL_HANDLE;
    Transition(F().upload, *img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    F().uploads = true;
    return NewId(std::move(img));
  }
  void TextureLevel(unsigned id, unsigned level, unsigned w, unsigned h, const std::uint8_t *rgba) override {
    Image *img = ImageOf(id);
    if (!img || level >= img->levels)
      return;
    Frame &f = F();
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(w) * h * 4;
    std::size_t b = 0;
    VkDeviceSize at = 0;
    if (!Alloc(f.staging, bytes, 16, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &b, &at))
      return;
    std::memcpy(f.staging[b].map + at, rgba, bytes);
    VkBufferImageCopy region{};
    region.bufferOffset = at;
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
    region.imageExtent = {w, h, 1};
    vkCmdCopyBufferToImage(f.upload, f.staging[b].buffer, img->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
  }
  // an HD replacement (GxCore::UploadHd): its ETC2 / EAC levels as they are; 0 without the device's ETC2 (the
  // game's texture stays)
  unsigned BeginCompressed(unsigned encoding, unsigned w, unsigned h, unsigned levels) override {
    static const VkFormat formats[4] = {VK_FORMAT_UNDEFINED, VK_FORMAT_ETC2_R8G8B8_UNORM_BLOCK,
                                        VK_FORMAT_ETC2_R8G8B8A1_UNORM_BLOCK, VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK};
    if (!vk.enabled.textureCompressionETC2 || encoding < 1 || encoding > 3)
      return 0;
    Begin();
    auto img = std::make_unique<Image>();
    if (!MakeImage(*img, w, h, std::max(1u, levels), formats[encoding],
                   VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT)) {
      Destroy(*img);
      return 0;
    }
    vkDestroyImageView(dev, img->view, nullptr);
    img->view = VK_NULL_HANDLE;
    Transition(F().upload, *img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    F().uploads = true;
    return NewId(std::move(img));
  }
  void CompressedLevel(unsigned id, unsigned level, unsigned w, unsigned h, const std::uint8_t *data,
                       std::size_t bytes) override {
    Image *img = ImageOf(id);
    if (!img || level >= img->levels)
      return;
    Frame &f = F();
    std::size_t b = 0;
    VkDeviceSize at = 0;
    if (!Alloc(f.staging, bytes, 16, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &b, &at))
      return;
    std::memcpy(f.staging[b].map + at, data, bytes);
    VkBufferImageCopy region{};
    region.bufferOffset = at;
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
    region.imageExtent = {w, h, 1};
    vkCmdCopyBufferToImage(f.upload, f.staging[b].buffer, img->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
  }
  void EndTexture(unsigned id, unsigned levels) override {
    Image *img = ImageOf(id);
    if (!img)
      return;
    Transition(F().upload, *img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    img->view = MakeView(*img, VK_IMAGE_ASPECT_COLOR_BIT, std::max(1u, std::min(levels, img->levels)));
  }
  void ClearRect(const GxClearRect &r) override {
    if (!(r.color || r.alpha || r.depth))
      return;
    BeginEfbArea(r.rect[0], r.rect[1], r.rect[0] + r.rect[2], r.rect[1] + r.rect[3]);
    VkCommandBuffer cb = F().draw;
    VkRect2D rect{{std::max(0, r.rect[0]), std::max(0, r.rect[1])}, {0, 0}};
    const int x1 = std::min<int>(static_cast<int>(efbColor.width), r.rect[0] + r.rect[2]),
              y1 = std::min<int>(static_cast<int>(efbColor.height), r.rect[1] + r.rect[3]);
    if (x1 <= rect.offset.x || y1 <= rect.offset.y)
      return;
    rect.extent = {static_cast<std::uint32_t>(x1 - rect.offset.x), static_cast<std::uint32_t>(y1 - rect.offset.y)};
    if (r.color == r.alpha) {
      VkClearAttachment a[2]{};
      std::uint32_t n = 0;
      if (r.color) {
        a[n].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        a[n].colorAttachment = 0;
        a[n].clearValue.color = {{r.rgba[0], r.rgba[1], r.rgba[2], r.rgba[3]}};
        n++;
      }
      if (r.depth) {
        a[n].aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        a[n].clearValue.depthStencil = {r.z, 0};
        n++;
      }
      const VkClearRect cr{rect, 0, 1};
      vkCmdClearAttachments(cb, n, a, 1, &cr);
      return;
    }
    // colour without alpha or alpha without colour: a quad with that mask (vkCmdClearAttachments ignores it)
    const int which = (r.color ? 1 : 0) | (r.alpha ? 2 : 0) | (r.depth ? 4 : 0);
    Fixed &f = clearFixed[which];
    if (!f.pipeline) {
      std::string error;
      const VkColorComponentFlags mask =
          (r.color ? VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT : 0) |
          (r.alpha ? VK_COLOR_COMPONENT_A_BIT : 0);
      if (!MakeFixed(f, kClearVs, kClearFs, efbPass, mask, r.depth, &error, true)) {
        GXLOG("Vulkan: %s", error.c_str());
        return;
      }
    }
    std::vector<std::uint8_t> pc(32, 0);
    std::memcpy(pc.data(), r.rgba, 16);
    std::memcpy(pc.data() + 16, &r.z, 4);
    BindFixed(f, nullptr, nullptr, 0, pc);
    vkCmdSetScissor(cb, 0, 1, &rect);
    scissorValid = false;
    vkCmdDraw(cb, 4, 1, 0, 0);
  }

  // ---- EFB copies ----
  unsigned DisplayTarget(int w, int h) override {
    Image *img = ImageOf(xfbId);
    if (!img || xfbWidth != static_cast<unsigned>(w) || xfbHeight != static_cast<unsigned>(h)) {
      if (xfbId)
        DeleteTexture(xfbId);
      xfbId = NewTarget(static_cast<unsigned>(Hi(w)), static_cast<unsigned>(Hi(h)));
      xfbWidth = static_cast<unsigned>(w);
      xfbHeight = static_cast<unsigned>(h);
    }
    return xfbId;
  }
  unsigned NewTarget(unsigned w, unsigned h) {
    auto img = std::make_unique<Image>();
    if (!MakeImage(*img, w, h, 1, VK_FORMAT_R8G8B8A8_UNORM,
                   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT)) {
      Destroy(*img);
      return 0;
    }
    return NewId(std::move(img));
  }
  void CopyTarget(Copy &c, int w, int h) override {
    if (!c.id || c.width != static_cast<unsigned>(w) || c.height != static_cast<unsigned>(h)) {
      if (c.id)
        DeleteTexture(c.id);
      c.id = NewTarget(static_cast<unsigned>(Hi(w)), static_cast<unsigned>(Hi(h)));
      c.width = static_cast<unsigned>(w);
      c.height = static_cast<unsigned>(h);
    }
  }
  void CopyPass(const CopyParams &p) override {
    Image *dst = ImageOf(p.target);
    if (!dst)
      return;
    FlushClear();
    if (p.depth)
      ResolveDepth();
    Begin();
    EndPass();
    VkCommandBuffer cb = F().draw;
    Image &src = p.depth ? efbDepth : efbColor;
    Transition(cb, src, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    timing.copies++;
    BeginTargetPass(copyPass, *dst);
    dst->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;  // the pass's final layout
    const VkViewport vp{0.0f, 0.0f, float(Hi(p.tw)), float(Hi(p.th)), 0.0f, 1.0f};
    const VkRect2D sc{{0, 0}, {static_cast<std::uint32_t>(Hi(p.tw)), static_cast<std::uint32_t>(Hi(p.th))}};
    vkCmdSetViewport(cb, 0, 1, &vp);
    vkCmdSetScissor(cb, 0, 1, &sc);
    std::vector<std::uint8_t> pc(copy.constants.bytes, 0);
    const float rect[4] = {Sf(p.x), Sf(p.y), Sf(p.w), Sf(p.h)};
    const float size[2] = {static_cast<float>(Lo(kEfbWidth)), static_cast<float>(Lo(kEfbHeight))};
    const std::int32_t mode = p.mode, half = p.half ? 1 : 0;
    Put(pc, copy, "mode", mode);
    Put(pc, copy, "rect", rect);
    Put(pc, copy, "size", size);
    Put(pc, copy, "halfScale", half);
    Put(pc, copy, "gain", p.gain);
    Put(pc, copy, "limitY", p.limit);
    Put(pc, copy, "taps", p.taps);
    Put(pc, copy, "lineStep", p.step);
    Put(pc, copy, "box", p.box);
    const VkImageView view = src.view;
    const VkSampler s = p.depth ? nearestClamp : linearClamp;
    BindFixed(copy, &view, &s, 1, pc);
    vkCmdDraw(cb, 4, 1, 0, 0);
    EndPass();
  }
  // ---- the display copy's filters (E5, as GlRenderer's): FXAA, Sharpen, the PSone demake; each a pass of the
  // shared shaders (gx_fixed_shaders.h) into an image of the copy's size, shown instead of the XFB ----
  void DisplayEffects(int pw, int ph, int y, int h, int w) override {
    FilterFxaa(pw, ph);
    FilterSharpen(pw, ph, y, h);
    FilterPsx(pw, ph, w, h);
    FilterColour(pw, ph);
    FilterCrt(pw, ph, w, h);
  }
  // the picture shown: the last filter's, else the XFB
  Image *ShownImage() {
    if (colourShown && colourImg.image)
      return &colourImg;
    if (psxShown && psxImg.image)
      return &psxImg;
    if (sharpShown && sharpImg.image)
      return &sharpImg;
    if (fxaaShown && fxaaImg.image)
      return &fxaaImg;
    return ImageOf(xfbId);
  }
  bool FilterImage(Image &img, int w, int h) {
    if (img.image && img.width == static_cast<unsigned>(w) && img.height == static_cast<unsigned>(h))
      return true;
    if (img.image)
      Trash(img);
    return MakeImage(img, static_cast<unsigned>(w), static_cast<unsigned>(h), 1, VK_FORMAT_R8G8B8A8_UNORM,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                     VK_IMAGE_ASPECT_COLOR_BIT);
  }
  bool FilterProgram(Fixed &f, const char *vs, const char *fs, const char *what) {
    if (f.pipeline)
      return true;
    std::string error;
    const VkColorComponentFlags all = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                                      VK_COLOR_COMPONENT_A_BIT;
    if (MakeFixed(f, vs, fs, copyPass, all, false, &error))
      return true;
    GXLOG("%s (Vulkan): shader failed: %s", what, error.c_str());
    FreeFixed(f);
    return false;
  }
  // one pass of a filter: `srcs` read (linear, clamped), `dst` drawn whole
  void FilterPass(const Fixed &f, Image &dst, Image *const *srcs, std::uint32_t n, const std::vector<std::uint8_t> &pc) {
    Begin();
    EndPass();
    VkCommandBuffer cb = F().draw;
    VkImageView views[2]{};
    VkSampler samp[2] = {linearClamp, linearClamp};
    for (std::uint32_t i = 0; i < n && i < 2; i++) {
      Transition(cb, *srcs[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
      views[i] = srcs[i]->view;
    }
    BeginTargetPass(copyPass, dst);
    dst.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;  // the pass's final layout
    const VkViewport vp{0.0f, 0.0f, float(dst.width), float(dst.height), 0.0f, 1.0f};
    const VkRect2D sc{{0, 0}, {dst.width, dst.height}};
    vkCmdSetViewport(cb, 0, 1, &vp);
    vkCmdSetScissor(cb, 0, 1, &sc);
    BindFixed(f, views, samp, n, pc);
    vkCmdDraw(cb, 4, 1, 0, 0);
    EndPass();
  }
  // FXAA: the display copy just made (w x h texels) smoothed (GlRenderer::Fxaa)
  void FilterFxaa(int w, int h) {
    fxaaShown = false;
    Image *x = ImageOf(xfbId);
    if (!fxaaOn || !x || w < 16 || h < 16)
      return;
    if (!FilterProgram(fxaaFx, fixed::kFxaaVs, fixed::kFxaaFs, "FXAA")) {
      fxaaOn = false;  // no shader on this driver: off for good (the menu's switch stays)
      return;
    }
    if (!FilterImage(fxaaImg, w, h))
      return;
    std::vector<std::uint8_t> pc(fxaaFx.constants.bytes, 0);
    const float texel[2] = {1.0f / static_cast<float>(w), 1.0f / static_cast<float>(h)};
    Put(pc, fxaaFx, "texel", texel);
    Image *src[1] = {x};
    FilterPass(fxaaFx, fxaaImg, src, 1, pc);
    fxaaShown = true;
    stats.fxaaPasses++;
  }
  // Sharpen: the display copy (after FXAA; w x h texels of the EFB rows y..y+rows), not a movie's
  // (GlRenderer::Sharpen)
  void FilterSharpen(int w, int h, int y, int rows) {
    sharpShown = false;
    Image *x = ImageOf(xfbId);
    if (sharpLevel <= 0 || chunkMovie || !x || w < 16 || h < 16 || rows < 1)
      return;
    if (!FilterProgram(sharpFx, fixed::kSharpenVs, fixed::kSharpenFs, "sharpen")) {
      sharpLevel = 0;
      return;
    }
    if (!FilterImage(sharpImg, w, h))
      return;
    // the rows shown, in texels of this copy (row 0 its top)
    const int shownT = shownTop.load(std::memory_order_relaxed), shownB = shownBottom.load(std::memory_order_relaxed);
    const int first = std::max(0, std::min(h - 1, (shownT - y) * h / rows));
    const int last = std::max(first, std::min(h - 1, (shownB - y) * h / rows - 1));
    static float amounts[2] = {-1.0f, -1.0f};
    if (amounts[0] < 0.0f) {
      amounts[0] = fixed::kSharpLight;
      amounts[1] = fixed::kSharpStrong;
      if (const char *test = std::getenv("RE4_GX_SHARPEN_AMOUNT"))
        std::sscanf(test, "%f,%f", &amounts[0], &amounts[1]);
    }
    std::vector<std::uint8_t> pc(sharpFx.constants.bytes, 0);
    const float amount = amounts[sharpLevel >= 2 ? 1 : 0];
    const std::int32_t lim[3] = {w - 1, first, last};
    Put(pc, sharpFx, "amount", amount);
    Put(pc, sharpFx, "lim", lim);
    Image *src[1] = {fxaaShown && fxaaImg.image ? &fxaaImg : x};
    FilterPass(sharpFx, sharpImg, src, 1, pc);
    sharpShown = true;
    stats.sharpenPasses++;
  }
  // the PSone demake: the picture shown so far (w x h texels; gw x gh of the game's pixels) on a grid of half the
  // game's pixels, a cell held at its level of the picture before (GlRenderer::Psx)
  void FilterPsx(int w, int h, int gw, int gh) {
    const bool wasShown = psxShown;
    psxShown = false;
    Image *x = ImageOf(xfbId);
    if (!psxOn || !x || w < 16 || h < 16 || gw < 4 || gh < 4) {
      psxPrevValid = false;
      return;
    }
    if (!FilterProgram(psxFx, fixed::kPsxVs, fixed::kPsxFs, "PSone demake")) {
      psxOn = false;
      return;
    }
    if (!psxImg.image || !psxPrevImg.image || psxImg.width != static_cast<unsigned>(w) ||
        psxImg.height != static_cast<unsigned>(h)) {
      if (!FilterImage(psxImg, w, h) || !FilterImage(psxPrevImg, w, h))
        return;
      psxPrevValid = false;
    }
    Image *from = ShownImage();  // the XFB, or a filter's picture of it
    // the picture before becomes psxPrevImg, the new one goes to the other image
    std::swap(psxImg, psxPrevImg);
    const bool usePrev = psxPrevValid && wasShown && psxGridW == gw / 2 && psxGridH == gh / 2;
    psxGridW = gw / 2;
    psxGridH = gh / 2;
    std::vector<std::uint8_t> pc(psxFx.constants.bytes, 0);
    const float grid[2] = {static_cast<float>(gw / 2), static_cast<float>(gh / 2)};
    const float use = usePrev ? 1.0f : 0.0f;
    Put(pc, psxFx, "grid", grid);
    Put(pc, psxFx, "usePrev", use);
    Image *src[2] = {from, &psxPrevImg};
    FilterPass(psxFx, psxImg, src, 2, pc);
    psxShown = true;
    psxPrevValid = true;
  }
  // Colour (0.99.9): the picture shown so far (w x h texels) graded (GlRenderer::Colour)
  void FilterColour(int w, int h) {
    colourShown = false;
    if (colourMode <= 0 || colourFailed || !ImageOf(xfbId) || w < 16 || h < 16)
      return;
    if (!FilterProgram(colourFx, fixed::kQuadVs, fixed::kColourFs, "colour")) {
      colourFailed = true;
      return;
    }
    if (!FilterImage(colourImg, w, h))
      return;
    std::vector<std::uint8_t> pc(colourFx.constants.bytes, 0);
    const std::int32_t mode = colourMode;
    Put(pc, colourFx, "mode", mode);
    Put(pc, colourFx, "strength", colourStrength);
    Image *src[1] = {ShownImage()};
    FilterPass(colourFx, colourImg, src, 1, pc);
    colourShown = true;
    stats.colourPasses++;
  }
  // the CRT's pictures (0.99.9): the game lines with the colour bleed, their glow (GlRenderer::Crt)
  void FilterCrt(int pw, int ph, int gw, int gh) {
    crtReady = false;
    if (crtLevel <= 0 || crtFailed || !ImageOf(xfbId) || pw < 16 || ph < 16 || gw < 16 || gh < 16)
      return;
    if (!FilterProgram(crtLineFx, fixed::kQuadVs, fixed::kCrtLineFs, "CRT lines") ||
        !FilterProgram(crtGlowFx, fixed::kQuadVs, fixed::kCrtGlowFs, "CRT glow")) {
      crtFailed = true;
      return;
    }
    const fixed::CrtPreset &p = fixed::kCrtPresets[crtLevel >= 2 ? 1 : 0];
    const int lw = std::min(pw, 1280), ww = std::max(1, gw / 4), wh = std::max(1, gh / 4);
    if (!FilterImage(crtLineImg, lw, gh) || !FilterImage(crtGlowImg, ww, wh))
      return;
    std::vector<std::uint8_t> pl(crtLineFx.constants.bytes, 0);
    Put(pl, crtLineFx, "bleed", p.bleed / static_cast<float>(gw));
    Image *from[1] = {ShownImage()};
    FilterPass(crtLineFx, crtLineImg, from, 1, pl);
    std::vector<std::uint8_t> pg(crtGlowFx.constants.bytes, 0);
    const float step[2] = {1.0f / static_cast<float>(ww), 1.0f / static_cast<float>(wh)};
    Put(pg, crtGlowFx, "glowStep", step);
    Image *lines[1] = {&crtLineImg};
    FilterPass(crtGlowFx, crtGlowImg, lines, 1, pg);
    crtLines = gh;
    crtReady = true;
    stats.crtPasses++;
  }
  // the CRT's screen shader as Vulkan takes it (row 0 at the top: no turn)
  static std::string CrtFsVk() {
    std::string fs = fixed::kCrtFs;
    const std::string flip = "1.0 - vUv.y";
    const std::size_t at = fs.find(flip);
    if (at != std::string::npos)
      fs.replace(at, flip.size(), "vUv.y");
    return fs;
  }
  // whether the CRT draws the screen now; its pipeline for `rp` (the screenshot's pass or the swapchain's) made once
  bool CrtOn() const {
    return crtLevel > 0 && crtReady && !crtFailed && crtLineImg.image && crtGlowImg.image;
  }
  // the upscaler's program 1 SGSR, 2 EASU, 3 RCAS (gx_upscale.h): made once, in the filters' pass
  bool UpscaleFx(int program) {
    Fixed &f = upFx[program - 1];
    if (f.pipeline)
      return true;
    if (upFailed[program - 1])
      return false;
    const UpscaleSources s = UpscaleShaders(true, program);
    VkFixedLayout l;
    l.samplers = {program == 1 ? "ps0" : "src"};
    if (program == 1) {
      l.constants = {{"ViewportInfo", 0, 16}, {"rows", 16, 8}};
      l.bytes = kSgsrPushBytes;
    } else if (program == 2) {
      l.constants = {{"con0", 0, 16}, {"con1", 16, 16}, {"con2", 32, 16}, {"con3", 48, 16}, {"rows", 64, 8}};
      l.bytes = kEasuPushBytes;
    } else {
      l.constants = {{"con", 0, 16}, {"rows", 16, 8}};
      l.bytes = kRcasPushBytes;
    }
    const char *what = program == 1 ? "SGSR" : program == 2 ? "FSR EASU" : "FSR RCAS";
    std::string error;
    const VkColorComponentFlags all = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                                      VK_COLOR_COMPONENT_A_BIT;
    if (MakeFixed(f, s.vs, program == 1 ? s.sgsr : program == 2 ? s.easu : s.rcas, copyPass, all, false, &error, true,
                  &l)) {
      GXLOG("upscaler: %s ready (Vulkan)", what);
      return true;
    }
    GXLOG("upscaler: the %s shader failed (Vulkan; the plain stretch instead): %s", what, error.c_str());
    FreeFixed(f);
    upFailed[program - 1] = true;
    return false;
  }
  // The picture shown (`src`; its rows r0 + r1) at the box's size w x h through the upscaler (GlRenderer::Upscale):
  // the picture to show 1:1 (rows 0..1), nullptr for the plain stretch (off, not larger, the CRT, a movie, no
  // shader). Outside a render pass (before the screen's).
  Image *Upscale(Image *src, float r0, float r1, int w, int h) {
    if (upscaler == kUpscaleOff || !src || !src->view || chunkMovie || CrtOn() || w < 16 || h < 16 ||
        src->width < 16 || src->height < 16)
      return nullptr;
    const float texW = static_cast<float>(src->width), texH = static_cast<float>(src->height);
    const float inW = texW, inH = r1 * texH;
    if (static_cast<float>(w) <= inW * 1.02f && static_cast<float>(h) <= inH * 1.02f)
      return nullptr;  // not larger: the plain (shrinking) stretch
    const bool fsr = upscaler == kUpscaleFsr;
    if (!UpscaleFx(fsr ? 2 : 1) || (fsr && !UpscaleFx(3)))
      return nullptr;
    if (!FilterImage(upImg[0], w, h) || (fsr && !FilterImage(upImg[1], w, h)))
      return nullptr;
    const Fixed &f = upFx[fsr ? 1 : 0];
    std::vector<std::uint8_t> pc(f.constants.bytes, 0);
    const float rows[2] = {r0, r1};
    Put(pc, f, "rows", rows);
    if (!fsr) {
      const float info[4] = {1.0f / texW, 1.0f / texH, texW, texH};
      Put(pc, f, "ViewportInfo", info);
    } else {
      std::uint32_t con[16];
      EasuConstants(con, inW, inH, texW, texH, static_cast<float>(w), static_cast<float>(h), r0 * texH);
      std::memcpy(pc.data(), con, sizeof(con));
    }
    Image *in[1] = {src};
    FilterPass(f, upImg[0], in, 1, pc);
    if (fsr) {
      // RCAS: the upscaled picture sharpened (AMD's 0.2 stops)
      std::vector<std::uint8_t> pr(upFx[2].constants.bytes, 0);
      const float whole[2] = {0.0f, 1.0f};
      Put(pr, upFx[2], "rows", whole);
      std::uint32_t con[4];
      RcasConstants(con, 0.2f);
      std::memcpy(pr.data(), con, sizeof(con));
      Image *mid[1] = {&upImg[0]};
      FilterPass(upFx[2], upImg[1], mid, 1, pr);
    }
    upscalePasses++;
    return &upImg[fsr ? 1 : 0];
  }
  bool CrtWanted(Fixed &f, const char *vs, VkRenderPass rp) {
    if (crtLevel <= 0 || !crtReady || crtFailed || !crtLineImg.image || !crtGlowImg.image || !rp)
      return false;
    if (f.pipeline)
      return true;
    std::string error;
    const VkColorComponentFlags all = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                                      VK_COLOR_COMPONENT_A_BIT;
    if (MakeFixed(f, vs, CrtFsVk(), rp, all, false, &error))
      return true;
    GXLOG("CRT (Vulkan): shader failed: %s", error.c_str());
    FreeFixed(f);
    crtFailed = true;
    return false;
  }
  // the CRT's constants for a box of w x h screen pixels showing rows r0 + r1 of the copy
  void CrtConstants(const Fixed &f, std::vector<std::uint8_t> &pc, int w, int h, float r0, float r1) {
    const fixed::CrtPreset &p = fixed::kCrtPresets[crtLevel >= 2 ? 1 : 0];
    const float rowsv[2] = {r0, r1}, box[2] = {static_cast<float>(w), static_cast<float>(h)};
    const float shape[4] = {p.warpX, p.warpY, p.corner, p.vignette};
    const float beam[4] = {p.sigmaDark, p.sigmaBright, p.boost, p.glow};
    const float mask[2] = {p.maskKind, p.maskStrength};
    Put(pc, f, "rows", rowsv);
    Put(pc, f, "lines", static_cast<float>(crtLines));
    Put(pc, f, "box", box);
    Put(pc, f, "shape", shape);
    Put(pc, f, "beam", beam);
    Put(pc, f, "mask", mask);
  }
  void BindCrt(const Fixed &f, const std::vector<std::uint8_t> &pc) {
    BindFixedNamed(f, {{"crtLine", crtLineImg.view, linearClamp}, {"crtGlow", crtGlowImg.view, linearClamp}}, pc);
  }
  // ---- the depth map for GXPeekZ (as GlRenderer::SnapshotDepth / DeliverDepth) ----
  void DeliverDepth() {
    Poll();
    for (PeekSlot &s : peekSlot) {
      if (!s.serial || s.serial > done)
        continue;
      if (depthSink)
        depthSink(reinterpret_cast<const std::uint32_t *>(s.buffer.map), s.picture);
      stats.depthDelivered++;
      s.serial = 0;
    }
  }
  bool MakePeek() {
    std::string fs = fixed::kPeekFs, error;
    const VkColorComponentFlags all = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                                      VK_COLOR_COMPONENT_A_BIT;
    if (!MakeFixed(peek, fixed::kPeekVs, fs, copyPass, all, false, &error)) {
      GXLOG("depth map for GXPeekZ (Vulkan): %s", error.c_str());
      return false;
    }
    if (!MakeImage(peekImage, kDepthWidth, kDepthHeight, 1, VK_FORMAT_R8G8B8A8_UNORM,
                   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT))  // (sampled: the copy pass leaves it as a texture)
      return false;
    for (PeekSlot &s : peekSlot)
      if (!MakeBuffer(VkDeviceSize(kDepthWidth) * kDepthHeight * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &s.buffer))
        return false;
    return true;
  }
  void SnapshotDepth() override {
    FlushClear();
    peekWanted = false;
    if (!depthSink || peekFailed)
      return;
    if (!peekReady) {
      if (!MakePeek()) {
        peekFailed = true;
        return;
      }
      peekReady = true;
    }
    DeliverDepth();
    PeekSlot *slot = !peekSlot[0].serial ? &peekSlot[0] : !peekSlot[1].serial ? &peekSlot[1] : nullptr;
    if (!slot)
      return;  // the GPU is two maps behind: the core keeps the last one (it ages out there)
    ResolveDepth();
    Begin();
    EndPass();
    VkCommandBuffer cb = F().draw;
    Transition(cb, efbDepth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    BeginTargetPass(copyPass, peekImage);
    peekImage.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    const VkViewport vp{0.0f, 0.0f, float(kDepthWidth), float(kDepthHeight), 0.0f, 1.0f};
    const VkRect2D sc{{0, 0}, {static_cast<std::uint32_t>(kDepthWidth), static_cast<std::uint32_t>(kDepthHeight)}};
    vkCmdSetViewport(cb, 0, 1, &vp);
    vkCmdSetScissor(cb, 0, 1, &sc);
    std::vector<std::uint8_t> pc(peek.constants.bytes, 0);
    const float size[2] = {static_cast<float>(Lo(kEfbWidth)), static_cast<float>(Lo(kEfbHeight))};
    const float scale = Sf(1);
    Put(pc, peek, "size", size);
    Put(pc, peek, "scale", scale);
    const VkImageView view = efbDepth.view;
    BindFixed(peek, &view, &nearestClamp, 1, pc);
    vkCmdDraw(cb, 4, 1, 0, 0);
    EndPass();
    Transition(cb, peekImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {static_cast<std::uint32_t>(kDepthWidth), static_cast<std::uint32_t>(kDepthHeight), 1};
    vkCmdCopyImageToBuffer(cb, peekImage.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, slot->buffer.buffer, 1, &region);
    auto mb = Make<VkMemoryBarrier>(VK_STRUCTURE_TYPE_MEMORY_BARRIER);
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0,
                         nullptr);
    slot->serial = F().serial;
    slot->picture = peekPicture;
    stats.depthSnapshots++;
  }
  void PlainEfb() override {}

  // ---- the picture ----
  unsigned Xfb(unsigned *width, unsigned *height) const override {
    if (width)
      *width = xfbWidth;
    if (height)
      *height = xfbHeight;
    return haveXfb ? xfbId : 0;
  }
  // (1.3.3) "Side edges: Mirrored" (GxCore::sideEdges; GlRenderer::DrawEdges): the small picture of the box (x, w: the
  // box across the screen, which is 2 x + w wide) from the shown picture `src` (its rows r0 + r1), outside a render pass
  // (before the screen's); false when no strips are drawn (off, a box as wide as the screen, VISetBlack, no shader)
  bool EdgeSmall(Image *src, float r0, float r1, int x, int w) {
    if (!sideEdges.load(std::memory_order_relaxed) || edgeFailed || viBlack || !src || !src->view || x <= 0 || w <= 0)
      return false;
    if (!FilterProgram(edgeSmallFx, fixed::kQuadVs, fixed::kEdgeSmallFs, "side edges") ||
        !FilterImage(edgeImg, fixed::kEdgeSmallW, fixed::kEdgeSmallH)) {
      edgeFailed = true;  // black edges from now on
      return false;
    }
    std::vector<std::uint8_t> pc(edgeSmallFx.constants.bytes, 0);
    const float rows[2] = {r0, r1};
    Put(pc, edgeSmallFx, "rows", rows);
    Image *in[1] = {src};
    FilterPass(edgeSmallFx, edgeImg, in, 1, pc);
    stats.edgePasses++;
    return true;
  }
  // the strips' pipeline for `rp` (the screenshot's pass: kEdgeFs with Vulkan's rows; the swapchain's: kEdgeSwapFs),
  // made once
  bool EdgeStripFx(Fixed &f, VkRenderPass rp, bool swap) {
    if (f.pipeline)
      return true;
    if (edgeFailed || !rp)
      return false;
    std::string error;
    const VkColorComponentFlags all = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                                      VK_COLOR_COMPONENT_A_BIT;
    bool made;
    if (swap) {
      VkFixedLayout l;
      l.constants = {{"rect", 0, 16}, {"rot", 16, 16}, {"strip", 32, 8}};
      l.samplers = {"small"};
      l.bytes = 48;
      made = MakeFixed(f, kEdgeSwapVs, kEdgeSwapFs, rp, all, false, &error, true, &l);
    } else {
      std::string fs = fixed::kEdgeFs;
      const std::string flip = "1.0 - vUv.y";
      const std::size_t at = fs.find(flip);
      if (at != std::string::npos)
        fs.replace(at, flip.size(), "vUv.y");
      made = MakeFixed(f, fixed::kQuadVs, fs, rp, all, false, &error);
    }
    if (made)
      return true;
    GXLOG("side edges (Vulkan): shader failed (black edges instead): %s", error.c_str());
    FreeFixed(f);
    edgeFailed = true;
    return false;
  }
  // the latest display copy into `target` (whose pass is begun), at (x, y, w, h) counted from its top left
  void DrawPresent(Image &target, int x, int y, int w, int h, unsigned top, unsigned rows) {
    const float lines = static_cast<float>(xfbHeight ? xfbHeight : 1);
    float r[2] = {0.0f, 1.0f};
    if (rows && top + rows <= xfbHeight) {
      r[0] = static_cast<float>(top) / lines;
      r[1] = static_cast<float>(rows) / lines;
    }
    // the upscaler (1.1.0): the picture at the box's size first, then shown 1:1
    Image *up = viBlack ? nullptr : Upscale(ShownImage(), r[0], r[1], w, h);
    // (1.3.3) the side edges' small picture from the picture's rows (not the upscaled one)
    const bool edges = EdgeSmall(ShownImage(), r[0], r[1], x, w) && EdgeStripFx(edgeShotFx, screenPass, false);
    if (up) {
      r[0] = 0.0f;
      r[1] = 1.0f;
    }
    VkCommandBuffer cb = F().draw;
    BeginTargetPass(screenPass, target);
    target.layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    if (viBlack)
      return;  // VISetBlack: black, whatever the XFB holds
    Image *xfb = up ? up : ShownImage();
    if (!xfb)
      return;
    const VkViewport vp{float(x), float(y), float(w), float(h), 0.0f, 1.0f};
    const VkRect2D sc{{std::max(0, x), std::max(0, y)}, {target.width, target.height}};
    vkCmdSetViewport(cb, 0, 1, &vp);
    vkCmdSetScissor(cb, 0, 1, &sc);
    if (CrtWanted(crtShotFx, fixed::kQuadVs, screenPass)) {
      std::vector<std::uint8_t> pc(crtShotFx.constants.bytes, 0);
      CrtConstants(crtShotFx, pc, w, h, r[0], r[1]);
      BindCrt(crtShotFx, pc);
    } else {
      std::vector<std::uint8_t> pc(present.constants.bytes, 0);
      Put(pc, present, "rows", r);
      const VkImageView view = xfb->view;
      const VkSampler s = linearClamp;
      BindFixed(present, &view, &s, 1, pc);
    }
    vkCmdDraw(cb, 4, 1, 0, 0);
    if (edges) {
      // the strips beside the box (left: the box's u from -span to 0; right: from 1 to 1 + span)
      const float span = static_cast<float>(x) / static_cast<float>(w);
      const VkRect2D whole{{0, 0}, {target.width, target.height}};
      vkCmdSetScissor(cb, 0, 1, &whole);
      for (int side = 0; side < 2; side++) {
        const VkViewport sv{side ? float(x + w) : 0.0f, float(y), float(x), float(h), 0.0f, 1.0f};
        vkCmdSetViewport(cb, 0, 1, &sv);
        std::vector<std::uint8_t> pc(edgeShotFx.constants.bytes, 0);
        const float strip[2] = {side ? 1.0f : -span, span};
        Put(pc, edgeShotFx, "strip", strip);
        const VkImageView view = edgeImg.view;
        const VkSampler s = linearClamp;
        BindFixed(edgeShotFx, &view, &s, 1, pc);
        vkCmdDraw(cb, 4, 1, 0, 0);
      }
    }
    // the overlay as on the screen (GL's screenshot has the minimap too)
    const VkViewport whole{0.0f, 0.0f, float(target.width), float(target.height), 0.0f, 1.0f};
    const VkRect2D all{{0, 0}, {target.width, target.height}};
    vkCmdSetViewport(cb, 0, 1, &whole);
    vkCmdSetScissor(cb, 0, 1, &all);
    const float identity[4] = {1.0f, 0.0f, 0.0f, 1.0f};
    DrawOverlay(cb, identity, screenPass, overlayShotPipe, static_cast<int>(target.width),
                static_cast<int>(target.height));
  }
  // ---- the overlay (GxOverlay, the minimap): drawn in the screen's pass after the picture ----
  void SetOverlay(const GxOverlay &o) override { overlay = o; }
  bool PresentTimes() const override { return dev && vk.displayTiming; }
  void SetPresentHook(GxPresentHook hook, void *user) override {
    presentHook = hook;
    presentHookUser = user;
  }
  // the overlay's pipelines (triangles, lines) for a pass: the swapchain's or the screenshot's
  bool MakeOverlay(VkRenderPass rp, VkPipeline out[2]) {
    std::string log;
    VkShaderModule vs = Module(kOverlayVs, true, &log), fs = vs ? Module(kOverlayFs, false, &log) : VK_NULL_HANDLE;
    if (!vs || !fs) {
      GXLOG("Vulkan overlay: %s", log.c_str());
      if (vs)
        vkDestroyShaderModule(dev, vs, nullptr);
      return false;
    }
    if (!overlayLayout) {
      VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT, 0, 32};
      auto pl = Make<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
      pl.pushConstantRangeCount = 1;
      pl.pPushConstantRanges = &range;
      vkCreatePipelineLayout(dev, &pl, nullptr, &overlayLayout);
    }
    std::vector<VkPipelineShaderStageCreateInfo> stages(2);
    for (auto &st : stages)
      st = Make<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs;
    stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fs;
    stages[1].pName = "main";
    VkVertexInputBindingDescription bind{0, 6 * sizeof(float), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attrs[2] = {{0, 0, VK_FORMAT_R32G32_SFLOAT, 0},
                                                  {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 2 * sizeof(float)}};
    auto vin = Make<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
    vin.vertexBindingDescriptionCount = 1;
    vin.pVertexBindingDescriptions = &bind;
    vin.vertexAttributeDescriptionCount = 2;
    vin.pVertexAttributeDescriptions = attrs;
    auto rs = Make<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    auto ds = Make<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                         VK_COLOR_COMPONENT_A_BIT;
    cba.blendEnable = VK_TRUE;  // as GL's glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA)
    cba.srcColorBlendFactor = cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    cba.dstColorBlendFactor = cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.colorBlendOp = cba.alphaBlendOp = VK_BLEND_OP_ADD;
    for (int lines = 0; lines < 2; lines++) {
      auto ia = Make<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
      ia.topology = lines ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
      out[lines] = MakeGraphics(stages, vin, ia, rs, ds, cba, overlayLayout, rp, lines != 0);
    }
    vkDestroyShaderModule(dev, vs, nullptr);
    vkDestroyShaderModule(dev, fs, nullptr);
    return out[0] && out[1];
  }
  // the pipelines of the swapchain's pass (with it: its format may change), or all of them with the layout
  void FreeOverlay(bool all = false) {
    for (VkPipeline &pp : overlayPipe) {
      if (pp)
        vkDestroyPipeline(dev, pp, nullptr);
      pp = VK_NULL_HANDLE;
    }
    if (!all)
      return;
    for (VkPipeline &pp : overlayShotPipe) {
      if (pp)
        vkDestroyPipeline(dev, pp, nullptr);
      pp = VK_NULL_HANDLE;
    }
    if (overlayLayout)
      vkDestroyPipelineLayout(dev, overlayLayout, nullptr);
    overlayLayout = VK_NULL_HANDLE;
  }
  // the overlay into a screen pass (begun; the picture is drawn) of W x H pixels: rot is the display's turn
  void DrawOverlay(VkCommandBuffer cb, const float rot[4], VkRenderPass rp, VkPipeline pipes[2], int W, int H) {
    const GxOverlay &o = overlay;
    if (o.verts.empty() || o.parts.empty() || o.size <= 0 || W <= 0 || H <= 0 || overlayFailed)
      return;
    if (!pipes[0] && !MakeOverlay(rp, pipes)) {
      overlayFailed = true;
      return;
    }
    Frame &f = F();
    std::size_t b = 0;
    VkDeviceSize at = 0;
    const VkDeviceSize bytes = o.verts.size() * sizeof(float);
    if (!Alloc(f.vertex, bytes, 16, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT, &b, &at))
      return;
    std::memcpy(f.vertex[b].map + at, o.verts.data(), bytes);
    const VkBuffer buf = f.vertex[b].buffer;
    vkCmdBindVertexBuffers(cb, 0, 1, &buf, &at);
    boundVb = VK_NULL_HANDLE;
    // the square in clip space with y down (GL's viewport counts from the bottom)
    const float fw = float(W), fh = float(H);
    const float pc[8] = {2.0f * o.x / fw - 1.0f, 2.0f * (fh - o.y - o.size) / fh - 1.0f,
                         2.0f * (o.x + o.size) / fw - 1.0f, 2.0f * (fh - o.y) / fh - 1.0f, rot[0], rot[1], rot[2], rot[3]};
    for (const GxOverlay::Part &part : o.parts) {
      vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes[part.lines ? 1 : 0]);
      vkCmdPushConstants(cb, overlayLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc), pc);
      if (part.lines && vk.enabled.wideLines)
        vkCmdSetLineWidth(cb, std::max(1.0f, std::min(o.lineWidth, vk.properties.limits.lineWidthRange[1])));
      vkCmdDraw(cb, static_cast<std::uint32_t>(part.count), 1, static_cast<std::uint32_t>(part.first), 0);
    }
    boundPipeline = VK_NULL_HANDLE;
    constantsValid = false;
    boundLineWidth = -1.0f;
  }
  // ---- the screen: the Android window's swapchain (E6) ----
  void SetWindow(void *w, int width, int height) override {
    if (w == window) {
      if (width != screenW || height != screenH)
        swapStale = true;
      screenW = width;
      screenH = height;
      return;
    }
    DropSwapchain(true);
#ifdef __ANDROID__
    if (window)
      ANativeWindow_release(static_cast<ANativeWindow *>(window));
    if (w)
      ANativeWindow_acquire(static_cast<ANativeWindow *>(w));
#endif
    window = w;
    screenW = width;
    screenH = height;
    swapStale = true;
  }
  // the swapchain, its images and the semaphores gone (andSurface: the window's surface too)
  void DropSwapchain(bool andSurface) {
    if (!dev)
      return;
    if (recording)
      Submit(false, true);
    vkDeviceWaitIdle(dev);
    for (VkFramebuffer fb : swapFbs)
      vkDestroyFramebuffer(dev, fb, nullptr);
    for (VkImageView v : swapViews)
      vkDestroyImageView(dev, v, nullptr);
    for (VkSemaphore s : renderSem)
      vkDestroySemaphore(dev, s, nullptr);
    swapFbs.clear();
    swapViews.clear();
    swapImages.clear();
    renderSem.clear();
    if (swapchain)
      vkDestroySwapchainKHR(dev, swapchain, nullptr);
    swapchain = VK_NULL_HANDLE;
    if (andSurface && surfaceKhr) {
      vkDestroySurfaceKHR(vk.instance, surfaceKhr, nullptr);
      surfaceKhr = VK_NULL_HANDLE;
    }
  }
  bool MakeSwapchain() {
#ifdef __ANDROID__
    if (!window || !vkCreateAndroidSurfaceKHR || !vkCreateSwapchainKHR)
      return false;
    DropSwapchain(false);
    swapStale = false;
    if (!surfaceKhr) {
      auto sci = Make<VkAndroidSurfaceCreateInfoKHR>(VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR);
      sci.window = static_cast<ANativeWindow *>(window);
      if (!Check(vkCreateAndroidSurfaceKHR(vk.instance, &sci, nullptr, &surfaceKhr), "vkCreateAndroidSurfaceKHR"))
        return false;
    }
    VkBool32 supported = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(vk.physical, vk.family, surfaceKhr, &supported);
    if (!supported) {
      GXLOG("Vulkan: the queue cannot present to this window");
      return false;
    }
    VkSurfaceCapabilitiesKHR caps{};
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk.physical, surfaceKhr, &caps);
    std::uint32_t n = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(vk.physical, surfaceKhr, &n, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(n);
    vkGetPhysicalDeviceSurfaceFormatsKHR(vk.physical, surfaceKhr, &n, formats.data());
    if (formats.empty())
      return false;
    // the picture as GL's window shows it: 8 bits, no sRGB conversion
    VkSurfaceFormatKHR format = formats[0];
    for (VkFormat want : {VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM})
      for (const VkSurfaceFormatKHR &f : formats)
        if (f.format == want && format.format != VK_FORMAT_R8G8B8A8_UNORM) {
          format = f;
          break;
        }
    // pre-rotation (the default since the Retroid's report of 08.11.2026): the picture drawn turned as the display is,
    // so Android neither turns it nor answers "suboptimal"; RE4_VK_PRETRANSFORM=0: the compositor turns it
    const char *pre = std::getenv("RE4_VK_PRETRANSFORM");
    const bool preRotate = !(pre && *pre == '0');
    const VkSurfaceTransformFlagBitsKHR current = caps.currentTransform;
    swapSeenTurn = static_cast<unsigned>(current);
    swapSeenExtent = caps.currentExtent;
    swapCheck = false;
    swapMade++;
    refreshNs = -1;  // (asked again for this swapchain)
    const bool turned = current & (VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR | VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR);
    swapTransform = preRotate || !(caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
                        ? current
                        : VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    VkExtent2D extent = caps.currentExtent;
    if (extent.width == 0xFFFFFFFFu) {
      extent = {static_cast<std::uint32_t>(std::max(1, screenW)), static_cast<std::uint32_t>(std::max(1, screenH))};
    } else if (swapTransform == VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) {
      // drawn as the app sees the screen (the compositor turns it): the app's size, in whichever order the driver
      // gave it
      if (screenW != screenH && extent.width == static_cast<std::uint32_t>(screenH) &&
          extent.height == static_cast<std::uint32_t>(screenW))
        std::swap(extent.width, extent.height);
    } else if (turned && extent.width == static_cast<std::uint32_t>(screenW) &&
               extent.height == static_cast<std::uint32_t>(screenH)) {
      std::swap(extent.width, extent.height);  // pre-rotated: the display's own orientation
    }
    extent.width = std::max(caps.minImageExtent.width, std::min(extent.width, std::max(caps.maxImageExtent.width, 1u)));
    extent.height =
        std::max(caps.minImageExtent.height, std::min(extent.height, std::max(caps.maxImageExtent.height, 1u)));
    // (1.2.2) the images asked for: the driver's minimum + 1, at most 3 (one shown, one waiting, one drawn). Android's
    // own swapchain adds the compositor's buffers to what an app asks (the asked count - 1 + its undequeued buffers)
    // and reports a minimum with them already in it: max(minimum, 3) until 1.2.1 counted them twice (a user's
    // Infinix X6880, Mali-G57: "10 images", and at nearly every picture "BLASTBufferQueue: Already acquired max frames
    // 7 max:5 + 2"; the queue up to 10 pictures deep). Should the driver refuse fewer than its minimum: that minimum.
    const std::uint32_t asked = std::max(2u, std::min(caps.minImageCount + 1, 3u));
    std::uint32_t images = asked;
    if (caps.maxImageCount)
      images = std::min(images, caps.maxImageCount);
    VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    for (VkCompositeAlphaFlagBitsKHR a : {VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
                                          VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
                                          VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR})
      if (caps.supportedCompositeAlpha & a) {
        alpha = a;
        break;
      }
    auto ci = Make<VkSwapchainCreateInfoKHR>(VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);
    ci.surface = surfaceKhr;
    ci.minImageCount = images;
    ci.imageFormat = format.format;
    ci.imageColorSpace = format.colorSpace;
    ci.imageExtent = extent;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = swapTransform;
    ci.compositeAlpha = alpha;
    ci.presentMode = VK_PRESENT_MODE_FIFO_KHR;  // waits for the display's refresh, as eglSwapBuffers
    ci.clipped = VK_TRUE;
    VkResult made = vkCreateSwapchainKHR(dev, &ci, nullptr, &swapchain);
    if (made != VK_SUCCESS && images < caps.minImageCount) {
      ci.minImageCount = images = caps.maxImageCount ? std::min(caps.minImageCount, caps.maxImageCount)
                                                     : caps.minImageCount;
      made = vkCreateSwapchainKHR(dev, &ci, nullptr, &swapchain);
    }
    if (!Check(made, "vkCreateSwapchainKHR"))
      return false;
    swapExtent = extent;
    vkGetSwapchainImagesKHR(dev, swapchain, &n, nullptr);
    swapImages.resize(n);
    vkGetSwapchainImagesKHR(dev, swapchain, &n, swapImages.data());
    {
      // (1.2.2) what was asked and what came (logged when it differs from the last)
      char counts[160];
      std::snprintf(counts, sizeof(counts),
                    "Vulkan swapchain images: %u asked (the driver's minimum %u, maximum %u), %u made", images,
                    caps.minImageCount, caps.maxImageCount, n);
      if (swapCountLogged != counts) {
        swapCountLogged = counts;
        GXLOG("%s", counts);
      }
    }
    if (format.format != swapFormat || !swapPass) {
      if (swapPass)
        vkDestroyRenderPass(dev, swapPass, nullptr);
      FreeFixed(swapPresent);
      FreeFixed(crtSwapFx);
      FreeFixed(edgeSwapFx);
      FreeOverlay();
      swapFormat = format.format;
      swapPass = MakePass(swapFormat, VK_FORMAT_UNDEFINED, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_IMAGE_LAYOUT_UNDEFINED,
                          VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
      VkFixedLayout l;
      l.constants = {{"rect", 0, 16}, {"rot", 16, 16}, {"rows", 32, 8}};
      l.samplers = {"src"};
      l.bytes = 48;
      std::string error;
      const VkColorComponentFlags all = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                        VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
      if (!swapPass || !MakeFixed(swapPresent, kSwapVs, kSwapFs, swapPass, all, false, &error, true, &l)) {
        GXLOG("Vulkan: the screen's pass: %s", error.c_str());
        return false;
      }
    }
    for (VkImage image : swapImages) {
      Image tmp;
      tmp.image = image;
      tmp.format = swapFormat;
      const VkImageView v = MakeView(tmp, VK_IMAGE_ASPECT_COLOR_BIT, 1);
      swapViews.push_back(v);
      swapFbs.push_back(MakeFb(swapPass, {v}, extent.width, extent.height));
      VkSemaphore s = VK_NULL_HANDLE;
      auto sem = Make<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
      vkCreateSemaphore(dev, &sem, nullptr, &s);
      renderSem.push_back(s);
    }
    // (logged when it differs from the last: a turn, a new size; not for each making)
    char line[256];
    std::snprintf(line, sizeof(line),
                  "Vulkan screen: %ux%u, %u images, format %d, the display's turn %u (%s), app screen %dx%d",
                  extent.width, extent.height, n, static_cast<int>(swapFormat), static_cast<unsigned>(current),
                  swapTransform == VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR ? "turned by the compositor" : "pre-rotated",
                  screenW, screenH);
    if (swapLogged != line) {
      swapLogged = line;
      GXLOG("%s (swapchain %u)", line, swapMade);
    }
    return true;
#else
    return false;
#endif
  }
  // "suboptimal" before: the surface's turn or size changed (then anew), or not (then left; after a few such looks in
  // a row, no more)
  void LookAtSuboptimal() {
    if (!swapCheck || !surfaceKhr)
      return;
    swapCheck = false;
    // (given up: a look every 120 pictures all the same, for a turn of the display)
    if (suboptimalLooks >= kSuboptimalLooks && ++suboptimalSkipped % 120 != 0)
      return;
    VkSurfaceCapabilitiesKHR caps{};
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk.physical, surfaceKhr, &caps) != VK_SUCCESS)
      return;
    if (static_cast<unsigned>(caps.currentTransform) != swapSeenTurn ||
        caps.currentExtent.width != swapSeenExtent.width || caps.currentExtent.height != swapSeenExtent.height) {
      swapStale = true;
      suboptimalLooks = 0;
      return;
    }
    if (++suboptimalLooks == kSuboptimalLooks)
      GXLOG("Vulkan screen: \"suboptimal\" %u times without a change of the display; the swapchain stays",
            kSuboptimalLooks);
  }
  // once a second: did the display turn (a turn by 180 degrees changes no size, and Android need not answer it with
  // "suboptimal"; the device report of 08.11.2026 showed none)? Then the swapchain anew, turned as the display
  void LookAtTurn() {
    if (!surfaceKhr || !swapchain || ++presentsSinceLook < 60)
      return;
    presentsSinceLook = 0;
    VkSurfaceCapabilitiesKHR caps{};
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk.physical, surfaceKhr, &caps) != VK_SUCCESS)
      return;
    if (static_cast<unsigned>(caps.currentTransform) != swapSeenTurn) {
      GXLOG("Vulkan screen: the display turned (its turn %u, before %u)", static_cast<unsigned>(caps.currentTransform),
            swapSeenTurn);
      swapStale = true;
    }
  }
  bool Present(int x, int y, int w, int h, unsigned top, unsigned rows) override {
    if (!haveXfb)
      return false;
    stats.presents++;
    LookAtSuboptimal();
    LookAtTurn();
    if (!window || ((!swapchain || swapStale) && !MakeSwapchain())) {
      // no screen: the frame to the GPU all the same (split as with a screen: the PC's checks run this)
      Begin();
      SubmitWork();
      Submit(false, true);
      return true;
    }
    Begin();
    // the frame's work goes first, without waiting for the swapchain's image (SubmitWork)
    SubmitWork();
    const int slot = cur;
    std::uint32_t index = 0;
    const auto acquired = std::chrono::steady_clock::now();
    VkResult r = vkAcquireNextImageKHR(dev, swapchain, 1000000000ull, acquireSem[slot], VK_NULL_HANDLE, &index);
    timing.acquireMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - acquired).count();
    timing.presents++;
    if (r == VK_ERROR_OUT_OF_DATE_KHR || (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR)) {
      swapStale = true;
      if (r != VK_ERROR_OUT_OF_DATE_KHR)
        Check(r, "vkAcquireNextImageKHR");
      Submit(false, true);
      return true;
    }
    if (r == VK_SUBOPTIMAL_KHR)
      swapCheck = true;
    // the upscaler (1.1.0): the picture at the box's size before the swapchain's pass, then shown 1:1
    Image *up = nullptr;
    if (!viBlack && screenW > 0 && screenH > 0) {
      const float lines = static_cast<float>(xfbHeight ? xfbHeight : 1);
      const bool part = rows && top + rows <= xfbHeight;
      up = Upscale(ShownImage(), part ? static_cast<float>(top) / lines : 0.0f,
                   part ? static_cast<float>(rows) / lines : 1.0f, w, h);
    }
    // (1.3.3) the side edges' small picture from the picture's rows (not the upscaled one), before the screen's pass
    bool edges = false;
    if (!viBlack && screenW > 0 && screenH > 0) {
      const float lines = static_cast<float>(xfbHeight ? xfbHeight : 1);
      const bool part = rows && top + rows <= xfbHeight;
      edges = EdgeSmall(ShownImage(), part ? static_cast<float>(top) / lines : 0.0f,
                        part ? static_cast<float>(rows) / lines : 1.0f, x, w) &&
              EdgeStripFx(edgeSwapFx, swapPass, true);
    }
    EndPass();
    VkCommandBuffer cb = F().draw;
    auto rbi = Make<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
    rbi.renderPass = swapPass;
    rbi.framebuffer = swapFbs[index];
    rbi.renderArea = {{0, 0}, swapExtent};
    VkClearValue black{};
    black.color = {{0.0f, 0.0f, 0.0f, 1.0f}};
    rbi.clearValueCount = 1;
    rbi.pClearValues = &black;
    vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
    pass = kOtherPass;
    boundPipeline = VK_NULL_HANDLE;
    scissorValid = false;
    Image *xfb = up ? up : ShownImage();
    if (!viBlack && xfb && xfb->view && screenW > 0 && screenH > 0) {
      const VkViewport vp{0.0f, 0.0f, float(swapExtent.width), float(swapExtent.height), 0.0f, 1.0f};
      const VkRect2D sc{{0, 0}, swapExtent};
      vkCmdSetViewport(cb, 0, 1, &vp);
      vkCmdSetScissor(cb, 0, 1, &sc);
      // the box in the app's screen (GL's viewport: from the bottom left) as Vulkan's clip space (y down)
      const float W = float(screenW), H = float(screenH);
      float pc[12] = {2.0f * x / W - 1.0f, 1.0f - 2.0f * (y + h) / H, 2.0f * (x + w) / W - 1.0f, 1.0f - 2.0f * y / H,
                      1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f};
      // pre-rotation: the clip space turned as the display (x' = x cos - y sin, y' = x sin + y cos)
      if (swapTransform == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR) {
        pc[4] = 0.0f, pc[5] = -1.0f, pc[6] = 1.0f, pc[7] = 0.0f;
      } else if (swapTransform == VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR) {
        pc[4] = -1.0f, pc[5] = 0.0f, pc[6] = 0.0f, pc[7] = -1.0f;
      } else if (swapTransform == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR) {
        pc[4] = 0.0f, pc[5] = 1.0f, pc[6] = -1.0f, pc[7] = 0.0f;
      }
      const float lines = static_cast<float>(xfbHeight ? xfbHeight : 1);
      if (rows && top + rows <= xfbHeight && !up) {
        pc[8] = static_cast<float>(top) / lines;
        pc[9] = static_cast<float>(rows) / lines;
      }
      if (CrtWanted(crtSwapFx, fixed::kCrtSwapVs, swapPass)) {
        std::vector<std::uint8_t> bytes(crtSwapFx.constants.bytes, 0);
        Put(bytes, crtSwapFx, "rect", *reinterpret_cast<const float(*)[4]>(pc));
        Put(bytes, crtSwapFx, "rot", *reinterpret_cast<const float(*)[4]>(pc + 4));
        CrtConstants(crtSwapFx, bytes, w, h, pc[8], pc[9]);
        BindCrt(crtSwapFx, bytes);
      } else {
        std::vector<std::uint8_t> bytes(48);
        std::memcpy(bytes.data(), pc, 48);
        const VkImageView view = xfb->view;
        BindFixed(swapPresent, &view, &linearClamp, 1, bytes);
      }
      vkCmdDraw(cb, 4, 1, 0, 0);
      if (edges) {
        // the strips beside the box (as the box: the app's screen, from the bottom left, as clip space; the box's u
        // from -span to 0 at the left, from 1 to 1 + span at the right)
        const float span = static_cast<float>(x) / static_cast<float>(w);
        for (int side = 0; side < 2; side++) {
          const float sx0 = side ? float(x + w) : 0.0f, sx1 = side ? W : float(x);
          float e[12] = {2.0f * sx0 / W - 1.0f, pc[1], 2.0f * sx1 / W - 1.0f, pc[3], pc[4], pc[5], pc[6], pc[7],
                         side ? 1.0f : -span, span, 0.0f, 0.0f};
          std::vector<std::uint8_t> bytes(48);
          std::memcpy(bytes.data(), e, 48);
          const VkImageView view = edgeImg.view;
          BindFixed(edgeSwapFx, &view, &linearClamp, 1, bytes);
          vkCmdDraw(cb, 4, 1, 0, 0);
        }
      }
      DrawOverlay(cb, pc + 4, swapPass, overlayPipe, screenW, screenH);
    }
    EndPass();
    const VkSemaphore done = renderSem[index];
    Submit(false, true, acquireSem[slot], done);
    auto pi = Make<VkPresentInfoKHR>(VK_STRUCTURE_TYPE_PRESENT_INFO_KHR);
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &done;
    pi.swapchainCount = 1;
    pi.pSwapchains = &swapchain;
    pi.pImageIndices = &index;
    // the present times (1.1.0): the pictures shown since the last present to the core's hook, the time it asks for
    // this one (0: the next free vsync, as without the extension); a number for each present, so its time on the
    // screen comes back later
    VkPresentTimeGOOGLE when{};
    auto times = Make<VkPresentTimesInfoGOOGLE>(VK_STRUCTURE_TYPE_PRESENT_TIMES_INFO_GOOGLE);
    if (vk.displayTiming && presentHook) {
      if (refreshNs < 0) {
        VkRefreshCycleDurationGOOGLE cycle{};
        refreshNs = vkGetRefreshCycleDurationGOOGLE(dev, swapchain, &cycle) == VK_SUCCESS
                        ? static_cast<long long>(cycle.refreshDuration)
                        : 0;
      }
      std::uint32_t count = 0;
      shownPictures.clear();
      if (vkGetPastPresentationTimingGOOGLE(dev, swapchain, &count, nullptr) == VK_SUCCESS && count > 0) {
        pastTimes.resize(count);
        if (vkGetPastPresentationTimingGOOGLE(dev, swapchain, &count, pastTimes.data()) >= VK_SUCCESS) {
          for (std::uint32_t i = 0; i < count && i < pastTimes.size(); i++) {
            GxShownPicture s;
            s.id = pastTimes[i].presentID;
            s.actual = static_cast<long long>(pastTimes[i].actualPresentTime);
            s.earliest = static_cast<long long>(pastTimes[i].earliestPresentTime);
            s.margin = static_cast<long long>(pastTimes[i].presentMargin);
            shownPictures.push_back(s);
          }
        }
      }
      when.presentID = ++presentId;
      const long long at = presentHook(presentHookUser, when.presentID, shownPictures.data(),
                                       static_cast<int>(shownPictures.size()), refreshNs, swapMade);
      // (1.2.8) INT64_MIN (PresentStamp::kAuto): "no time" set on the window again; the platform's swapchain hands
      // the value to the window as int64 (desiredPresentTime 0 would leave the last time asked there)
      when.desiredPresentTime = at > 0 || at == -9223372036854775807LL - 1 ? static_cast<std::uint64_t>(at) : 0;
      times.swapchainCount = 1;
      times.pTimes = &when;
      pi.pNext = &times;
    }
    const auto presented = std::chrono::steady_clock::now();
    r = vkQueuePresentKHR(vk.queue, &pi);
    timing.presentMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - presented).count();
    if (r == VK_ERROR_OUT_OF_DATE_KHR)
      swapStale = true;
    else if (r == VK_SUBOPTIMAL_KHR)
      swapCheck = true;
    else if (r == VK_SUCCESS)
      suboptimalLooks = 0;  // (the streak ended)
    else if (r != VK_SUCCESS)
      Check(r, "vkQueuePresentKHR");
    return true;
  }
  unsigned EfbColor() const override { return 0; }
  // `img` to the CPU (RGBA8 rows from the top), the frame submitted and waited for
  bool ReadImage(Image &img, std::vector<std::uint8_t> *rgba) {
    Begin();
    EndPass();
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(img.width) * img.height * 4;
    if (readback.size < bytes) {
      FreeBuffer(readback);
      if (!MakeBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &readback))
        return false;
    }
    VkCommandBuffer cb = F().draw;
    const VkImageLayout was = img.layout;
    Transition(cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {img.width, img.height, 1};
    vkCmdCopyImageToBuffer(cb, img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &region);
    if (was == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
      Transition(cb, img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    auto mb = Make<VkMemoryBarrier>(VK_STRUCTURE_TYPE_MEMORY_BARRIER);
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0,
                         nullptr);
    Submit(true, true);
    rgba->assign(readback.map, readback.map + bytes);
    return true;
  }
  bool ReadXfb(std::vector<std::uint8_t> *rgba, unsigned *width, unsigned *height) override {
    Image *img = ShownImage();
    if (!haveXfb || !img)
      return false;
    if (!ReadImage(*img, rgba))
      return false;
    *width = img->width;
    *height = img->height;
    return true;
  }
  bool ReadPresented(int screenW, int screenH, int x, int y, int w, int h, unsigned top, unsigned rows,
                     std::vector<std::uint8_t> *rgba) override {
    if (!haveXfb || screenW < 1 || screenH < 1)
      return false;
    if (screen.width != static_cast<unsigned>(screenW) || screen.height != static_cast<unsigned>(screenH)) {
      if (screen.image) {
        Begin();
        Trash(screen);
      }
      if (!MakeImage(screen, static_cast<unsigned>(screenW), static_cast<unsigned>(screenH), 1, VK_FORMAT_R8G8B8A8_UNORM,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT))
        return false;
    }
    Begin();
    stats.presents++;
    // Present's rectangle counts from the bottom left (GL's viewport): from the top here
    DrawPresent(screen, x, screenH - y - h, w, h, top, rows);
    EndPass();
    return ReadImage(screen, rgba);
  }

  // ---- the renderer ----
  bool InitHalves(int h, std::string *error) override {
    std::string dummy;
    if (!error)
      error = &dummy;
    halves = std::max(2, h);
    // the fallback to GLES tried on purpose (test switch, port/docs/vulkan-bauplan.md E6)
    if (const char *fail = std::getenv("RE4_VK_FAIL"); fail && *fail == '1') {
      *error = "made to fail on purpose (RE4_VK_FAIL=1)";
      return false;
    }
    ContextOptions o;
    const char *validation = std::getenv("RE4_VK_VALIDATION");
    o.validation = validation && *validation >= '1';
    o.syncValidation = validation && *validation == '2';
#ifdef __ANDROID__
    o.surface = true;  // the window's swapchain (Present)
#endif
    o.log = VkLogLine;
    if (!vk.device) {
      // the run's first renderer (or one after a failed start): the device; the next ones take it as it is
      vk.Destroy();
      if (!vk.Create(o, error))
        return false;
      heap.Init(&vk);
    }
    dev = vk.device;
    GXLOG("GPU (Vulkan): %s; %s; depth %s; present times %s", vk.Describe().c_str(), CompilerName(),
          vk.depthClipControl ? "in GL's clip range (VK_EXT_depth_clip_control)" : "mapped to 0..1",
          vk.displayTiming ? "there (VK_GOOGLE_display_timing)" : "not there");
    const VkFormat depths[] = {VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_X8_D24_UNORM_PACK32, VK_FORMAT_D32_SFLOAT};
    depthFormat = vk.PickFormat(depths, 3, VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT);
    if (depthFormat == VK_FORMAT_UNDEFINED) {
      *error = "no depth format that can be drawn into and sampled";
      return false;
    }
    deviceAnisotropy = std::max(1.0f, vk.enabled.samplerAnisotropy ? vk.properties.limits.maxSamplerAnisotropy : 1.0f);
    anisotropy = std::max(1.0f, std::min(options.anisotropy, deviceAnisotropy));
    // MSAA: the samples asked for where the device draws and samples them (colour, depth; 4 always can), else
    // fewer
    samples = 1;
    {
      const VkPhysicalDeviceLimits &l = vk.properties.limits;
      const VkSampleCountFlags can =
          l.framebufferColorSampleCounts & l.framebufferDepthSampleCounts & l.sampledImageDepthSampleCounts;
      for (int n = std::min(8, std::max(1, options.samples)); n > 1; n /= 2)
        if (can & static_cast<VkSampleCountFlags>(n)) {
          samples = n;
          break;
        }
    }
    if (const char *merge = std::getenv("RE4_GX_MERGE"))
      mergeOn = *merge == '1';
    // render passes: the EFB (what it held loaded), a copy's target (drawn over whole), the screen (cleared)
    efbPass = samples > 1 ? MakeMsaaPass(VK_FORMAT_R8G8B8A8_UNORM, depthFormat, static_cast<VkSampleCountFlagBits>(samples))
                          : MakePass(VK_FORMAT_R8G8B8A8_UNORM, depthFormat, VK_ATTACHMENT_LOAD_OP_LOAD,
                                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    if (samples > 1)
      depthResolvePass = MakeDepthPass(depthFormat);
    copyPass = MakePass(VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_UNDEFINED, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    screenPass = MakePass(VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_UNDEFINED, VK_ATTACHMENT_LOAD_OP_CLEAR,
                          VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    if (!efbPass || !copyPass || !screenPass) {
      *error = "Vulkan render passes";
      return false;
    }
    // (1.2.6, black blocks on an Adreno 730: efbArea, lrzSafe) the driver's render-area granularity for the parts;
    // the see-through draws on an Adreno with their own depth
    {
      efbGranularity = {1, 1};
      if (vkGetRenderAreaGranularity)
        vkGetRenderAreaGranularity(dev, efbPass, &efbGranularity);
      GranularityTest(efbGranularity);
      static bool said = false;
      if (!said) {
        said = true;
        GXLOG("Vulkan: render area granularity %ux%u; EFB passes on a part where a picture draws only there (in steps "
              "of 32 pixels and the granularity)", efbGranularity.width, efbGranularity.height);
      }
      const char *lrz = std::getenv("RE4_GX_VK_LRZ");
      lrzSafe = lrz && *lrz ? *lrz == '1' : AdrenoLrzAcrossPasses(vk.properties.vendorID, vk.properties.deviceID);
      static bool saidLrz = false;
      if (!saidLrz) {
        saidLrz = true;
        GXLOG("Vulkan: see-through draws %s",
              lrzSafe ? "write their own depth (an Adreno: its fast depth test dropped blocks of them)"
              : vk.properties.vendorID == 0x5143 ? "as drawn (an Adreno 610-619 or 630: its fast depth test stays "
                                                   "within a pass)"
                                                 : "as drawn");
      }
    }
    // the layouts of the GX draws: set 0 the uniform blocks (dynamic offsets), set 1 the eight textures
    {
      VkDescriptorSetLayoutBinding b[kUboCount];
      for (int i = 0; i < kUboCount; i++)
        b[i] = {static_cast<std::uint32_t>(i), VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1,
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
      auto dl = Make<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
      dl.bindingCount = kUboCount;
      dl.pBindings = b;
      vkCreateDescriptorSetLayout(dev, &dl, nullptr, &uboLayout);
      VkDescriptorSetLayoutBinding t[8];
      for (int i = 0; i < 8; i++)
        t[i] = {static_cast<std::uint32_t>(i), VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
                nullptr};
      dl.bindingCount = 8;
      dl.pBindings = t;
      vkCreateDescriptorSetLayout(dev, &dl, nullptr, &texLayout);
      const VkDescriptorSetLayout sets[2] = {uboLayout, texLayout};
      VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(VkDrawConstants)};
      auto pl = Make<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
      pl.setLayoutCount = 2;
      pl.pSetLayouts = sets;
      pl.pushConstantRangeCount = 1;
      pl.pPushConstantRanges = &range;
      vkCreatePipelineLayout(dev, &pl, nullptr, &gxLayout);
      VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 64 * kUboCount};
      auto pci = Make<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
      pci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
      pci.maxSets = 64;
      pci.poolSizeCount = 1;
      pci.pPoolSizes = &size;
      vkCreateDescriptorPool(dev, &pci, nullptr, &uboPool);
      if (!shared->pipelineCache) {
        auto cci = Make<VkPipelineCacheCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO);
        vkCreatePipelineCache(dev, &cci, nullptr, &shared->pipelineCache);
      }
      pipelineCache = shared->pipelineCache;
    }
    for (Frame &f : frames) {
      auto cpi = Make<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
      cpi.queueFamilyIndex = vk.family;
      vkCreateCommandPool(dev, &cpi, nullptr, &f.cmdPool);
      auto cai = Make<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
      cai.commandPool = f.cmdPool;
      cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      cai.commandBufferCount = 3;
      VkCommandBuffer cbs[3];
      vkAllocateCommandBuffers(dev, &cai, cbs);
      f.upload = cbs[0];
      f.draw = cbs[1];
      f.screen = cbs[2];
      auto fci = Make<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
      vkCreateFence(dev, &fci, nullptr, &f.fence);
      vkCreateFence(dev, &fci, nullptr, &f.workFence);
      if (vk.timestampBits && vk.properties.limits.timestampPeriod > 0.0f) {
        auto qci = Make<VkQueryPoolCreateInfo>(VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO);
        qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qci.queryCount = 2;
        if (vkCreateQueryPool(dev, &qci, nullptr, &f.gpuTime) != VK_SUCCESS)
          f.gpuTime = VK_NULL_HANDLE;
      }
    }
    for (VkSemaphore &s : acquireSem) {
      auto sem = Make<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
      vkCreateSemaphore(dev, &sem, nullptr, &s);
    }
    linearClamp = PlainSampler(true);
    nearestClamp = PlainSampler(false);
    // the fixed shaders: the copy (the EFB into a copy), the display (row 0 at the top here: no flip)
    std::string presentFs = fixed::kPresentFs;
    const std::string flip = "rows.x + (1.0 - vUv.y) * rows.y";
    const std::size_t at = presentFs.find(flip);
    if (at != std::string::npos)
      presentFs.replace(at, flip.size(), "rows.x + vUv.y * rows.y");
    const VkColorComponentFlags all = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                                      VK_COLOR_COMPONENT_A_BIT;
    if (samples > 1) {
      VkFixedLayout l;
      l.samplers = {"src"};
      if (!depthResolvePass ||
          !MakeFixed(depthResolve, kDepthResolveVs, kDepthResolveFs, depthResolvePass, 0, true, error, true, &l))
        return false;
    }
    if (!MakeFixed(copy, fixed::kQuadVs, fixed::kCopyFs, copyPass, all, false, error) ||
        !MakeFixed(present, fixed::kQuadVs, presentFs, screenPass, all, false, error) ||
        !MakeFixed(palette, fixed::kQuadVs, fixed::kPaletteFs, copyPass, all, false, error))
      return false;
    ready = true;
    if (!MakeEfb(error))
      return false;
    // the white stand-in texture
    const std::uint8_t white[4] = {255, 255, 255, 255};
    whiteTex = BeginTexture(1, 1, 1);
    TextureLevel(whiteTex, 0, 1, 1, white);
    EndTexture(whiteTex, 1);
    for (auto &b : bound)
      b.id = whiteTex;
    return true;
  }
  // the EFB: colour and depth at the scale, cleared to black and the far depth
  bool MakeEfb(std::string *error) {
    const unsigned w = static_cast<unsigned>(Lo(kEfbWidth)), hh = static_cast<unsigned>(Lo(kEfbHeight));
    if (!MakeImage(efbColor, w, hh, 1, VK_FORMAT_R8G8B8A8_UNORM,
                   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                       VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT) ||
        !MakeImage(efbDepth, w, hh, 1, depthFormat,
                   VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                   depthFormat == VK_FORMAT_D24_UNORM_S8_UINT ? VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT
                                                              : VK_IMAGE_ASPECT_DEPTH_BIT)) {
      *error = "the EFB's images";
      return false;
    }
    if (samples > 1) {
      const auto n = static_cast<VkSampleCountFlagBits>(samples);
      if (!MakeImage(efbMsColor, w, hh, 1, VK_FORMAT_R8G8B8A8_UNORM,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, n) ||
          !MakeImage(efbMsDepth, w, hh, 1, depthFormat,
                     VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                         VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                     efbDepth.aspect, n)) {
        *error = "the EFB's multisampled images";
        return false;
      }
      efbFb = MakeFb(efbPass, {efbMsColor.view, efbMsDepth.attach ? efbMsDepth.attach : efbMsDepth.view, efbColor.view},
                     w, hh);
      depthResolveFb = MakeFb(depthResolvePass, {efbDepth.attach ? efbDepth.attach : efbDepth.view}, w, hh);
    } else {
      efbFb = MakeFb(efbPass, {efbColor.view, efbDepth.attach ? efbDepth.attach : efbDepth.view}, w, hh);
    }
    Begin();
    VkCommandBuffer cb = F().draw;
    const VkClearColorValue clearColor{{0.0f, 0.0f, 0.0f, 0.0f}};
    const VkClearDepthStencilValue clearDepth{1.0f, 0};
    const VkImageSubresourceRange cr{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}, dr{efbDepth.aspect, 0, 1, 0, 1};
    for (Image *c : {&efbColor, &efbMsColor})
      if (c->image) {
        Transition(cb, *c, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vkCmdClearColorImage(cb, c->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clearColor, 1, &cr);
      }
    for (Image *d : {&efbDepth, &efbMsDepth})
      if (d->image) {
        Transition(cb, *d, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vkCmdClearDepthStencilImage(cb, d->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clearDepth, 1, &dr);
      }
    depthResolved = true;
    return true;
  }
  // `img` (a copy's or the XFB's, `cw` x `ch` in EFB pixels) as an image of this renderer's scale with the old
  // picture drawn over it scaled (GL: glBlitFramebuffer, linear); recorded in this frame, the old image to its trash
  bool Rescaled(Image &img, unsigned cw, unsigned ch) {
    Image made;
    const unsigned w = static_cast<unsigned>(Hi(static_cast<int>(cw))), h = static_cast<unsigned>(Hi(static_cast<int>(ch)));
    if (!img.image || !MakeImage(made, w, h, 1, VK_FORMAT_R8G8B8A8_UNORM,
                                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                 VK_IMAGE_ASPECT_COLOR_BIT)) {
      Destroy(made);
      return false;
    }
    Begin();
    EndPass();
    VkCommandBuffer cb = F().draw;
    Transition(cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    Transition(cb, made, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageBlit b{};
    b.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    b.dstSubresource = b.srcSubresource;
    b.srcOffsets[1] = {static_cast<std::int32_t>(img.width), static_cast<std::int32_t>(img.height), 1};
    b.dstOffsets[1] = {static_cast<std::int32_t>(w), static_cast<std::int32_t>(h), 1};
    vkCmdBlitImage(cb, img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, made.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   1, &b, VK_FILTER_LINEAR);
    Transition(cb, made, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    Trash(img);
    img = made;
    return true;
  }
  // a step of "Dynamic" or a new scale while the game runs (GL's RescaleHalves): the EFB anew at the new size and
  // cleared, the XFB and the EFB copies scaled over (an effect that reads the picture before, a copy the game made
  // once at a room's start), the in-between pictures' own copies gone
  void RescaleHalves(int h) override {
    FlushClear();  // (on the EFB of the old size, as before)
    h = std::max(2, h);
    if (!ready || h == halves)
      return;
    stats.rescales++;
    Begin();
    EndPass();
    halves = h;
    for (Image *img : {&efbColor, &efbDepth, &efbMsColor, &efbMsDepth})
      Trash(*img);
    for (Image *img : {&blurImg, &halfImg})
      Trash(*img);
    for (VkFramebuffer *fbp : {&efbFb, &depthResolveFb, &efbColorFb})
      if (*fbp) {
        const VkDevice d = dev;
        const VkFramebuffer fb = *fbp;
        F().trash.push_back([d, fb]() { vkDestroyFramebuffer(d, fb, nullptr); });
        *fbp = VK_NULL_HANDLE;
      }
    std::string error;
    if (!MakeEfb(&error))
      GXLOG("Vulkan: the EFB at %d/2: %s", h, error.c_str());
    if (Image *x = ImageOf(xfbId))
      Rescaled(*x, xfbWidth, xfbHeight);
    // the filters' pictures stay shown until the next display copy makes them anew at the new size (FilterImage):
    // dropped here, the screen showed the plain XFB for the refreshes in between, without the CRT's curved glass
    // and its black border, the colour filter or the PSone look (the project owner's Retroid 11.11.2026, "CRT:
    // strong": a short white flash all round at each step of "Dynamic", 3x <-> 3.5x every few seconds). GL kept
    // the CRT's pictures already. Only the PSone filter's hold starts anew (its picture before is of the old size)
    psxPrevValid = false;
    for (auto &c : copies)
      if (Image *img = ImageOf(c.second.id))
        Rescaled(*img, c.second.width, c.second.height);
    // (the copies read through a palette have the copy's size in EFB pixels, at every scale)
    for (auto &c : interpCopies)
      DeleteTexture(c.second.id);
    interpCopies.clear();
    stateValid = false;
    ResetBound();
  }
  // new picture options made a new renderer (core_mode.cpp): this one's EFB copies go over to it on the shared
  // device, at its scale (GL: HandOverCopies); a copy the game made once (a room's start) is read on
  void HandOverCopies(GxCore &to) override {
    if (to.api != GxApi::kVulkan)
      return;
    VkRenderer &n = static_cast<VkRenderer &>(to);
    if (&n == this || copies.empty() || !n.ready || n.dev != dev)
      return;
    unsigned moved = 0;
    for (auto &c : copies) {
      Copy copy = c.second;
      if (!ImageOf(copy.id) || n.copies.count(c.first))
        continue;
      std::unique_ptr<Image> img = std::move(images[copy.id - 1]);
      freeIds.push_back(copy.id);
      if (halves != n.halves)
        n.Rescaled(*img, copy.width, copy.height);
      copy.id = n.NewId(std::move(img));
      copy.serial = ++n.copySerial;
      n.copies[c.first] = copy;
      c.second.id = 0;  // the new renderer's now: this one's Release leaves it
      moved++;
    }
    copies.clear();
    n.stats.handedCopies += moved;
  }
  bool TiledMsaa() const override { return false; }
  std::string ApiInfo() const override { return dev ? vk.Describe() : "Vulkan (not started)"; }
  bool BaseVertex() const override { return true; }
  // the caches on disk (E8): the SPIR-V store, the driver's pipeline cache of the last run, the rooms' lists
  bool SetProgramCache(const std::string &folder) override {
    programCache.clear();
    if (folder.empty() || !dev)
      return false;
    programCache = folder;
    Spirv().Open(folder + "/vk-spirv.bin");
    pipelineFile = folder + "/vk-pipelines.bin";
    pipelinesSavedAt = std::chrono::steady_clock::now();
    if (!shared->diskMerged && pipelineCache) {
      shared->diskMerged = true;
      std::vector<char> data = ReadFileBytes(pipelineFile, kPipelineFileMost);
      const char *why = nullptr;
      if (!data.empty() && !PipelineCacheFits(data, vk.properties, &why)) {
        GXLOG("Vulkan caches: the driver's pipeline cache of the last run (%zu KB) left out: %s", data.size() / 1024,
              why);
        data.clear();
      }
      if (!data.empty()) {
        auto cci = Make<VkPipelineCacheCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO);
        cci.initialDataSize = data.size();
        cci.pInitialData = data.data();
        VkPipelineCache last = VK_NULL_HANDLE;
        // (the driver takes it only when it is its own: another device or driver gives an empty cache)
        if (vkCreatePipelineCache(dev, &cci, nullptr, &last) == VK_SUCCESS) {
          vkMergePipelineCaches(dev, pipelineCache, 1, &last);
          vkDestroyPipelineCache(dev, last, nullptr);
        }
      }
      GXLOG("Vulkan caches: %zu shaders' SPIR-V, the driver's pipeline cache %zu KB from the last run",
            Spirv().Count(), data.size() / 1024);
    }
    return true;
  }
  // the room's programs and then its pipelines, made before their first draw a few milliseconds at a time (as GL's
  // Prewarm; the programs' SPIR-V comes from the store when a run before compiled it)
  bool Prewarm(double budgetMs) override {
    mergeWanted.clear();  // (merged draws make their programs at their first draw under Vulkan)
    aheadWantRoom.store(room);  // AheadThread: this room's pipelines of the app's list first
    if (programCache.empty() || !ready || room == ~0u)
      return false;
    const auto start = std::chrono::steady_clock::now();
    double ms = 0.0;
    bool made = false;
    auto spent = [&] {
      ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
      return made && ms >= budgetMs;
    };
    if (room != pipesRoom)
      SwitchPipesRoom();
    if (!aheadRead)
      ReadAhead();
    const std::uint32_t centroid = options.centroid && samples > 1 ? 1 : 0;
    while (aheadNext < ahead.size() && !spent()) {
      AheadKey &a = ahead[aheadNext++];
      // another MSAA setting, the PSone demake's keys (bit 1) while it is off, or made already (until 0.99.5 the whole
      // field against bit 0: with the PSone demake on its keys were never made ahead; found by the Vulkan session)
      if ((a.key.centroid & 1) != centroid || ((a.key.centroid & 2) && !psxOn) ||
          programs.count(CanonicalShaderKey(a.key)))
        continue;
      if (ProgramFor(a.key)) {
        stats.programsAhead++;
        aheadPrograms++;
      }
      made = true;
    }
    while (aheadNext >= ahead.size() && pipesNext < pipesAhead.size() && !spent()) {
      PipeRecord &r = pipesAhead[pipesNext++];
      if (r.k.merged || (r.key.centroid & 1) != centroid || ((r.key.centroid & 2) && !psxOn))
        continue;
      Program *p = ProgramFor(r.key);
      if (!p)
        continue;
      PipeKey k = r.k;
      k.program = p;
      if (pipelines.count(k))
        continue;
      MakePipeline(k);
      aheadPipes++;
      made = true;
    }
    aheadSpentMs += ms;
    const bool more = aheadNext < ahead.size() || pipesNext < pipesAhead.size();
    if (!more && !aheadLogged && (aheadPrograms || aheadPipes)) {
      aheadLogged = true;
      GXLOG("Vulkan ahead of their first draw in r%03x: %u programs, %u pipelines, %.0f ms in all", room,
            aheadPrograms, aheadPipes, aheadSpentMs);
    }
    return more;
  }
  // ---- the timing line (TimingLine, the log every 300 chunks) ----
  struct Timing {
    double acquireMs = 0, fenceMs = 0, submitMs = 0, presentMs = 0, compileMs = 0, pipelineMs = 0, pipelineMax = 0;
    unsigned presents = 0, compiled = 0, spirvFound = 0, pipelines = 0, pipelinesAnew = 0, swapchains = 0;
    unsigned efbPasses = 0, efbParts = 0, efbWidened = 0;  // BeginEfbArea
    // "Save bandwidth": clears kept (DeferClear), of them begun with the next pass (no load, no pass of their own)
    unsigned clearsKept = 0, clearsFolded = 0;
    double efbPartShare = 0;
    // 0.99.9: EFB copies (CopyPass), the GPU time of the frames' work (timestamps, ReadGpuTime)
    unsigned copies = 0, gpuMeasured = 0, gpuSubmits = 0;  // (submissions with timestamps, of them read)
    double gpuMs = 0;
    unsigned depthOut = 0;  // 1.2.6: draws with the fragment shader that writes its own depth (lrzSafe)
  } timing;
  std::string TimingLine() override {
    Timing &t = timing;
    const double n = std::max(1u, t.presents);
    // the GPU's time for a picture's work (its EFB passes and copies, not the screen's commands), from timestamps
    char gpuText[80];
    if (!vk.timestampBits)
      std::snprintf(gpuText, sizeof(gpuText), "not measured (no timestamps)");
    else
      // (a frame's time is read when the frame comes round again: the few still out count as the read ones' mean)
      std::snprintf(gpuText, sizeof(gpuText), "%.2f ms a picture (%u of %u submissions measured)",
                    t.gpuMeasured ? t.gpuMs / t.gpuMeasured * std::max(t.gpuSubmits, t.gpuMeasured) / n : 0.0,
                    t.gpuMeasured, t.gpuSubmits);
    char line[1200];
    std::snprintf(line, sizeof(line),
                  "Vulkan per picture: acquire %.2f ms, waits for the GPU %.2f ms, submit %.2f ms, present %.2f ms "
                  "(%u pictures); %u shaders compiled (%.0f ms), %u from the SPIR-V store (%zu kept); %u pipelines "
                  "made (%.0f ms, the longest %.1f ms; %u of them anew, not from the driver's cache); %u swapchains "
                  "made; images %.0f of %.0f MB; %u of the app's list made ahead so far; EFB passes %.1f, of them "
                  "%.1f on a part (%.0f %% of the EFB on average, %u widened); save bandwidth %s: %.1f clears "
                  "folded into the next pass (of %.1f); EFB copy passes %.1f; GPU work %s; passes %s; see-through "
                  "draws with their own depth %.1f",
                  t.acquireMs / n, t.fenceMs / n, t.submitMs / n, t.presentMs / n, t.presents, t.compiled,
                  t.compileMs, t.spirvFound, Spirv().Count(), t.pipelines, t.pipelineMs, t.pipelineMax, t.pipelinesAnew,
                  swapMade - t.swapchains, heap.Used() / 1048576.0, heap.Reserved() / 1048576.0, aheadMade.load(),
                  t.efbPasses / n, t.efbParts / n, t.efbParts ? 100.0 * t.efbPartShare / t.efbParts : 0.0,
                  t.efbWidened, !bwSave ? "off" : samples > 1 ? "on (not with MSAA)" : "on", t.clearsFolded / n,
                  t.clearsKept / n, t.copies / n, gpuText,
                  VertexWait() ? "wait for the vertex stage (as 0.99.8)" : "overlap (0.99.9)", t.depthOut / n);
    const unsigned made = swapMade;
    t = Timing();
    t.swapchains = made;
    return line;
  }
  void WaitFence(VkFence fence) {
    const auto t0 = std::chrono::steady_clock::now();
    vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX);
    timing.fenceMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  }
  void ApplyTestEnvironment() override {
    const char *tv = getenv("RE4_GX_TV_FILTER");
    tvFilter = tv && *tv == '1';
    const char *psx = getenv("RE4_GX_PSX");
    psxOn = psx && *psx == '1';
    const char *flares = getenv("RE4_GX_FLARES");
    flaresOn = flares && *flares == '1';
    const char *halos = getenv("RE4_GX_FLARE_HALOS");
    flareHalos = !(halos && *halos == '0');
    const char *bloom = getenv("RE4_GX_BLOOM");
    if (bloom && (*bloom == '1' || *bloom == '2'))
      bloomLevel = *bloom - '0';
    // "Save bandwidth (Vulkan)" (the PC check: the pictures with it and without)
    const char *bw = getenv("RE4_GX_BANDWIDTH");
    bwSave = bw && (*bw == '1' || !std::strcmp(bw, "log"));
  }
  void Release() override {
    StopAhead();  // (before anything it uses goes)
    JoinSave();
    if (!dev)
      return;  // (the shared device goes with the last renderer)
    if (recording)
      Submit(true, false);
    vkDeviceWaitIdle(dev);
    DropSwapchain(true);
#ifdef __ANDROID__
    if (window)
      ANativeWindow_release(static_cast<ANativeWindow *>(window));
#endif
    window = nullptr;
    if (swapPass)
      vkDestroyRenderPass(dev, swapPass, nullptr);
    swapPass = VK_NULL_HANDLE;
    FreeFixed(swapPresent);
    FreeFixed(edgeSwapFx);
    FreeOverlay(true);
    for (VkSemaphore &s : acquireSem) {
      if (s)
        vkDestroySemaphore(dev, s, nullptr);
      s = VK_NULL_HANDLE;
    }
    if (roomDirty)
      SaveRoom();
    if (roomPipesDirty)
      SaveRoomPipes();
    SavePipelines(true);
    for (Frame &f : frames) {
      for (auto &t : f.trash)
        t();
      f.trash.clear();
      for (std::vector<Block> *list : {&f.uniform, &f.vertex, &f.staging})
        for (Block &b : *list)
          FreeBuffer(b);
      for (VkDescriptorPool p : f.pools)
        vkDestroyDescriptorPool(dev, p, nullptr);
      if (f.fence)
        vkDestroyFence(dev, f.fence, nullptr);
      if (f.workFence)
        vkDestroyFence(dev, f.workFence, nullptr);
      if (f.gpuTime)
        vkDestroyQueryPool(dev, f.gpuTime, nullptr);
      if (f.cmdPool)
        vkDestroyCommandPool(dev, f.cmdPool, nullptr);
      f = Frame();
    }
    FreeBuffer(readback);
    Destroy(screen);
    for (auto &img : images)
      if (img)
        Destroy(*img);
    images.clear();
    freeIds.clear();
    textures.clear();
    copies.clear();
    paletted.clear();
    interpCopies.clear();
    Destroy(efbColor);
    Destroy(efbDepth);
    Destroy(efbMsColor);
    Destroy(efbMsDepth);
    if (efbFb)
      vkDestroyFramebuffer(dev, efbFb, nullptr);
    efbFb = VK_NULL_HANDLE;
    if (depthResolveFb)
      vkDestroyFramebuffer(dev, depthResolveFb, nullptr);
    depthResolveFb = VK_NULL_HANDLE;
    FreeFixed(depthResolve);
    for (Image *img : {&fxaaImg, &sharpImg, &psxImg, &psxPrevImg, &colourImg, &crtLineImg, &crtGlowImg, &upImg[0],
                       &upImg[1], &edgeImg})
      Destroy(*img);
    for (Fixed &f : upFx)
      FreeFixed(f);
    for (Fixed *f : {&edgeSmallFx, &edgeShotFx})
      FreeFixed(*f);
    for (Fixed *f : {&colourFx, &crtLineFx, &crtGlowFx, &crtShotFx, &crtSwapFx})
      FreeFixed(*f);
    colourShown = crtReady = false;
    for (Fixed *f : {&fxaaFx, &sharpFx, &psxFx, &flareVisFx, &flareFx, &focusFx, &blurFx, &halfFx, &mixFx, &dofBackFx})
      FreeFixed(*f);
    for (Fixed *f : {&bloomKeyFx, &bloomPickFx, &bloomBlurFx, &bloomAddFx})
      FreeFixed(*f);
    ShadowRelease();
    for (Image &b : bloomImg)
      Destroy(b);
    Destroy(bloomKeyImg);
    for (Image &v : flareVis)
      Destroy(v);
    for (Image *img : {&focusImg[0], &focusImg[1], &blurImg, &halfImg})
      Destroy(*img);
    if (efbColorFb)
      vkDestroyFramebuffer(dev, efbColorFb, nullptr);
    efbColorFb = VK_NULL_HANDLE;
    flareVisCur = 0;
    fxaaShown = sharpShown = psxShown = psxPrevValid = false;
    for (auto &p : pipelines)
      if (p.second)
        vkDestroyPipeline(dev, p.second, nullptr);
    pipelines.clear();
    for (auto &p : programs) {
      for (VkShaderModule m : {p.second.vs, p.second.fs, p.second.merged, p.second.fsDepth})
        if (m)
          vkDestroyShaderModule(dev, m, nullptr);
    }
    programs.clear();
    for (auto &s : samplers)
      vkDestroySampler(dev, s.second, nullptr);
    samplers.clear();
    for (VkSampler s : {linearClamp, nearestClamp})
      if (s)
        vkDestroySampler(dev, s, nullptr);
    FreeFixed(copy);
    FreeFixed(present);
    FreeFixed(palette);
    FreeFixed(peek);
    Destroy(peekImage);
    for (PeekSlot &s : peekSlot) {
      FreeBuffer(s.buffer);
      s.serial = 0;
    }
    peekReady = false;
    for (Fixed &f : clearFixed)
      FreeFixed(f);
    pipelineCache = VK_NULL_HANDLE;  // (the shared device's)
    if (uboPool)
      vkDestroyDescriptorPool(dev, uboPool, nullptr);
    if (gxLayout)
      vkDestroyPipelineLayout(dev, gxLayout, nullptr);
    for (VkDescriptorSetLayout l : {uboLayout, texLayout})
      if (l)
        vkDestroyDescriptorSetLayout(dev, l, nullptr);
    for (VkRenderPass p : {efbPass, copyPass, screenPass, depthResolvePass, efbColorPass})
      if (p)
        vkDestroyRenderPass(dev, p, nullptr);
    for (VkRenderPass &p : efbVariants) {
      if (p)
        vkDestroyRenderPass(dev, p, nullptr);
      p = VK_NULL_HANDLE;
    }
    efbPass = copyPass = screenPass = depthResolvePass = efbColorPass = VK_NULL_HANDLE;
    const unsigned errors = vk.validationErrors.load(), warnings = vk.validationWarnings.load();
    if (vk.validation)
      GXLOG("Vulkan validation: %u errors, %u warnings", errors, warnings);
    if (samples > 1)
      GXLOG("Vulkan MSAA: %d samples, the depth resolved %u times", samples, depthResolveCount);
    dev = VK_NULL_HANDLE;
    ready = false;
  }
};

std::unique_ptr<GxCore> MakeVkCore() { return std::unique_ptr<GxCore>(new VkRenderer()); }

} // namespace re4gx
