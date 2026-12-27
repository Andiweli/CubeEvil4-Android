// The OUYA app's native side (stage O3 of port/docs/ouya-machbarkeit.md; decisions of the project
// owner, 22.10.2026: an app of its own, Android 4.1, ARM32, the game core always in a process of its
// own). OuyaActivity gives the surface, the display's frames and the controller; this side starts the
// core process (runtime/core_ipc_client.cpp, libre4_coreproc.so in the app's library folder), draws its
// GX chunks with the GLES 2 renderer (gx_gl2.cpp) in the light version's settings and plays its sound
// through OpenSL ES.
//
// The light version (port/docs/ouya-machbarkeit.md, "Leichte OUYA-Fassung"): the core's part as the
// environment the core process inherits (kCoreSettings), the renderer's as options. A file
// <data>/settings.txt with lines NAME=VALUE (RE4_* only) sets more or overrides them (tests).
//
// A renderer slower than the game does not slow the game down: a thread of its own takes each chunk the
// core finishes at once (it stays in its slot of the shared memory, 8 of them, until run; with 3 the
// core process waited for the renderer, 22 ms a picture in r100, 07.11.2026), and of the chunks taken
// since the last frame of the display the older ones run as state only (GxRenderer::Skip), the newest
// is drawn.
#include "gx_gl2.h"
#include "gx_gl2_shader.h"
#include "re4_core.h"
#include "re4_core_client.h"
#include "re4_cpu_info.h"
#include "re4_gx_frame.h"
#include "minimap_view.h"

#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>
#include <android/log.h>
#include <jni.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/resource.h>
#include <unistd.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "RE4OUYA", __VA_ARGS__)

namespace {

// (the Potato switches and the view distance come from the menu's settings, nativeSettings)
const char *const kCoreSettings[][2] = {
    // the GX decoder on a thread of its own (runtime/gx_thread.cpp): r100 took the game's thread 42 ms a
    // frame, 41 % of it the decoder (07.11.2026)
    {"RE4_GX_THREAD", "1"},
    // only the player's model in the state snapshot (1.2.0-OUYA: the minimap's place and facing; before, none), since
    // 1.3.8-OUYA also the living enemies' (the minimap's "Enemies", RE4_CORE_MODEL_ENEMY); no scenery
    {"RE4_BRIDGE_MODELS", "minimap"},
    // no difficulty "Berserker" in the title menu (the project owner, 29.11.2026: not for the OUYA; it brings more
    // enemies, runtime/berserker.cpp)
    {"RE4_BERSERKER", "0"},
    {"RE4_GX_COMPACT", "1"},              // the compact vertex, read by the renderer as it is
    {"RE4_GX_TEXTURE_CHECK", "sampled"},  // textures checked by samples from frame to frame
    // the textures the renderer keeps decoded: a movie brings 1.4 MB a picture, the main app's 256 MB
    // filled the OUYA's memory (its film stuttered, 07.11.2026)
    {"RE4_GX_TEXTURE_BUDGET_MB", "64"},
    {"RE4_DEBUG_HUD", "0"},               // none of the debug build's displays
    {"RE4_ROOM_MENU", "0"},               // "New Game" without the debug build's room menu
    // the GPU's fog dense at the far plane at every shorter view distance (35 to 75 %), as the OUYA branch's
    // patch 0901 did since 14.11.2026; the main app's 1.0.0 does it only below 50 % (runtime/view_distance.cpp)
    {"RE4_VIEW_DENSE", "2"},
};

std::mutex gLock;
std::string gProblem;  // why the game does not run ("" while it does or before the start)
bool gStarted = false;
std::atomic<bool> gRunning{false};
std::unique_ptr<re4gx2::GxRenderer> gRenderer;
int gWidth = 0, gHeight = 0;
unsigned gFrames = 0, gChunks = 0, gSkipped = 0, gWaited = 0;
long long gRunMicros = 0, gRunMax = 0;  // the renderer's time for the chunks of the 10 s, the longest frame

// Chunks without draws (re4ipc_set_drawless, RE4_GX_CHUNK_DRAWLESS; 07.11.2026: the core converted every
// picture of r100, the renderer showed about one in three): the renderer tells the core how many it can
// show (from its time for a shown chunk), the core leaves the draws of the others out. Off for a while
// after a key that may open a screen of the game (its picture behind is a copy the game keeps) and when
// a later chunk read a copy a chunk without draws should have made (the check: CopiesReadLater).
// Since 14.11.2026 (OUYA improvement 1, wish of the project owner) no hold after the keys any more: the core keeps
// every chunk's draws from the game's request for a sub screen on (STA_SSCRN_REQUEST, core_bridge.cpp); before,
// 0.8 s after START, Y, X, Z or A without aiming the GPU drew every picture (50-65 ms each in the village), also
// after doors and items that open no screen. The keys are only counted (the log), the copy check's hold stays.
std::atomic<unsigned> gScreenKeys{0};          // presses of those keys (the log)
std::atomic<long long> gDrawlessHoldUntil{0};  // ms (NowMs): unused since then (0)
long long gViolationHeldMs = 0;                // time held after failed copy checks (the log)
long long gViolationHoldUntil = 0;             // GL thread
int gDrawlessSent = 0, gDrawlessWant = 0;      // what the core was told, what the renderer's times ask
long long gShowMicros = 0;                     // the time of the shown chunks since the last choice
unsigned gShowCount = 0, gDrawlessRun = 0, gViolations = 0, gDrawlessBehind = 0;
long long gChoiceAt = 0;
re4gx2::GxStats gStatsBefore;           // the renderer's counters at the last log line

// The menu's settings (OuyaMenu.Settings, nativeSettings): the renderer's (a new renderer when they
// change, on the GL thread) and the core's (the environment before its start, then messages)
std::atomic<int> gWantEighths{6};
std::atomic<bool> gWantFastTev{true};
std::atomic<int> gBloodMist{0};  // (1.3.0-OUYA) the menu's Blood Mist: 0 off, 1 light, 2 strong (SetFogTint)
std::atomic<bool> gWantSimpleLight{true};  // GxOptions::levelLight (the menu's "Detailed lighting" off)
bool gHaveSimpleLight = true;              // GL thread: the renderer's
// (test version 1.3.9-OUYA-tex1) "Compressed textures": GxOptions::dxt, off by default; gNoDxt: the renderer found no
// S3TC (the menu greys the switch out)
std::atomic<bool> gWantDxt{false}, gNoDxt{false};
bool gHaveDxt = false;  // GL thread: the renderer's
std::atomic<bool> gFrameSkip{true};  // older pictures left out while the renderer lags (off: each drawn)
// Frame skip Aggressive (master 0.99.15, merged 14.11.2026): the game itself leaves out a picture while it
// falls behind (runtime/cpu_skip.cpp, patch 0227): its Trans and Render, the processor's time the OUYA lacks
std::atomic<bool> gCpuSkip{false};
std::atomic<bool> gGentleQte{true};  // "Gentler QTEs (Professional)", runtime/qte_touch.cpp
unsigned gChunksSecond = 0;  // GL thread: chunks taken since the last choice (fewer while the game leaves some out)
int gViewPercent = 50, gPotato = 3, gAim = 100 << 8, gCheats = 0;  // under gLock
// the cheat "Costumes · Leon's jacket" (1.0.0, patches 0235/0236; re4ipc_set_leon_jacket), under gLock
bool gLeonJacket = false;
bool gSkipIntro = false;
// 1.2.5-OUYA: the AUDIO page (music | effects << 8, percent), the aim sight (re4_core_set_laser_colour: bits 4..7; the
// laser visibility of 1.3.6-OUYA bits 8..11, patch 0284), the
// cheat "Neck break (HUNK)"; sent at the start and on each change
int gVolume = 100 | 100 << 8, gLaser = 0;
bool gNeckBreak = false;  // "Skip intro" (1.1.0, patch 0242): RE4_SKIP_INTRO at the start
// "Use performance cores" (1.0.0 for old phones with fast and slow cores, wish of the project owner, 17.11.2026; the
// main app's Force Performance): the core puts the game thread and the GX decoder on the fast cores
// (re4_core_set_fast_cores), the GL thread goes there itself (nativeFrame); the OUYA's four cores are alike
std::atomic<bool> gFastCores{false};
int gRenderFast = -1;  // GL thread: the setting the GL thread runs with (-1: none yet)
bool gWaitReset = false;  // GL thread: a new renderer draws from the next chunk that starts over

// The chunks the fetch thread took and the renderer has not run yet: in the core process's shared
// memory (8 slots, re4_core_ipc.h; until 07.11.2026 copied out, 2.5 MB a picture in r100), given
// back once run
const size_t kQueue = 6;  // chunks taken but not run yet; more: the fetch waits (the game with it)
std::mutex gQueueLock;
std::condition_variable gQueueCv;
std::deque<const Re4GxChunk *> gChunkQueue;
bool gDetach = false;  // the renderer went (a new EGL context): start over

// The fetch thread: every chunk the core finishes, at once
void Fetch() {
  for (;;) {
    {
      std::unique_lock<std::mutex> l(gQueueLock);
      if (gDetach) {
        for (const Re4GxChunk *c : gChunkQueue)
          re4ipc_gx_release(c);
        gChunkQueue.clear();
        re4ipc_gx_detach();  // the next chunk starts over (a full state for the new renderer)
        gDetach = false;
      }
      // without frame skip only two ahead: the game waits for the renderer instead of running ahead
      if (gChunkQueue.size() >= (gFrameSkip ? kQueue : 2)) {
        gWaited++;
        gQueueCv.wait_for(l, std::chrono::milliseconds(20));
        continue;
      }
    }
    const Re4GxChunk *c = re4ipc_gx_acquire();
    if (!c) {
      usleep(2000);
      continue;
    }
    std::lock_guard<std::mutex> l(gQueueLock);
    gChunkQueue.push_back(c);
  }
}
long long gLogAt = 0;

long long NowMs() {
  timespec t{};
  clock_gettime(CLOCK_MONOTONIC, &t);
  return static_cast<long long>(t.tv_sec) * 1000 + t.tv_nsec / 1000000;
}

long long NowMicros() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}

