#pragma once
#include <cstdint>
#include <string>

namespace coop {

// Supported executable: Steam build 19221447.
constexpr uint32_t kExpectedTimestamp = 0x68754d46;
constexpr uint32_t kExpectedImageSize = 0x093f0000;
constexpr uintptr_t kProcessEventRva = 0x1AC2A20;
constexpr uintptr_t kObjectArrayRva = 0x4C12290;

struct Config {
    uint32_t port = 27777;
    std::string peerHost;
    uint32_t peerPort = 27777;
    std::string lobbyVisibility = "friends"; // who can join this player's Steam lobby: private (invite only), friends or public
    std::string playerName;        // empty: the Steam persona name (or "Deacon" without Steam)
    bool discovery = false;
    bool missionDiscovery = false; // log runtime mission/save UFunction signatures; read-only
    std::string missionDiscoveryTokens; // extra comma-separated name parts MissionDiscovery also traces
    bool missionObjectiveSync = true; // host: share completed objectives live (experimental); save sync remains fallback
    bool menuDiscovery = false;    // F6 dumps native menu classes and live widget references
    bool hostSave = true; // host shares its save; a guest plays it in a sandbox so its own saves stay untouched
    bool debugTools = false;
    bool guestCutscenes = false;
    bool attackTrace = false; // research: the guest plays the host's mission cutscene natively
    bool pawnEnemies = true; // enemies as pawn stand-ins when the peer does too; [Research] PawnEnemies=0 turns it off
    bool crowdDisplay = false; // [Research] CrowdDisplay: experimental, display-only crowd replicas
    bool companionResourceTrace = false; // [Research] CompanionResourceTrace: observe story-companion mesh ownership
    bool debugInMissions = false; // [Research] DebugInMissions: debug sessions also during missions (lab saves only)
    bool debugFailSaveGuard = false; // test only (needs DebugTools): the guest sandbox refuses to start
    std::string animIdle = "dcn_idle_normal";
    std::string animWalk = "dcn_walk";
    std::string animRun = "/Game/Animation/Deacon/run/run.Run";
    std::string animSprint = "/Game/Animation/Deacon/run/sprint.Sprint";
    int teleportKey = 0x76; // VK_F7
    int poseRate = 20;      // player and bike pose updates per second (10-30)
    bool poseFace = false;  // also stream the face rig (about 280 extra bones)
    bool autoLan = false;   // Transport=udp: start a LAN session at launch (host, or join PeerHost)
    bool steamPumpCallbacks = false; // also run SteamAPI_RunCallbacks from the mod (only if invites never arrive)
    std::string steamApp = "daysgone"; // Steam app for lobbies: daysgone or spacewar (app 480)
    bool freeRoam = false; // host: stream world tiles around a distant partner and hand them their region's enemies
    bool partnerMarker = true; // show the partner on the minimap and the world map
    bool followTravel = true;  // guest: travel along when the host fast travels away from them
};

Config LoadConfig(const std::wstring& iniPath);
bool Install(const std::wstring& basePath);

} // namespace coop
