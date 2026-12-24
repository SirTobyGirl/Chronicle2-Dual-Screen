#pragma once

#include <cstddef>
#include <functional>
#include <vector>

// Lets the player choose one file with the system's own window: Android's, or the desktop's. docs/PC.md, "PlayStation 2 saves".
namespace file_pick {

enum class State {
    Unavailable, // no window to show it over
    Idle,        // nothing asked for, or left without a choice
    Picking,
    Chosen, // Take() has it
    Failed  // it could not be shown, or the file not read
};

State GetState();
// Opens it. A file larger than this many bytes fails.
void Pick(std::size_t most);
// The chosen file's bytes, once; back to Idle.
std::vector<std::byte> Take();

// Stands in for the system in tests; null members keep the platform's own.
struct Backend {
    std::function<State()>                  state;
    std::function<void(std::size_t)>        pick;
    std::function<std::vector<std::byte>()> take;
};

void SetBackend(Backend backend);

} // namespace file_pick