std::string Text(JNIEnv *env, jstring s) {
  const char *c = env->GetStringUTFChars(s, nullptr);
  std::string out = c ? c : "";
  env->ReleaseStringUTFChars(s, c);
  return out;
}

// <data>/settings.txt: NAME=VALUE per line, RE4_* only
void ReadSettings(const std::string &data) {
  FILE *f = fopen((data + "/settings.txt").c_str(), "r");
  if (!f)
    return;
  char line[256];
  while (fgets(line, sizeof(line), f)) {
    line[strcspn(line, "\r\n")] = 0;
    char *eq = strchr(line, '=');
    if (!eq || strncmp(line, "RE4_", 4) != 0)
      continue;
    *eq = 0;
    setenv(line, eq + 1, 1);
    LOG("setting %s=%s", line, eq + 1);
  }
  fclose(f);
}

// --- sound: OpenSL ES, 32 kHz stereo as the core gives it --------------------------------------
const int kSoundFrames = 1024;  // 32 ms
const int kSoundBuffers = 3;
int16_t gSound[kSoundBuffers][kSoundFrames * 2];
int gSoundNext = 0;
SLObjectItf gEngineObject = nullptr, gMixObject = nullptr, gPlayerObject = nullptr;
SLPlayItf gPlay = nullptr;
SLAndroidSimpleBufferQueueItf gQueue = nullptr;

void SoundCallback(SLAndroidSimpleBufferQueueItf queue, void *) {
  int16_t *buffer = gSound[gSoundNext];
  gSoundNext = (gSoundNext + 1) % kSoundBuffers;
  if (gRunning)
    re4ipc_audio(buffer, kSoundFrames);
  else
    memset(buffer, 0, sizeof(gSound[0]));
  (*queue)->Enqueue(queue, buffer, sizeof(gSound[0]));
}

bool StartSound() {
  SLEngineItf engine;
  if (slCreateEngine(&gEngineObject, 0, nullptr, 0, nullptr, nullptr) != SL_RESULT_SUCCESS ||
      (*gEngineObject)->Realize(gEngineObject, SL_BOOLEAN_FALSE) != SL_RESULT_SUCCESS ||
      (*gEngineObject)->GetInterface(gEngineObject, SL_IID_ENGINE, &engine) != SL_RESULT_SUCCESS)
    return false;
  if ((*engine)->CreateOutputMix(engine, &gMixObject, 0, nullptr, nullptr) != SL_RESULT_SUCCESS ||
      (*gMixObject)->Realize(gMixObject, SL_BOOLEAN_FALSE) != SL_RESULT_SUCCESS)
    return false;
  SLDataLocator_AndroidSimpleBufferQueue queueLocator = {SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE, kSoundBuffers};
  SLDataFormat_PCM format = {SL_DATAFORMAT_PCM,           2,
                             SL_SAMPLINGRATE_32,          SL_PCMSAMPLEFORMAT_FIXED_16,
                             SL_PCMSAMPLEFORMAT_FIXED_16, SL_SPEAKER_FRONT_LEFT | SL_SPEAKER_FRONT_RIGHT,
                             SL_BYTEORDER_LITTLEENDIAN};
  SLDataSource source = {&queueLocator, &format};
  SLDataLocator_OutputMix mixLocator = {SL_DATALOCATOR_OUTPUTMIX, gMixObject};
  SLDataSink sink = {&mixLocator, nullptr};
  const SLInterfaceID ids[1] = {SL_IID_ANDROIDSIMPLEBUFFERQUEUE};
  const SLboolean required[1] = {SL_BOOLEAN_TRUE};
  if ((*engine)->CreateAudioPlayer(engine, &gPlayerObject, &source, &sink, 1, ids, required) != SL_RESULT_SUCCESS ||
      (*gPlayerObject)->Realize(gPlayerObject, SL_BOOLEAN_FALSE) != SL_RESULT_SUCCESS ||
      (*gPlayerObject)->GetInterface(gPlayerObject, SL_IID_PLAY, &gPlay) != SL_RESULT_SUCCESS ||
      (*gPlayerObject)->GetInterface(gPlayerObject, SL_IID_ANDROIDSIMPLEBUFFERQUEUE, &gQueue) != SL_RESULT_SUCCESS)
    return false;
  (*gQueue)->RegisterCallback(gQueue, SoundCallback, nullptr);
  for (int i = 0; i < kSoundBuffers - 1; i++)
    SoundCallback(gQueue, nullptr);
  return (*gPlay)->SetPlayState(gPlay, SL_PLAYSTATE_PLAYING) == SL_RESULT_SUCCESS;
}

