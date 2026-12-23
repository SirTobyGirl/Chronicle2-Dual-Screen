#pragma once

#include <functional>
#include <string>

// Android: keeps the cloud saves in step with a folder the user picked (Google Drive, Syncthing...), so the PC port can read
// and write the same files. The work is ChronicleTwoSaveSync.java; these reach it from the save screen and the settings rows.
// docs/ANDROID_THOR.md. Off Android there is nothing to do.
namespace save_sync {

enum class State {
    Unavailable, // this platform has no cloud saves
    Off,         // no folder chosen
    Picking,     // the folder picker is open
    Syncing,
    Ready,
    Failed // the chosen folder has not been read yet: what it holds is not known
};

State GetState();
// The chosen folder's name, or nothing.
std::string Folder();
// "Off", or the folder and when it last synced.
std::string Status();
// Opens the folder picker.
void Pick();
// Stops syncing; the folder and the saves in it stay as they are, and the cloud saves here become saves of this device.
void Clear();
// Syncs now, in the background.
void Now();

// Stands in for Android's side in tests; null members keep the platform's own.
struct Backend {
    std::function<State()>       state;
    std::function<std::string()> folder;
    std::function<void()>        pick;
    std::function<void()>        now;
};

void SetBackend(Backend backend);

} // namespace save_sync
