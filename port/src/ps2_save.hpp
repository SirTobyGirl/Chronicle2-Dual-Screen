#pragma once

#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "memcard.hpp"

// Saves made on a PlayStation 2 or in an emulator, as the player exported them. docs/PC.md, "PlayStation 2 saves".

/** Bytes of a save file as the PS2 game writes it. */
inline constexpr std::size_t kPs2SaveBytes = 0x659C0;

/** Files larger than this are no save and no memory card: a card has 64 MiB at most, and a little more with its check bytes. */
inline constexpr std::size_t kPs2FileMaxBytes = std::size_t{72} * 1024 * 1024;

/**
 * One save of the game found in a file.
 */
struct Ps2Save {
    std::string            name;  /**< Its name on the memory card, or nothing for a bare save file. */
    std::vector<std::byte> bytes; /**< The save, kPs2SaveBytes long. */
};

/**
 * Finds the game's saves in a whole memory card (.ps2), an exported save (.psu, .max) or a bare save file. Told apart by
 * their contents, never by their name. Nothing for any other or a damaged file.
 */
std::vector<Ps2Save> Ps2SavesIn(std::span<const std::byte> file);

/**
 * The save in the port's layout, or nullptr when it is not kPs2SaveBytes long. The two differ only by the pointers of the
 * carried photos, which come out null. The contents are not checked.
 */
std::unique_ptr<SAVEDATA_FORMAT> Ps2SaveImage(const Ps2Save &save);