// --- shaders built ahead (OUYA improvement 2, wish of the project owner, 14.11.2026) -----------------------------
// A Tegra 3 links a shader in 120-300 ms and keeps no program binaries: the first picture of an area needed 27-46
// new ones, 2-4 s of stalling. The keys the renderer built go into <data>/shaders-gles2.keys (every 10 s when there
// are new ones); at the next start a thread of its own builds them on a second context that shares its objects with
// the renderer's (a 1x1 pbuffer, a lower priority), during the logos, the title and the loads, and the display
// frames hand them to the renderer (GxRenderer::Adopt). A key the renderer needed before stays its own build.
namespace ahead {
const char kMagic[8] = {'R', 'E', '4', 'S', 'K', 'E', 'Y', '1'};
const size_t kMaxKeys = 3000;
std::mutex gFileLock;
std::string gFile;                       // set by nativeStart (the game's data folder)
std::vector<re4gx2::ShaderKey> gFileKeys; // GL thread: the file's keys (read once), then what was written
bool gFileRead = false;
std::mutex gDoneLock;
std::vector<std::pair<re4gx2::ShaderKey, GLuint>> gDone;  // built, not yet adopted; the context's generation:
int gDoneGeneration = 0;
std::atomic<int> gGeneration{0};        // a new GL context (nativeSurfaceCreated): older builds are lost
std::atomic<bool> gRunning{false};      // a thread builds
// GL thread: the renderer the last thread built for, by number (MakeRenderer counts them): a renderer made anew
// after the menu changed the resolution often had the old one's address, and got no shaders ahead (log of 15.11.2026)
unsigned gRenderers = 0, gFor = 0;
unsigned gAdopted = 0, gTaken = 0;      // since the last log line: adopted, built twice (dropped)

std::string Bytes(const re4gx2::ShaderKey &k) { return std::string(reinterpret_cast<const char *>(&k), sizeof(k)); }

void Read() {
  gFileRead = true;
  std::string path;
  {
    std::lock_guard<std::mutex> l(gFileLock);
    path = gFile;
  }
  FILE *f = path.empty() ? nullptr : fopen(path.c_str(), "rb");
  if (!f)
    return;
  char magic[8];
  uint32_t size = 0, count = 0;
  if (fread(magic, 1, 8, f) == 8 && !memcmp(magic, kMagic, 8) && fread(&size, 4, 1, f) == 1 &&
      fread(&count, 4, 1, f) == 1 && size == sizeof(re4gx2::ShaderKey) && count <= kMaxKeys) {
    gFileKeys.resize(count);
    if (fread(gFileKeys.data(), sizeof(re4gx2::ShaderKey), count, f) != count)
      gFileKeys.clear();
  }
  fclose(f);
}

// GL thread, every 10 s: the renderer's new keys behind the file's
void Save() {
  if (!gRenderer || !gFileRead)
    return;
  std::string path;
  {
    std::lock_guard<std::mutex> l(gFileLock);
    path = gFile;
  }
  if (path.empty())
    return;
  std::set<std::string> have;
  for (const auto &k : gFileKeys)
    have.insert(Bytes(k));
  size_t before = gFileKeys.size();
  for (const auto &k : gRenderer->BuiltKeys())
    if (gFileKeys.size() < kMaxKeys && have.insert(Bytes(k)).second)
      gFileKeys.push_back(k);
  if (gFileKeys.size() == before)
    return;
  const std::string part = path + ".part";
  FILE *f = fopen(part.c_str(), "wb");
  if (!f)
    return;
  const uint32_t size = sizeof(re4gx2::ShaderKey), count = static_cast<uint32_t>(gFileKeys.size());
  bool ok = fwrite(kMagic, 1, 8, f) == 8 && fwrite(&size, 4, 1, f) == 1 && fwrite(&count, 4, 1, f) == 1 &&
            fwrite(gFileKeys.data(), sizeof(re4gx2::ShaderKey), count, f) == count;
  ok = fclose(f) == 0 && ok;
  if (ok && rename(part.c_str(), path.c_str()) == 0)
    LOG("shaders ahead: %u keys in %s (%zu new)", count, path.c_str(), gFileKeys.size() - before);
}

void Worker(EGLDisplay display, EGLConfig config, EGLContext share, std::vector<re4gx2::ShaderKey> keys,
            re4gx2::GxOptions options, re4gx2::GxCaps caps, int generation) {
  setpriority(PRIO_PROCESS, gettid(), 10);  // behind the game's threads and the GL thread
  const EGLint contextAttributes[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
  const EGLint pbufferAttributes[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
  EGLContext context = eglCreateContext(display, config, share, contextAttributes);
  EGLSurface surface = context != EGL_NO_CONTEXT ? eglCreatePbufferSurface(display, config, pbufferAttributes)
                                                 : EGL_NO_SURFACE;
  if (context == EGL_NO_CONTEXT || surface == EGL_NO_SURFACE ||
      !eglMakeCurrent(display, surface, surface, context)) {
    LOG("shaders ahead: no shared context (EGL error 0x%x)", eglGetError());
  } else {
    const long long start = NowMs();
    size_t built = 0, failed = 0, i = 0;
    for (; i < keys.size() && gGeneration.load() == generation; i++) {
      const GLuint id = re4gx2::GxRenderer::BuildShared(keys[i], options, caps);
      glFinish();  // complete before the renderer's context uses it
      if (!id) {
        failed++;
        continue;
      }
      built++;
      std::lock_guard<std::mutex> l(gDoneLock);
      if (gDoneGeneration != generation) {
        gDone.clear();
        gDoneGeneration = generation;
      }
      gDone.push_back(std::make_pair(keys[i], id));
    }
    LOG("shaders ahead: %zu of %zu built in %lld ms on the second context (%zu failed%s)", built, keys.size(),
        NowMs() - start, failed, i < keys.size() ? ", stopped: a new GL context" : "");
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  }
  if (surface != EGL_NO_SURFACE)
    eglDestroySurface(display, surface);
  if (context != EGL_NO_CONTEXT)
    eglDestroyContext(display, context);
  gRunning = false;
}

// GL thread, every display frame: a thread for a new renderer (once per renderer, when the file has keys of its
// colour calculation), the shaders it built handed over
void Frame() {
  if (!gRenderer)
    return;
  if (!gFileRead) {
    {
      std::lock_guard<std::mutex> l(gFileLock);
      if (gFile.empty())
        return;  // the game's data folder comes with nativeStart
    }
    Read();
  }
  if (gFor != gRenderers && !gRunning.load()) {
    gFor = gRenderers;
    const re4gx2::GxOptions options = gRenderer->Options();
    std::vector<re4gx2::ShaderKey> keys;
    for (const auto &k : gFileKeys)
      if ((k.fastTev != 0) == options.fastTev)
        keys.push_back(k);
    EGLDisplay display = eglGetCurrentDisplay();
    EGLContext share = eglGetCurrentContext();
    EGLint id = 0, count = 0, surfaces = 0;
    EGLConfig config = nullptr;
    eglQueryContext(display, share, EGL_CONFIG_ID, &id);
    const EGLint byId[] = {EGL_CONFIG_ID, id, EGL_NONE};
    if (eglChooseConfig(display, byId, &config, 1, &count) && count == 1)
      eglGetConfigAttrib(display, config, EGL_SURFACE_TYPE, &surfaces);
    if (!(surfaces & EGL_PBUFFER_BIT)) {
      // the window's config has no pbuffers: one that has (sharing between configs works on the Tegra 3)
      const EGLint wanted[] = {EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                               EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_NONE};
      if (!eglChooseConfig(display, wanted, &config, 1, &count) || count < 1)
        config = nullptr;
    }
    if (!keys.empty() && display != EGL_NO_DISPLAY && share != EGL_NO_CONTEXT && config) {
      LOG("shaders ahead: %zu keys from the last starts to build", keys.size());
      gRunning = true;
      std::thread(Worker, display, config, share, keys, options, gRenderer->Caps(), gGeneration.load()).detach();
    }
  }
  std::vector<std::pair<re4gx2::ShaderKey, GLuint>> done;
  {
    std::lock_guard<std::mutex> l(gDoneLock);
    if (gDoneGeneration == gGeneration.load())
      done.swap(gDone);
  }
  for (const auto &d : done) {
    if (gRenderer->Adopt(d.first, d.second))
      gAdopted++;
    else
      gTaken++;
  }
}
}  // namespace ahead

}  // namespace

// The game core in its process (once per app process; the core cannot be restarted): "" when it
// runs, else why not. Any thread but the GL thread (it waits for the core process's start).
extern "C" JNIEXPORT jstring JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeStart(JNIEnv *env, jclass,
                                                                                          jstring dataDir,
                                                                                          jstring libraryDir,
                                                                                          jstring coreProgram,
                                                                                          jint gameLanguage) {
  std::lock_guard<std::mutex> l(gLock);
  if (gStarted)
    return env->NewStringUTF(gProblem.c_str());
  gStarted = true;
  const std::string data = Text(env, dataDir);
  {
    std::lock_guard<std::mutex> l(ahead::gFileLock);
    ahead::gFile = data + "/shaders-gles2.keys";
  }
  for (const auto &s : kCoreSettings)
    setenv(s[0], s[1], 1);
  char value[32];
  snprintf(value, sizeof(value), "%.2f", gViewPercent / 100.0);
  setenv("RE4_VIEW_DISTANCE", value, 1);  // the distance fog and the far plane (patch 0223)
  snprintf(value, sizeof(value), "%d", gPotato);
  setenv("RE4_POTATO", value, 1);  // runtime/potato.cpp: weather, special effects, particles, shadows
  setenv("RE4_CPU_SKIP", gCpuSkip ? "1" : "0", 1);  // frame skip Aggressive
  setenv("RE4_GENTLE_QTE", gGentleQte ? "1" : "0", 1);
  snprintf(value, sizeof(value), "%u", static_cast<unsigned>(gCheats));  // bit 31: steady aim
  setenv("RE4_CHEATS", value, 1);  // the menu's cheat switches (runtime/cheats.cpp)
  setenv("RE4_LEON_JACKET", gLeonJacket ? "1" : "0", 1);  // runtime/cheats.cpp, patch 0235
  setenv("RE4_SKIP_INTRO", gSkipIntro ? "1" : "0", 1);  // 1.1.0, patch 0242: straight to the title menu
  if (gameLanguage >= 2 && gameLanguage <= 6) {
    // the European discs: the game's language (the main app's RE4_GAME_LANGUAGE, retail-eu-plan.md R7)
    snprintf(value, sizeof(value), "%d", static_cast<int>(gameLanguage));
    setenv("RE4_GAME_LANGUAGE", value, 1);
  }
  setenv("RE4_LOG_FILE", (data + "/core.log").c_str(), 1);
  ReadSettings(data);
  // the core process: a program among the app's libraries (extracted at installation; the folder from
  // Java, ApplicationInfo.nativeLibraryDir: Android 4.1's dladdr names a library without its folder); where Android
  // installed the app so that it cannot be run from there (an ASEC container, 27.12.2026), a runnable copy in the
  // app's own folder (CoreProgram.java); its libraries still come from the library folder (LD_LIBRARY_PATH)
  re4ipc::Spawn spawn;
  spawn.libraryDir = Text(env, libraryDir);
  spawn.program = Text(env, coreProgram);
  if (spawn.program.empty())
    spawn.program = spawn.libraryDir + "/libre4_coreproc.so";
  spawn.name = "com.ast.cubeevil4.ouya:core";
  spawn.helloSeconds = 60;
  re4ipc::configure(spawn);
  LOG("core process %s, data %s", spawn.program.c_str(), data.c_str());
  if (!re4ipc_reserve(data.c_str(), "") || !re4ipc_start()) {
    const char *m = re4ipc_message();
    gProblem = m && *m ? m : "the game core did not start";
  } else if (re4ipc_state() == RE4_CORE_FAILED) {
    gProblem = re4ipc_message();
  }
  if (!gProblem.empty()) {
    LOG("core: %s", gProblem.c_str());
    return env->NewStringUTF(gProblem.c_str());
  }
  gRunning = true;
  re4ipc_set_aim(gAim);  // invert, auto aim, always run, far camera (no environment for them)
  re4ipc_set_fast_cores(gFastCores ? 1 : 0);
  re4ipc_set_sound_volume(gVolume);
  re4ipc_set_laser_colour(gLaser);
  re4ipc_set_neck_break(gNeckBreak ? 1 : 0);
  std::thread(Fetch).detach();
  if (!StartSound())
    LOG("no sound (OpenSL ES)");
  return env->NewStringUTF("");
}

namespace {

int gHaveEighths = 0;
bool gHaveFastTev = false;

// The renderer with the menu's settings (GL thread)
void MakeRenderer() {
  re4gx2::GxOptions options;
  gHaveFastTev = gWantFastTev.load();
  gHaveEighths = gWantEighths.load();
  options.fastTev = gHaveFastTev;              // the TEV in fractions
  gHaveSimpleLight = gWantSimpleLight.load();
  options.levelLight = gHaveSimpleLight;       // the room's light once per draw (improvement 3)
  gHaveDxt = gWantDxt.load();
  options.dxt = gHaveDxt;                      // CMPR textures as DXT1 ("Compressed textures")
  options.resolutionEighths = gHaveEighths;    // 6: 480 x 396
  options.maxLights = 2;                       // the two strongest lights per vertex
  // effect copies at half the resolution once more (OUYA improvement 4, 14.11.2026; on the PC the pictures of
  // r100 and r101 differ by at most 43.6 dB PSNR from the full ones, no difference to the eye)
  options.softCopies = true;
  gRenderer.reset(new re4gx2::GxRenderer);
  ahead::gRenderers++;
  gRenderer->SetOptions(options);  // RE4_GX2_* in the environment (settings.txt) still override them
  std::string error;
  if (!gRenderer->Init(1, &error)) {
    LOG("renderer: %s", error.c_str());
    gRenderer.reset();
  } else {
    gNoDxt = !gRenderer->Caps().s3tc;
    LOG("renderer: resolution %d/8, colour calculation %s, room light %s, textures %s", gHaveEighths,
        gHaveFastTev ? "simplified" : "exact", gHaveSimpleLight ? "once per draw" : "per vertex",
        !gHaveDxt ? "unpacked" : gNoDxt ? "unpacked (no S3TC)" : "compressed (DXT1)");
  }
}


// The core sends everything again (a full state from the next chunk on); the renderer waits for it
void StartOver() {
  std::lock_guard<std::mutex> l(gQueueLock);
  gDetach = true;
  gWaitReset = true;
}

}  // namespace

// The menu's settings (OuyaMenu.Settings): before the start they go into the core's environment,
// afterwards to the core process at once; the renderer's are taken by the next display frame
extern "C" JNIEXPORT void JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeSettings(JNIEnv *, jclass, jint eighths,
                                                                                         jboolean fastTev,
                                                                                         jint viewPercent, jint potato,
                                                                                         jint aim, jint frameSkip,
                                                                                         jint cheats,
                                                                                         jboolean gentleQte,
                                                                                         jboolean simpleLight,
                                                                                         jboolean leonJacket,
                                                                                         jboolean fastCores,
                                                                                         jboolean skipIntro,
                                                                                         jint sound, jint laser,
                                                                                         jboolean neckBreak) {
  gSkipIntro = skipIntro == JNI_TRUE;  // taken at the start only (a change: from the next start)
  gWantSimpleLight = simpleLight == JNI_TRUE;
  // 0 off, 1 Normal (the renderer leaves out older pictures, the core pictures without draws), 2 Aggressive
  // (also the game's own frame skip)
  gFrameSkip = frameSkip >= 1;
  const bool cpuSkip = frameSkip >= 2, cpuChanged = cpuSkip != gCpuSkip.exchange(cpuSkip);
  const bool gentle = gentleQte == JNI_TRUE, gentleChanged = gentle != gGentleQte.exchange(gentle);
  const bool fast = fastCores == JNI_TRUE, fastChanged = fast != gFastCores.exchange(fast);
  gWantEighths = eighths < 4 ? 4 : eighths > 8 ? 8 : static_cast<int>(eighths);
  gWantFastTev = fastTev == JNI_TRUE;
  std::lock_guard<std::mutex> l(gLock);
  const bool view = viewPercent != gViewPercent, pot = potato != gPotato, aimed = aim != gAim,
             cheated = cheats != gCheats, jacket = (leonJacket == JNI_TRUE) != gLeonJacket,
             sounded = sound != gVolume, lasered = laser != gLaser, necked = (neckBreak == JNI_TRUE) != gNeckBreak;
  gVolume = sound;
  gLaser = laser;
  gNeckBreak = neckBreak == JNI_TRUE;
  gCheats = cheats;
  gLeonJacket = leonJacket == JNI_TRUE;
  gViewPercent = viewPercent < 20 ? 20 : viewPercent > 100 ? 100 : static_cast<int>(viewPercent);
  gPotato = potato & 31;  // runtime/potato.cpp: bits 0..4
  gAim = aim;
  if (!gRunning)
    return;
  if (view)
    re4ipc_set_view_distance(gViewPercent);
  if (pot)
    re4ipc_set_potato(gPotato);
  if (aimed)
    re4ipc_set_aim(gAim);
  if (cheated)
    re4ipc_set_cheats(gCheats);
  if (cpuChanged)
    re4ipc_set_cpu_skip(cpuSkip ? 1 : 0);
  if (gentleChanged)
    re4ipc_set_gentle_qte(gentle ? 1 : 0);
  if (jacket)
    re4ipc_set_leon_jacket(gLeonJacket ? 1 : 0);
  if (fastChanged)
    re4ipc_set_fast_cores(fast ? 1 : 0);
  if (sounded)
    re4ipc_set_sound_volume(gVolume);
  if (lasered)
    re4ipc_set_laser_colour(gLaser);
  if (necked)
    re4ipc_set_neck_break(gNeckBreak ? 1 : 0);
  LOG("settings: view %d %%, potato %d, aim 0x%x, frame skip %s, cheats 0x%x, Leon's jacket %s, performance cores %s, "
      "music %d %%, effects %d %%, aim sight %d, laser visibility %s, neck break %s",
      gViewPercent, gPotato, gAim, cpuSkip ? "aggressive" : gFrameSkip ? "normal" : "off", gCheats,
      gLeonJacket ? "on" : "off", fast ? "on" : "off", gVolume & 0xFF, (gVolume >> 8) & 0xFF, (gLaser >> 4) & 15,
      (gLaser >> 8) & 15 ? "strong" : "normal", gNeckBreak ? "on" : "off");
}

// "Use performance cores" for the GL thread (the main app's drawGx): off the slow cores, Android's performance hint
// where it has one (Android 13); about once a second back on them if Android moved it. Off: left to Android.
static void PlaceGlThread() {
  static re4cpu::PerfHint hint;
  static unsigned checks, moves;
  const int fast = gFastCores ? 1 : 0;
  if (fast != gRenderFast) {
    const bool first = gRenderFast < 0;
    gRenderFast = fast;
    if (fast) {
      char cores[160];
      re4cpu::KeepOffSlowCores(cores, sizeof(cores), re4cpu::kRenderThread);
      LOG("cores: the GL thread %s", cores);
      const int tid = re4cpu::ThreadId();
      const char *why = "";
      hint.Open(&tid, 1, 33333333LL, &why);
      LOG("performance hint: %s (the GL thread, 33.3 ms a picture)", why);
    } else {
      hint.Close();
      if (!first) {
        re4cpu::ReleaseCores();
        LOG("cores: the GL thread left to Android");
      }
    }
  }
  if (fast && ++checks % 30 == 0 && re4cpu::KeepOnFastCores() && ++moves <= 4)
    LOG("cores: the GL thread put back on its cores (Android had moved it, %u times so far)", moves);
}

// A new EGL context: a renderer of its own (the chunks begin anew with a full state)
extern "C" JNIEXPORT void JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeSurfaceCreated(JNIEnv *, jclass) {
  if (gRenderer) {
    // the GL objects went with the old context; the core sends everything again after a detach
    (void) gRenderer.release();
    StartOver();
  }
  ahead::gGeneration++;  // shaders built ahead for the old context are lost with it
  ahead::gFor = 0;
  MakeRenderer();
}

extern "C" JNIEXPORT void JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeSurfaceChanged(JNIEnv *, jclass,
                                                                                                jint width, jint height) {
  gWidth = width;
  gHeight = height;
}

// One frame of the display (GLSurfaceView's render thread)
namespace {

// --- the minimap (1.2.0-OUYA, wish of the project owner, 29.11.2026; the main app's core_mode.cpp minimapBuild and
// minimapDraw, here with GLES 2): the room's outline (re4ipc_room_outline, asked again when the room changes and once
// a second) around the player, his place and facing from the state snapshot (RE4_BRIDGE_MODELS=player), with
// "Treasures and items" the room's pickups (re4ipc_room_pickups, five times a second), with "Enemies" (1.3.8-OUYA, the
// main app's 1.3.8) the living enemies as red arrows from the same snapshot (re4mm::EnemyArrows). Drawn after the
// picture at its bottom left (the game's life gauge is at the bottom right), only while the player plays (the main
// loop, no event, no sub screen, no film or menu: RE4_CORE_SCREEN_NOHUD).
std::atomic<bool> gMinimap{false};
std::atomic<int> gMinimapPickups{0};  // 0 off, 1 shown, 2 the hidden ones too
std::atomic<bool> gMinimapEnemies{false};

struct OuyaMinimap {
  bool failed = false, logged = false;
  GLuint program = 0, vbo = 0;
  std::vector<float> edges, lines, verts, picks, dotTris, dotLines, enemies;
  unsigned serial = ~0u, room = 0xFFFF, askedRoom = 0xFFFF, pickRoom = 0xFFFF;
  float radius = 10000.0f;
  long long asked = 0, pickAsked = 0;
} gMap;

GLuint MapShader(GLenum type, const char *source) {
  GLuint sh = glCreateShader(type);
  glShaderSource(sh, 1, &source, nullptr);
  glCompileShader(sh);
  GLint ok = 0;
  glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    glDeleteShader(sh);
    return 0;
  }
  return sh;
}

bool MapProgram() {
  static const char kVs[] = "attribute vec2 aPos;\nattribute vec4 aCol;\nvarying vec4 vCol;\n"
                            "void main() { vCol = aCol; gl_Position = vec4(aPos, 0.0, 1.0); }\n";
  static const char kFs[] = "precision mediump float;\nvarying vec4 vCol;\nvoid main() { gl_FragColor = vCol; }\n";
  GLuint vs = MapShader(GL_VERTEX_SHADER, kVs), fs = MapShader(GL_FRAGMENT_SHADER, kFs);
  if (!vs || !fs)
    return false;
  gMap.program = glCreateProgram();
  glAttachShader(gMap.program, vs);
  glAttachShader(gMap.program, fs);
  glBindAttribLocation(gMap.program, 0, "aPos");
  glBindAttribLocation(gMap.program, 1, "aCol");
  glLinkProgram(gMap.program);
  glDeleteShader(vs);
  glDeleteShader(fs);
  GLint ok = 0;
  glGetProgramiv(gMap.program, GL_LINK_STATUS, &ok);
  if (!ok)
    return false;
  glGenBuffers(1, &gMap.vbo);
  return true;
}

// A new EGL context (the renderer made anew): the program and the buffer are gone with the old one
void MinimapLost() {
  gMap.program = 0;
  gMap.vbo = 0;
  gMap.failed = false;
}

void MinimapDraw(unsigned xh) {
  if (!gMinimap.load() || gMap.failed || !gRunning)
    return;
  const Re4CoreSnapshot *snap = re4ipc_acquire();
  if (!snap)
    return;
  const bool playing = snap->rno[0] == 3 &&
                       !(snap->screen & (RE4_CORE_SCREEN_SUB | RE4_CORE_SCREEN_EVENT | RE4_CORE_SCREEN_NOHUD));
  const unsigned room = snap->room;
  re4mm::Pose pose;
  bool placed = false;
  // the living enemies (x, z, height and the way each faces: 5 floats each), as the main app's minimapBuild
  const bool enemies = gMinimapEnemies.load();
  gMap.enemies.clear();
  for (unsigned i = 0; playing && i < snap->nModels && i < RE4_CORE_MAX_MODELS; i++) {
    const Re4CoreModel &m = snap->models[i];
    if (!placed && m.manager == 0 && m.id == 0 && re4mm::PlayerModel(m.beFlag, false))
      placed = re4mm::PoseFromMatrix(m.matrix, &pose);
    else if (enemies && (m.flags & RE4_CORE_MODEL_ENEMY))
      gMap.enemies.insert(gMap.enemies.end(), {m.matrix[3], m.matrix[11], m.matrix[7], m.matrix[2], m.matrix[10]});
  }
  re4ipc_release(snap);
  if (!playing || !placed)
    return;
  const long long now = NowMs();
  if (room != gMap.askedRoom || now - gMap.asked > 1000) {
    gMap.askedRoom = room;
    gMap.asked = now;
    static std::vector<float> buffer(12000 * 5);
    unsigned info[2] = {0, 0xFFFF};
    const int n = re4ipc_room_outline(buffer.data(), 12000, info);
    if (info[0] != gMap.serial) {
      gMap.serial = info[0];
      gMap.room = info[1];
      gMap.edges.assign(buffer.begin(), buffer.begin() + std::max(0, n) * 5);
      gMap.radius = re4mm::RoomRadius(gMap.edges.data(), std::max(0, n));
      LOG("minimap: r%03x, %d edges, %.0f m around the player", info[1], n, gMap.radius / 1000.0f);
    }
  }
  if (gMap.room != room || gMap.edges.empty())
    return;
  re4mm::Project(gMap.edges.data(), static_cast<int>(gMap.edges.size() / 5), pose, gMap.radius, gMap.lines);
  std::vector<float> &v = gMap.verts;
  v.clear();
  auto put = [&](float x, float y, float r, float g, float b, float a) {
    const float c[6] = {x, y, r, g, b, a};
    v.insert(v.end(), c, c + 6);
  };
  // the disc (triangles), then the player's arrow pointing up (drawn last, on top)
  const int kSides = 48;
  for (int i = 0; i < kSides; i++) {
    const float a0 = 6.2831853f * i / kSides, a1 = 6.2831853f * (i + 1) / kSides;
    put(0, 0, 0.0f, 0.0f, 0.0f, 0.45f);
    put(cosf(a0), sinf(a0), 0.0f, 0.0f, 0.0f, 0.45f);
    put(cosf(a1), sinf(a1), 0.0f, 0.0f, 0.0f, 0.45f);
  }
  const int discVerts = static_cast<int>(v.size() / 6);
  put(0.0f, 0.13f, 1.0f, 0.78f, 0.25f, 0.95f);
  put(-0.08f, -0.09f, 1.0f, 0.78f, 0.25f, 0.95f);
  put(0.0f, -0.04f, 1.0f, 0.78f, 0.25f, 0.95f);
  put(0.0f, 0.13f, 1.0f, 0.78f, 0.25f, 0.95f);
  put(0.0f, -0.04f, 1.0f, 0.78f, 0.25f, 0.95f);
  put(0.08f, -0.09f, 1.0f, 0.78f, 0.25f, 0.95f);
  const int triVerts = static_cast<int>(v.size() / 6);
  // the treasures and items (re4mm::PickupDots), asked again five times a second (they fall, are taken)
  const int pickMode = gMinimapPickups.load();
  gMap.dotTris.clear();
  gMap.dotLines.clear();
  if (pickMode > 0) {
    if (now - gMap.pickAsked > 200 || gMap.pickRoom != room) {
      gMap.pickAsked = now;
      static std::vector<float> got(160 * 4);
      unsigned info[2] = {0, 0xFFFF};
      const int n = re4ipc_room_pickups(got.data(), 160, info);
      gMap.picks.assign(got.begin(), got.begin() + std::max(0, n) * 4);
      gMap.pickRoom = info[1];
    }
    if (gMap.pickRoom == room)
      re4mm::PickupDots(gMap.picks.data(), static_cast<int>(gMap.picks.size() / 4), pose, gMap.radius, pickMode,
                        gMap.dotTris, gMap.dotLines);
  }
  // (1.3.8-OUYA) the living enemies over them
  if (!gMap.enemies.empty())
    re4mm::EnemyArrows(gMap.enemies.data(), static_cast<int>(gMap.enemies.size() / 5), pose, gMap.radius,
                       gMap.dotTris);
  for (size_t i = 0; i + 4 < gMap.lines.size(); i += 5) {
    const float a = 0.85f * gMap.lines[i + 4];
    put(gMap.lines[i], gMap.lines[i + 1], 0.86f, 0.92f, 0.86f, a);
    put(gMap.lines[i + 2], gMap.lines[i + 3], 0.86f, 0.92f, 0.86f, a);
  }
  for (int i = 0; i < kSides; i++) {
    const float a0 = 6.2831853f * i / kSides, a1 = 6.2831853f * (i + 1) / kSides;
    put(cosf(a0) * 0.99f, sinf(a0) * 0.99f, 0.86f, 0.92f, 0.86f, 0.5f);
    put(cosf(a1) * 0.99f, sinf(a1) * 0.99f, 0.86f, 0.92f, 0.86f, 0.5f);
  }
  const int lineVerts = static_cast<int>(v.size() / 6) - triVerts;
  const int dotFirst = static_cast<int>(v.size() / 6);
  v.insert(v.end(), gMap.dotTris.begin(), gMap.dotTris.end());
  const int dotLineFirst = static_cast<int>(v.size() / 6);
  v.insert(v.end(), gMap.dotLines.begin(), gMap.dotLines.end());
  const int dotTriVerts = dotLineFirst - dotFirst, dotLineVerts = static_cast<int>(v.size() / 6) - dotLineFirst;
  // its square at the bottom left of the game's HUD, mirroring the gauge at the bottom right ("16:9", format 0)
  re4mm::Rect hud, pic;
  re4mm::PictureRects(0, gWidth, gHeight, static_cast<int>(xh), &hud, &pic, false);
  const re4mm::Rect at = re4mm::Place(hud, re4mm::Shown(0, hud, pic));
  if (at.w <= 0)
    return;
  // a new EGL context (the renderer made anew) took the program and the buffer with the old one
  if (gMap.program && !glIsProgram(gMap.program))
    MinimapLost();
  if (!gMap.program && !MapProgram()) {
    gMap.failed = true;
    LOG("minimap: no shader; left out");
    return;
  }
  if (!gMap.logged) {
    gMap.logged = true;
    LOG("minimap: drawn (%d x %d at %d %d)", at.w, at.w, at.x, at.y);
  }
  glViewport(at.x, at.y, at.w, at.w);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_CULL_FACE);
  glDisable(GL_STENCIL_TEST);
  glDisable(GL_SCISSOR_TEST);
  glUseProgram(gMap.program);
  glBindBuffer(GL_ARRAY_BUFFER, gMap.vbo);
  glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(v.size() * sizeof(float)), v.data(), GL_STREAM_DRAW);
  glEnableVertexAttribArray(0);
  glEnableVertexAttribArray(1);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<void *>(0));
  glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<void *>(2 * sizeof(float)));
  glLineWidth(std::max(1.0f, static_cast<float>(at.w) / 160.0f));
  // disc, outline and ring, the dots and their rings, the arrow on top
  glDrawArrays(GL_TRIANGLES, 0, discVerts);
  glDrawArrays(GL_LINES, triVerts, lineVerts);
  if (dotTriVerts > 0)
    glDrawArrays(GL_TRIANGLES, dotFirst, dotTriVerts);
  if (dotLineVerts > 0)
    glDrawArrays(GL_LINES, dotLineFirst, dotLineVerts);
  glDrawArrays(GL_TRIANGLES, discVerts, triVerts - discVerts);
  glLineWidth(1.0f);
  glDisableVertexAttribArray(0);
  glDisableVertexAttribArray(1);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  glUseProgram(0);
  glDisable(GL_BLEND);
  glViewport(0, 0, gWidth, gHeight);
}

}  // namespace

