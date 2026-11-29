// The import of the player's own discs for the desktop shell: what the Android app does in
// disc/GameCubeDisc.java, DiscInstaller.java and RvzImage.java, in C++. A raw GameCube image (ISO/GCM) or an RVZ
// (unpacked to a temporary image first, disc_rvz.cpp) is checked (game id, disc number, the release by its file
// system table, the original code slices of the reference catalog by SHA-1) and extracted into <data>/disc<N>
// (sys/boot.bin, sys/fst.bin, sys/main.dol, files/..., manifest.tsv with SHA-256, ready.properties), the folder the
// core mounts (port/whole/runtime/dvd.cpp). An earlier import stays until the new one is complete.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace re4desk {

// "debug", "eu", "us", "jp", "kr" (the app's GameCubeDisc release names)
struct DiscFacts {
  std::string release;
  int disc = 0;
  std::string gameId;
};

// phase ("Disc 1: Extracting" ...), done, total; false cancels
using ImportProgress = std::function<bool(const std::string &phase, std::uint64_t done, std::uint64_t total)>;

// Reads the header of an image (ISO/GCM, or RVZ by its own header) without importing: false with *error when it is
// none the game takes.
bool InspectDisc(const std::string &image, DiscFacts *facts, std::string *error);

// Imports `image` as disc `expectedDisc` (1 or 2) into `dataRoot`. `catalogDir`: the reference catalogs
// (references.tsv, references-eu.tsv ... of the app's assets). False with a sentence for the player in *error.
bool ImportDisc(const std::string &image, const std::string &dataRoot, int expectedDisc, const std::string &catalogDir,
                const ImportProgress &progress, DiscFacts *facts, std::string *error);

// Both discs imported, complete and of one release (the core reads both); the release in *release.
bool DiscsReady(const std::string &dataRoot, std::string *release);

// A long sentence for the release ("European release", "Debug build" ...), as the app shows it.
std::string ReleaseTitle(const std::string &release);

} // namespace re4desk
