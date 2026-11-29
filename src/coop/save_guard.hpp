#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace coop {

// Guest save sandbox. InstallSaveGuard patches the file APIs in passthrough mode. SaveGuardEnable
// (called once this player joins someone else's session) wipes `sandboxRoot` and from then on until
// restart redirects every write below SaveGames into it, so the player's real saves are never modified.
// Reads prefer sandbox copies and fall back to the real files. Both return false on failure.
bool InstallSaveGuard(const std::wstring& sandboxRoot);
bool SaveGuardEnable();

bool SaveGuardActive();

struct AdoptedFile {
    std::wstring name; // plain file name, validated by the caller
    std::vector<uint8_t> data;
};

// Replaces the sandbox contents with `files` (the host's saves) and switches to exclusive mode: the
// real SaveGames folder is no longer visible to the game at all. The adopted files are pinned, so game
// writes to them are discarded until SaveGuardLoaded() reports that a save load finished.
bool SaveGuardAdopt(const std::vector<AdoptedFile>& files, std::string& error);
bool SaveGuardAdopted();
bool SaveGuardPinned();
void SaveGuardLoaded();
// Back to passthrough once the guest has left every session and is on the title menu, where nothing of
// the host's world can still be saved: the player's own saves load and save normally again. The sandbox
// files stay until the next SaveGuardEnable() wipes them.
void SaveGuardRelease();
// Logs the next `calls` hooked file operations, for diagnosing what the game reads.
void SaveGuardTrace(int calls);

} // namespace coop
