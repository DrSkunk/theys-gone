#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace coop {

// Guest save sandbox. InstallSaveGuard patches the file APIs in passthrough mode. SaveGuardEnable
// (called once this player joins someone else's session) wipes `sandboxRoot` and from then on until
// the guest returns to the title redirects supported game-executable writes below SaveGames into it.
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
// On failure, a fresh sandbox permits reads of the guest's own files while redirecting writes. If that
// sandbox cannot be prepared, hooked SaveGames access stays blocked until release. Partial host files
// are never published, and the bundle is not marked adopted or pinned.
bool SaveGuardAdopt(const std::vector<AdoptedFile>& files, std::string& error);
// On transfer failure, quarantine any previously adopted host save before returning to the title.
// If recovery cannot be prepared, hooked SaveGames access remains blocked until release.
bool SaveGuardRecover(std::string& error);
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
