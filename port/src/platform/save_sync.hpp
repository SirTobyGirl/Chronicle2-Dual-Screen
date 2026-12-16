#pragma once

#include <string>

// Android: keeps the saves in step with a folder the user picked (Google Drive, Syncthing...), so the PC port can read
// and write the same files. The work is ChronicleTwoSaveSync.java; these reach it from the settings rows.
// docs/ANDROID_THOR.md. Off Android there is nothing to do.
namespace save_sync {

// "Off", or the folder and when it last synced.
std::string Status();
// Opens the folder picker.
void Pick();
// Stops syncing; the folder and the saves in it stay as they are.
void Clear();
// Syncs now, in the background.
void Now();

} // namespace save_sync
