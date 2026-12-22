#pragma once
// Rainbow Six 3's campaign maps in Black Arrow, from the player's own copies of both games: rs3_maps.cpp
#include <atomic>
#include <cstdint>
#include <filesystem>

namespace maps {

// a game as the player has it: its extracted files' folder, or its disc image
struct Copy {
    std::filesystem::path dir, iso;
};
struct Progress {
    std::atomic<uint64_t> done{0}, total{0};  // bytes; total is 0 until all is worked out
    std::atomic<bool> stop{false};            // set to give up
};

// the folder in assets that Add makes: Black Arrow's files with the maps. Its name sorts before letters: the games and
// the launcher take the first copy they find
std::filesystem::path Folder(const std::filesystem::path& assets);
bool Added(const std::filesystem::path& assets);
// throws std::runtime_error with what to tell the player; nothing is left behind then, or when stopped (false)
bool Add(const Copy& black_arrow, const Copy& rainbow_six_3, const std::filesystem::path& assets, Progress& progress);
void Remove(const std::filesystem::path& assets);

}  // namespace maps