// The menu's minimap (1.2.0-OUYA): on or off, "Treasures and items" 0 off, 1 shown, 2 the hidden ones too; "Enemies"
// (1.3.8-OUYA) on or off
extern "C" JNIEXPORT void JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeMinimap(JNIEnv *, jclass, jboolean on,
                                                                                        jint pickups, jboolean enemies) {
  const bool want = on == JNI_TRUE;
  if (gMinimap.exchange(want) != want)
    LOG("minimap: %s (the menu)", want ? "on" : "off");
  gMinimapPickups.store(pickups < 0 ? 0 : pickups > 2 ? 2 : static_cast<int>(pickups));
  const bool shown = enemies == JNI_TRUE;
  if (gMinimapEnemies.exchange(shown) != shown)
    LOG("minimap: enemies %s (the menu)", shown ? "shown" : "off");
}

// The menu's Blood Mist (1.3.0-OUYA, the project owner 11.12.2026; the main app's 1.3.0): the game's fog blood red,
// 0 off, 1 light, 2 strong; the renderer takes it at the next frame (GxRenderer::SetFogTint)
// (test version 1.3.9-OUYA-tex1) "Compressed textures": a new renderer at the next frame (nativeFrame)
extern "C" JNIEXPORT void JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeCompressedTextures(JNIEnv *, jclass,
                                                                                                  jboolean on) {
  const bool want = on == JNI_TRUE;
  if (gWantDxt.exchange(want) != want)
    LOG("compressed textures: %s (the menu)", want ? "on" : "off");
}

