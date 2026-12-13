#pragma once
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace coop {

enum class DebugCommand {
    unknown, inspect, begin, end, status, continueTitle, uiProbe, godOn, godOff, spawnSingle, spawnPack,
    cleanup, probePlayer, probeEnemy, enemyHealthAllOn, killOwnedEnemy, moveOwnedEnemy, timeShift, weatherNext, dumpReflection, dumpObjects,
    skinCacheState,
    traceOn, traceOff, rideTest, reloadSave, storyProbe, storyDiverge, hitEnemy, netProbe, netListen, netConnect, netDisconnect, netPossess, netTakeover,
    netDiag, netAuto, netNudge, netInput, netWalk, missionWatchOn, missionWatchOff, missionState, missionAct,
    streamFocus, streamProbe, moveBy, minimapProbe, lookCompanion, levelProbe, materialProbe, vehicleProbe, vehicleEnter, spawnActor, timeProbe,
    animMirrorOn, animMirrorBare, animMirrorNodes, animMirrorPawn, animMirrorOff, assetRefs, crowdProbe, spawnTypes, spawnHorde, wakeHorde, showTutorial, showSimpleTutorial, closeTutorial, snapshot,
    leaveSession, hostLan, joinLan, hostSteam, joinSteam, teleport, mainMenu, saveProbe, fastTravel, interact
};

// A Steam lobby ID: a decimal SteamID64 in the lobby (chat) account type, universe public.
inline bool ParseSteamLobbyId(std::string_view text, uint64_t& lobby) {
    if (text.empty() || text.size() > 20) return false;
    uint64_t value = 0;
    for (char c : text) {
        if (c < '0' || c > '9') return false;
        uint64_t digit = static_cast<uint64_t>(c - '0');
        if (value > (UINT64_MAX - digit) / 10) return false;
        value = value * 10 + digit;
    }
    if ((value >> 56) != 1 || ((value >> 52) & 0xF) != 8) return false;
    lobby = value;
    return true;
}

// "a.b.c.d:port" -> IPv4 in network byte order and a host-order port.
inline bool ParseLanAddress(std::string_view text, uint32_t& address, uint16_t& port) {
    uint32_t octets[4]{}, value = 0;
    size_t part = 0, digits = 0;
    for (size_t i = 0; i <= text.size(); ++i) {
        char c = i < text.size() ? text[i] : '\0';
        if (c >= '0' && c <= '9') {
            value = value * 10 + static_cast<uint32_t>(c - '0');
            if (++digits > 5) return false;
            continue;
        }
        if (!digits) return false;
        if (part < 4) {
            if (value > 255 || digits > 3) return false;
            octets[part++] = value;
            if (part < 4 ? c != '.' : c != ':') return false;
        } else {
            if (c != '\0' || value == 0 || value > 65535 || part != 4) return false;
            port = static_cast<uint16_t>(value);
            ++part;
        }
        value = 0;
        digits = 0;
    }
    if (part != 5) return false;
    auto bytes = reinterpret_cast<uint8_t*>(&address);
    for (int i = 0; i < 4; ++i) bytes[i] = static_cast<uint8_t>(octets[i]);
    return true;
}

inline DebugCommand ParseDebugCommand(std::string_view text) {
    if (text == "inspect") return DebugCommand::inspect;
    if (text == "begin") return DebugCommand::begin;
    if (text == "end") return DebugCommand::end;
    if (text == "status") return DebugCommand::status;
    if (text == "continue-title") return DebugCommand::continueTitle;
    if (text == "ui-probe") return DebugCommand::uiProbe;
    if (text == "god-on") return DebugCommand::godOn;
    if (text == "god-off") return DebugCommand::godOff;
    if (text == "spawn-single") return DebugCommand::spawnSingle;
    if (text == "spawn-pack") return DebugCommand::spawnPack;
    if (text == "cleanup") return DebugCommand::cleanup;
    if (text == "probe-player") return DebugCommand::probePlayer;
    if (text == "probe-enemy") return DebugCommand::probeEnemy;
    if (text == "enemy-health-all-on") return DebugCommand::enemyHealthAllOn;
    if (text == "kill-owned-enemy") return DebugCommand::killOwnedEnemy;
    if (text == "move-owned-enemy") return DebugCommand::moveOwnedEnemy;
    if (text == "time-shift") return DebugCommand::timeShift;
    if (text == "weather-next") return DebugCommand::weatherNext;
    if (text == "dump-reflection") return DebugCommand::dumpReflection;
    if (text == "dump-objects") return DebugCommand::dumpObjects;
    if (text == "skin-cache-state") return DebugCommand::skinCacheState;
    if (text == "trace-on") return DebugCommand::traceOn;
    if (text == "trace-off") return DebugCommand::traceOff;
    if (text == "ride-test") return DebugCommand::rideTest;
    if (text == "reload-save") return DebugCommand::reloadSave;
    if (text == "story-probe") return DebugCommand::storyProbe;
    if (text == "story-diverge") return DebugCommand::storyDiverge;
    if (text == "hit-enemy") return DebugCommand::hitEnemy;
    if (text == "net-probe") return DebugCommand::netProbe;
    if (text == "net-listen") return DebugCommand::netListen;
    if (text == "net-connect") return DebugCommand::netConnect;
    if (text == "net-disconnect") return DebugCommand::netDisconnect;
    if (text == "net-possess") return DebugCommand::netPossess;
    if (text == "net-takeover") return DebugCommand::netTakeover;
    if (text == "net-diag") return DebugCommand::netDiag;
    if (text == "net-auto") return DebugCommand::netAuto;
    if (text == "net-nudge") return DebugCommand::netNudge;
    if (text == "net-input") return DebugCommand::netInput;
    if (text == "net-walk") return DebugCommand::netWalk;
    if (text == "mission-watch-on") return DebugCommand::missionWatchOn;
    if (text == "mission-watch-off") return DebugCommand::missionWatchOff;
    if (text == "mission-state") return DebugCommand::missionState;
    if (text == "mission-act") return DebugCommand::missionAct;
    if (text == "stream-focus") return DebugCommand::streamFocus;
    if (text == "stream-probe") return DebugCommand::streamProbe;
    if (text == "move-by") return DebugCommand::moveBy;
    if (text == "fast-travel") return DebugCommand::fastTravel;
    if (text == "interact") return DebugCommand::interact;
    if (text == "minimap-probe") return DebugCommand::minimapProbe;
    if (text == "look-companion") return DebugCommand::lookCompanion;
    if (text == "level-probe") return DebugCommand::levelProbe;
    if (text == "material-probe") return DebugCommand::materialProbe;
    if (text == "vehicle-probe") return DebugCommand::vehicleProbe;
    if (text == "vehicle-enter") return DebugCommand::vehicleEnter;
    if (text == "spawn-actor") return DebugCommand::spawnActor;
    if (text == "time-probe") return DebugCommand::timeProbe;
    if (text == "anim-mirror-on") return DebugCommand::animMirrorOn;
    if (text == "anim-mirror-bare") return DebugCommand::animMirrorBare;
    if (text == "anim-mirror-nodes") return DebugCommand::animMirrorNodes;
    if (text == "anim-mirror-pawn") return DebugCommand::animMirrorPawn;
    if (text == "anim-mirror-off") return DebugCommand::animMirrorOff;
    if (text == "asset-refs") return DebugCommand::assetRefs;
    if (text == "crowd-probe") return DebugCommand::crowdProbe;
    if (text == "spawn-types") return DebugCommand::spawnTypes;
    if (text == "spawn-horde") return DebugCommand::spawnHorde;
    if (text == "wake-horde") return DebugCommand::wakeHorde;
    if (text == "show-tutorial") return DebugCommand::showTutorial;
    if (text == "show-simple-tutorial") return DebugCommand::showSimpleTutorial;
    if (text == "close-tutorial") return DebugCommand::closeTutorial;
    if (text == "snapshot") return DebugCommand::snapshot;
    if (text == "leave-session") return DebugCommand::leaveSession;
    if (text == "host-lan") return DebugCommand::hostLan;
    if (text == "join-lan") return DebugCommand::joinLan;
    if (text == "host-steam") return DebugCommand::hostSteam;
    if (text == "join-steam") return DebugCommand::joinSteam;
    if (text == "teleport") return DebugCommand::teleport;
    if (text == "main-menu") return DebugCommand::mainMenu;
    if (text == "save-probe") return DebugCommand::saveProbe;
    return DebugCommand::unknown;
}

class DebugRequestGate {
public:
    void Initialize(uint32_t request) { last_ = request; }
    bool Accept(uint32_t request) {
        if (!request || request == last_) return false;
        last_ = request;
        return true;
    }
private:
    uint32_t last_ = 0;
};

constexpr size_t kDebugEnemyLimit = 16;
constexpr size_t kDebugPackSize = 8;

inline uint8_t DebugDamageMask(uint8_t before, uint8_t after) {
    uint8_t mask = before ^ after;
    return mask && !(mask & (mask - 1)) ? mask : 0;
}

inline uint8_t DebugMaskedFlag(uint8_t byte, uint8_t mask, bool value) {
    return static_cast<uint8_t>((byte & ~mask) | (value ? mask : 0));
}

} // namespace coop
