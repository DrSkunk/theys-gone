#pragma once

#include <cstdint>
#include <string>

namespace coop {

class Transport;

struct SaveTransferContext {
    Transport* net = nullptr;
    double now = 0;
    uint32_t session = 0;     // ours
    uint32_t peerSession = 0; // partner's, 0 when unknown
    bool host = false;
    bool connected = false;
    bool inGameplay = false;
    bool loading = false; // a save load is in progress; adopting now could race it
    bool inMission = false;      // host: playing a story mission (BendGameMission.ActiveMissionData is set)
    uint32_t savedSignature = 0; // host: story progress of its last save, 0 when it has not saved yet
};

// Host-first save transfer (HostSave=1). The host serves a snapshot of its newest SaveGames folder;
// the guest pulls it in 1 KB chunks, verifies the SHA-256 digests and adopts it into the save sandbox,
// then loads it so both players play the host's progress.
void SaveTransferConfigure(bool share, bool join);
// Host: the game saved, so the next request gets a fresh snapshot. A save made during a story mission
// leaves the open-world snapshot in place for guests that join before the mission ends.
void SaveTransferInvalidate(double now);
// Host: the saved progress to announce; during a story mission, that of the open-world snapshot it serves.
uint32_t SaveTransferPublishedSignature(uint32_t savedSignature, double now, bool inMission);
// Guest: download the host's save again (its progress moved on); false while a transfer is running.
bool SaveTransferResync();
// Forgets the last joined host's transfer, so the next join requests that host's save again.
void SaveTransferGuestReset();
// Guest: true while a snapshot is being requested or received.
bool SaveTransferInProgress();
// Guest: the current transfer failed verification or could not be installed.
bool SaveTransferFailed();
// Returns true when the datagram belonged to the save transfer.
bool SaveTransferHandle(const char* data, int size, const SaveTransferContext& context);
void SaveTransferTick(const SaveTransferContext& context);
// Short status for the co-op menu; empty when there is nothing to report.
std::string SaveTransferStatus(const SaveTransferContext& context);

} // namespace coop