extern "C" JNIEXPORT jboolean JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeNoCompressedTextures(JNIEnv *,
                                                                                                    jclass) {
  return gNoDxt.load() ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeBloodMist(JNIEnv *, jclass, jint level) {
  const int want = level < 0 ? 0 : level > 2 ? 2 : static_cast<int>(level);
  if (gBloodMist.exchange(want) != want)
    LOG("Blood Mist: %s (the menu)", want == 2 ? "strong" : want == 1 ? "light" : "off");
}

// "Quick weapon switch" (1.2.0-OUYA, runtime/quick_weapon.cpp): `how` as re4_core_quick_weapon (0x40000000 | 1 on |
// 2 grenades: the menu's switches; 1 next, -1 previous, 101..109 the case's n-th)
extern "C" JNIEXPORT void JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeQuickWeapon(JNIEnv *, jclass,
                                                                                            jint how) {
  if (gRunning)
    re4ipc_quick_weapon(how, nullptr, 0, nullptr);
}

// Its state for the label (OuyaActivity): out[0] the switches done, out[1] the last one's place, out[2] the count,
// out[3] the life gauge's left end (x 10000 of the picture's width), out[4] its lowest line (x 10 of the game's 448
// rows), both -1 when the core does not know them; returns the last weapon's name (null while the game does not run)
extern "C" JNIEXPORT jstring JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeQuickWeaponState(JNIEnv *env,
                                                                                                    jclass,
                                                                                                    jintArray out) {
  if (!gRunning || !out || env->GetArrayLength(out) < 5)
    return nullptr;
  char name[48] = {};
  int info[4] = {0, 0, -1, -1};
  const int serial = re4ipc_quick_weapon(0, name, sizeof(name), info);
  const jint state[5] = {serial, info[0], info[1], info[2], info[3]};
  env->SetIntArrayRegion(out, 0, 5, state);
  return env->NewStringUTF(name);
}

extern "C" JNIEXPORT void JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeFrame(JNIEnv *, jclass) {
  if (gRenderer && (gWantEighths != gHaveEighths || gWantFastTev != gHaveFastTev ||
                    gWantSimpleLight != gHaveSimpleLight || gWantDxt != gHaveDxt)) {
    // the menu changed the resolution or the colour calculation (or the room light, the textures' form): a new
    // renderer, the state anew
    gRenderer.reset();
    MakeRenderer();
    StartOver();
  }
  if (gRenderer)
    gRenderer->SetFogTint(gBloodMist.load());  // (1.3.0-OUYA) Blood Mist, only a change costs anything
  ahead::Frame();
  PlaceGlThread();
  if (gRenderer && gRunning) {
    // the chunks taken since the last frame; none yet: wait a little (the game makes about 30 a second)
    std::deque<const Re4GxChunk *> got;
    {
      std::unique_lock<std::mutex> l(gQueueLock);
      if (gChunkQueue.empty())
        gQueueCv.wait_for(l, std::chrono::milliseconds(30));
      got.swap(gChunkQueue);
    }
    gQueueCv.notify_all();  // room in the queue again
    const long long runStart = NowMicros();
    // the newest chunk with its draws is shown; the core's chunks without draws only run as state
    int show = -1;
    for (int i = static_cast<int>(got.size()) - 1; i >= 0 && show < 0; i--)
      if (!(got[i]->flags & RE4_GX_CHUNK_DRAWLESS))
        show = i;
    if (show < 0 && !got.empty())
      gDrawlessBehind++;  // none to show this frame: the picture before stays
    for (size_t i = 0; i < got.size(); i++) {
      if (gWaitReset) {
        // chunks the core built before it started over need the old renderer's state
        if (!(got[i]->flags & RE4_GX_CHUNK_RESET))
          continue;
        gWaitReset = false;
      }
      if (got[i]->flags & RE4_GX_CHUNK_DRAWLESS) {
        // the check: a later chunk reads a copy this one should have made
        std::uint32_t kept = 0;
        if (i + 1 < got.size() && gRenderer->CopiesReadLater(*got[i], *got[i + 1], &kept)) {
          gViolations++;
          const long long until = NowMs() + 3000;
          gViolationHeldMs += until - (gViolationHoldUntil > NowMs() ? gViolationHoldUntil : NowMs());
          gViolationHoldUntil = until;
          // which copy (the first few targets): to tell what effect keeps it
          static std::uint32_t logged[8];
          static unsigned nLogged;
          bool seen = false;
          for (unsigned k = 0; k < nLogged; k++)
            seen = seen || logged[k] == kept;
          if (!seen && nLogged < 8) {
            logged[nLogged++] = kept;
            LOG("copy check: a chunk without draws should have made the copy at 0x%08x, the next one reads it",
                kept);
          }
        }
        gRenderer->Skip(*got[i]);
        gDrawlessRun++;
      } else if (gFrameSkip && static_cast<int>(i) < show && gRenderer->CanSkip(*got[i], *got[i + 1])) {
        gRenderer->Skip(*got[i]);
        gSkipped++;
      } else {
        const long long t0 = NowMicros();
        gRenderer->Run(*got[i]);
        if (static_cast<int>(i) == show) {
          gShowMicros += NowMicros() - t0;
          gShowCount++;
        }
      }
      gChunks++;
      gChunksSecond++;
    }
    const long long ran = NowMicros() - runStart;
    gRunMicros += ran;
    gRunMax = ran > gRunMax ? ran : gRunMax;
    for (const Re4GxChunk *c : got)
      re4ipc_gx_release(c);  // the slot back to the core process
  }
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glDisable(GL_SCISSOR_TEST);
  glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  glViewport(0, 0, gWidth, gHeight);
  glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
  if (gRenderer) {
    // full screen as the main app's default (core_mode.cpp): the game letterboxes everything, its
    // rows 56..391 of 448 (on a 4:3 television exactly 16:9) fill a 16:9 box
    unsigned xw = 0, xh = 0;
    gRenderer->Xfb(&xw, &xh);
    const int eighths = gRenderer->ResolutionEighths();
    xh = eighths ? xh * 8 / static_cast<unsigned>(eighths) : xh;  // the GameCube's rows
    int w = gWidth, h = gWidth * 9 / 16;
    if (h > gHeight) {
      h = gHeight;
      w = gHeight * 16 / 9;
    }
    gRenderer->Present((gWidth - w) / 2, (gHeight - h) / 2, w, h, xh * 56 / 448, xh * 336 / 448);
    MinimapDraw(xh);
  }
  gFrames++;
  const long long now = NowMs();
  if (gRunning && now - gChoiceAt >= 1000) {
    // the renderer's time for a shown chunk against the game's 33 ms a picture: one in so many with
    // its draws (1: all), changed only when two seconds in a row ask for the same
    const double showMs = gShowCount ? gShowMicros / 1000.0 / gShowCount : 0.0;
    // with the game's own frame skip the chunks come less often (at most one in two left out): against the
    // time between them, else one in so many of the pictures the game has left would be drawn
    double period = 33.3;
    if (gCpuSkip && gChunksSecond > 0) {
      period = (now - gChoiceAt) / static_cast<double>(gChunksSecond);
      period = period < 33.3 ? 33.3 : period > 66.7 ? 66.7 : period;
    }
    int want = showMs > 0.0 ? static_cast<int>(showMs / period + 0.7) : 1;
    want = want < 1 ? 1 : want > 4 ? 4 : want;
    static int asked = 1;
    if (want == asked)
      gDrawlessWant = want;
    asked = want;
    gShowMicros = 0;
    gShowCount = 0;
    gChunksSecond = 0;
    gChoiceAt = now;
  }
  {
    const bool hold = !gFrameSkip || now < gDrawlessHoldUntil.load() || now < gViolationHoldUntil;
    const int every = hold || gDrawlessWant < 2 ? 0 : gDrawlessWant;
    if (gRunning && every != gDrawlessSent) {
      re4ipc_set_drawless(every);
      gDrawlessSent = every;
    }
  }
  if (now - gLogAt >= 10000) {
    if (gLogAt) {
      LOG("10 s: %u display frames, %u game pictures (%u left out, %u without draws from the core: one in %d with "
          "them now), the game waited %u times for the renderer; %u frames with none to show, %u copy checks failed "
          "(held %lld ms), %u presses of START/Y/X/Z/A (no hold)",
          gFrames, gChunks, gSkipped, gDrawlessRun, gDrawlessSent ? gDrawlessSent : 1, gWaited, gDrawlessBehind,
          gViolations, gViolationHeldMs, gScreenKeys.exchange(0));
      gViolationHeldMs = 0;
      if (gRenderer) {
        // where the renderer's time went: the chunks (per display frame, the longest), shaders built,
        // textures decoded (a counter that went down: a new renderer)
        const re4gx2::GxStats &st = gRenderer->Stats();
        auto since = [](unsigned now, unsigned before) { return now >= before ? now - before : now; };
        LOG("renderer: %.1f ms of chunks per display frame (at most %.0f ms), %u shaders built, %u textures "
            "decoded, %u draws",
            gFrames ? gRunMicros / 1000.0 / gFrames : 0.0, gRunMax / 1000.0, since(st.programs, gStatsBefore.programs),
            since(st.textures, gStatsBefore.textures), since(st.draws, gStatsBefore.draws));
        // shaders built ahead (improvement 2): taken from the second context, built twice (dropped)
        if (ahead::gAdopted || ahead::gTaken)
          LOG("shaders ahead: %u taken over, %u the renderer had built itself already", ahead::gAdopted, ahead::gTaken);
        ahead::gAdopted = ahead::gTaken = 0;
        ahead::Save();
        // (test version 1.3.9-OUYA-tex1) and how many went to the GPU as DXT1 ("Compressed textures"), how many
        // CMPR ones stayed unpacked for their see-through texels; port/scripts/ouya-texcomp-messung.ps1 reads it
        LOG("textures: %.0f ms decoding, %.0f ms into the GPU; %u of skipped pictures kept as they came "
            "(%u of them drawn later); %u as DXT1 (%u CMPR see-through unpacked)",
            since(st.decodeMicros, gStatsBefore.decodeMicros) / 1000.0,
            since(st.uploadMicros, gStatsBefore.uploadMicros) / 1000.0,
            since(st.texturesDeferred, gStatsBefore.texturesDeferred),
            since(st.deferredUploaded, gStatsBefore.deferredUploaded), since(st.texturesDxt, gStatsBefore.texturesDxt),
            since(st.dxtSeeThrough, gStatsBefore.dxtSeeThrough));
        gStatsBefore = st;
      }
    }
    gFrames = gChunks = gSkipped = gWaited = 0;
    gDrawlessRun = gDrawlessBehind = gViolations = 0;
    gRunMicros = gRunMax = 0;
    gLogAt = now;
  }
}

// A cheat button of the menu (runtime/cheats.cpp re4_core_cheat_action); the menu's thread, not the GL one
extern "C" JNIEXPORT jint JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeCheatAction(JNIEnv *, jclass, jint what) {
  if (!gRunning)
    return -2;
  const int done = re4ipc_cheat_action(what);
  LOG("cheat %d: %d", static_cast<int>(what), done);
  return done;
}

// (1.3.0-OUYA, the main app's core_mode.cpp) The own achievements (runtime/achievements.cpp, re4ipc_achievements): op 0
// the state for the overlay (bit 0 the player plays, bit 1 a cheat blocks, bit 2 the game is marked, bits 8..15 how
// many wait), 1 the next one to show (arg 1: with the game's chime), 3 reset, 4 the file read again; -1 before the game
// runs
extern "C" JNIEXPORT jint JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeAchievements(JNIEnv *, jclass, jint op,
                                                                                              jint arg) {
  if (!gRunning || op == 2)
    return -1;
  const int r = re4ipc_achievements(op, arg, nullptr, 0);
  if (op != 0)
    LOG("achievements %d (%d): %d", static_cast<int>(op), static_cast<int>(arg), r);
  return r;
}

// The achievements' state for the list page: achievements.json's text with "paused" and "marked"; null before the game
// runs
extern "C" JNIEXPORT jstring JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeAchievementsState(JNIEnv *env,
                                                                                                     jclass) {
  if (!gRunning)
    return nullptr;
  std::vector<char> text(16384, 0);
  const int n = re4ipc_achievements(2, 0, text.data(), static_cast<int>(text.size()));
  if (n <= 0 || n >= static_cast<int>(text.size()))
    return nullptr;
  return env->NewStringUTF(text.data());
}

// The controller as a GameCube pad (OuyaActivity maps the keys and axes)
extern "C" JNIEXPORT void JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativePad(JNIEnv *, jclass, jint buttons,
                                                                                     jint stickX, jint stickY, jint substickX,
                                                                                     jint substickY, jint triggerL,
                                                                                     jint triggerR) {
  if (!gRunning)
    return;
  auto clampS = [](jint v) { return static_cast<int8_t>(v < -127 ? -127 : v > 127 ? 127 : v); };
  auto clampU = [](jint v) { return static_cast<uint8_t>(v < 0 ? 0 : v > 255 ? 255 : v); };
  // START, Y, X, Z, and A without aiming (R): may open a screen of the game (inventory, map, the merchant, the
  // typewriter); counted only, the core holds the draws itself (gScreenKeys)
  static int last = 0;
  const int pressed = buttons & ~last;
  last = buttons;
  if ((pressed & (0x1000 | 0x0800 | 0x0400 | 0x0010)) || ((pressed & 0x0100) && !(buttons & 0x0020)))
    gScreenKeys++;
  Re4CorePad pad{static_cast<uint16_t>(buttons), clampS(stickX),   clampS(stickY), clampS(substickX),
                 clampS(substickY),              clampU(triggerL), clampU(triggerR)};
  re4ipc_pad(&pad);
}

// The app goes to the background (or comes back): the game and its sound stop (go on)
// The mouse wheel (1.0.0, OuyaKeyboard): whole notches, up positive; the core zooms the scope or the binoculars
extern "C" JNIEXPORT void JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeZoom(JNIEnv *, jclass, jint notches) {
  if (gRunning && notches != 0)
    re4ipc_zoom(notches);
}

// The mouse in the game's title and options menus (1.1.0, runtime/mouse_menu.cpp): the pointer, a left click
extern "C" JNIEXPORT void JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeMouseMenu(JNIEnv *, jclass, jfloat u,
                                                                                          jfloat v, jboolean click) {
  if (gRunning)
    re4ipc_mouse_menu(u, v, click == JNI_TRUE ? 1 : 0);
}

// "Reload without aiming" (1.1.0, patch 0241): one reload
extern "C" JNIEXPORT void JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeQuickReload(JNIEnv *, jclass) {
  if (gRunning)
    re4ipc_quick_reload();
}

// (1.2.5) A finger on the picture beside the touch controls: the quick-time prompt's press (the main app's
// CoreBridge.touchDown; re4_core_touch with u -2 hands it to runtime/qte_touch.cpp only)
extern "C" JNIEXPORT void JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeQteTap(JNIEnv *, jclass) {
  if (gRunning)
    re4ipc_touch(-2.0f, -2.0f);
}

// The game shows a menu: bit 4 of the core's rumble word (the main app's CoreActivity.rumbleTick)
extern "C" JNIEXPORT jboolean JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeGameMenu(JNIEnv *, jclass) {
  return gRunning && (re4ipc_rumble() & 0x10) != 0 ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativePause(JNIEnv *, jclass, jboolean on) {
  if (!gRunning)
    return;
  re4ipc_pause(on ? 1 : 0, 500);
  if (gPlay)
    (*gPlay)->SetPlayState(gPlay, on ? SL_PLAYSTATE_PAUSED : SL_PLAYSTATE_PLAYING);
}

// --- the menu's instant save and memory card (wish of the project owner, 14.11.2026: as the main app's
// core_mode.cpp, CoreBridge.instant / cardList / cardExport / cardImport) ----------------------------------------

// Result, present, canSave, canLoad, room, chapter, playTime, Unix save time (seconds), saving refused here (1).
extern "C" JNIEXPORT jlongArray JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeInstant(JNIEnv *env, jclass,
                                                                                            jint operation) {
  Re4InstantInfo info = {};
  const int result = gRunning ? re4ipc_instant(operation, &info) : RE4_INSTANT_UNSUPPORTED;
  if (operation != 0)
    LOG("instant save %d: %d", static_cast<int>(operation), result);
  const jlong fields[] = {result, info.present, info.canSave, info.canLoad, info.room, info.chapter,
                          info.playTime, info.savedAt, info.reserved};
  jlongArray out = env->NewLongArray(9);
  if (out)
    env->SetLongArrayRegion(out, 0, 9, fields);
  return out;
}

namespace {
std::mutex gCardLock;
std::string gCardNote;
}  // namespace

// The card's files: "index \t name \t blocks \t save" a row; null when the game uses the card or there is none
// (nativeCardNote: "busy" or "nocard")
extern "C" JNIEXPORT jobjectArray JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeCardList(JNIEnv *env, jclass) {
  std::lock_guard<std::mutex> lock(gCardLock);
  static Re4CardFile files[127];
  const int n = gRunning ? re4ipc_card_list(files, 127) : RE4_CARD_NOCARD;
  if (n < 0) {
    gCardNote = n == RE4_CARD_BUSY ? "busy" : "nocard";
    return nullptr;
  }
  jobjectArray rows = env->NewObjectArray(n, env->FindClass("java/lang/String"), nullptr);
  for (int i = 0; i < n; i++) {
    char row[160];
    snprintf(row, sizeof(row), "%d\t%s\t%u\t%d", files[i].index, files[i].name, files[i].blocks, files[i].save);
    for (char *c = row; *c; c++)
      if (static_cast<unsigned char>(*c) >= 0x80 || (*c < 0x20 && *c != '\t'))
        *c = '?';
    jstring s = env->NewStringUTF(row);
    env->SetObjectArrayElement(rows, i, s);
    env->DeleteLocalRef(s);
  }
  return rows;
}

// The .gci name Dolphin gives file `index` ("01-G4BE-..."), null on an error
extern "C" JNIEXPORT jstring JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeCardFileName(JNIEnv *env, jclass,
                                                                                              jint index) {
  std::lock_guard<std::mutex> lock(gCardLock);
  char name[80] = "";
  if (!gRunning || re4ipc_card_file_name(index, name, sizeof(name)) != RE4_CARD_OK)
    return nullptr;
  return env->NewStringUTF(name);
}

// The .gci of file `index` (GameCube byte order), null on an error (nativeCardNote)
extern "C" JNIEXPORT jbyteArray JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeCardExport(JNIEnv *env, jclass,
                                                                                               jint index) {
  std::lock_guard<std::mutex> lock(gCardLock);
  if (!gRunning)
    return nullptr;
  std::vector<unsigned char> out(RE4_GCI_HEADER + 251 * RE4_CARD_BLOCK);
  char note[256] = "";
  const int bytes = re4ipc_card_export(index, out.data(), static_cast<unsigned>(out.size()), note, sizeof(note));
  gCardNote = note;
  if (bytes <= 0)
    return nullptr;
  jbyteArray result = env->NewByteArray(bytes);
  env->SetByteArrayRegion(result, 0, bytes, reinterpret_cast<const jbyte *>(out.data()));
  return result;
}

// A .gci onto the card: RE4_CARD_OK (0) or an error (re4_card_files.h; nativeCardNote)
extern "C" JNIEXPORT jint JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeCardImport(JNIEnv *env, jclass,
                                                                                         jbyteArray gci,
                                                                                         jboolean replace) {
  std::lock_guard<std::mutex> lock(gCardLock);
  if (!gRunning)
    return RE4_CARD_NOCARD;
  const jsize size = env->GetArrayLength(gci);
  std::vector<unsigned char> in(static_cast<size_t>(size));
  env->GetByteArrayRegion(gci, 0, size, reinterpret_cast<jbyte *>(in.data()));
  char note[256] = "";
  const int r = re4ipc_card_import(in.data(), static_cast<unsigned>(size), replace ? 1 : 0, note, sizeof(note));
  gCardNote = note;
  LOG("card import (%d bytes): %d %s", static_cast<int>(size), r, note);
  return r;
}

extern "C" JNIEXPORT jstring JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeCardNote(JNIEnv *env, jclass) {
  std::lock_guard<std::mutex> lock(gCardLock);
  return env->NewStringUTF(gCardNote.c_str());
}

// "Unlock extra games": the game starts over in the core process (its title menu then shows them); language as
// RE4_GAME_LANGUAGE (0: the disc's own)
extern "C" JNIEXPORT void JNICALL Java_com_ast_cubeevil4_ouya_OuyaActivity_nativeRestartGame(JNIEnv *, jclass,
                                                                                          jint language) {
  if (gRunning)
    re4ipc_restart_game(language);
}
