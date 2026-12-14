// Reverse-engineering aids behind DebugTools=1, including opt-in native-network experiments.
#pragma once
#include "ue.hpp"

#include <string>
#include <string_view>
#include <cstddef>
#include <vector>

namespace coop::research {

namespace detail {

inline bool ParameterFits(int offset, int elementSize, int parmsSize) {
    return offset >= 0 && elementSize > 0 && offset <= parmsSize && elementSize <= parmsSize - offset;
}

enum class LoadingTraceKind { none, construct, beginPlay, visibility, opened };

inline LoadingTraceKind LoadingTraceCandidate(std::string_view function) {
    if (function == "Construct") return LoadingTraceKind::construct;
    if (function == "ReceiveBeginPlay") return LoadingTraceKind::beginPlay;
    if (function == "ServerUpdateLevelVisibility") return LoadingTraceKind::visibility;
    if (function == "OnLoadingScreenOpened") return LoadingTraceKind::opened;
    return LoadingTraceKind::none;
}

inline bool LoadingTraceMatches(LoadingTraceKind kind, std::string_view cls) {
    switch (kind) {
    case LoadingTraceKind::construct: return cls == "UI_LoadingScreenWidget_C";
    case LoadingTraceKind::beginPlay: return cls == "BendDefaultPlayerController_C" || cls == "cin_main_menu_C";
    case LoadingTraceKind::visibility: return cls == "BendDefaultPlayerController_C";
    case LoadingTraceKind::opened: return cls == "OW_MusicManager_C" || cls == "OW_Master_InteractiveMusic_C";
    case LoadingTraceKind::none: return false;
    }
    return false;
}

inline bool SuppressConnectedLoadingScreen(bool enabled, bool show, bool activeAmbientContext,
                                           bool connectedController) {
    return enabled && show && activeAmbientContext && connectedController;
}

struct LifetimeProperty {
    uint16_t index;
    uint16_t padding;
    int32_t condition;
    int32_t notifyCondition;
};
static_assert(sizeof(LifetimeProperty) == 12);
static_assert(offsetof(LifetimeProperty, condition) == 4);
static_assert(offsetof(LifetimeProperty, notifyCondition) == 8);

struct LifetimeProperties {
    LifetimeProperty* data;
    int32_t num, max;
};
static_assert(sizeof(LifetimeProperties) == 16);

enum class LifetimeRegistration { added, present, invalid, allocationFailed };
using Reallocate = void* (*)(void*, size_t, uint32_t);

inline LifetimeRegistration RegisterLifetimeProperty(LifetimeProperties& properties, uint16_t index,
                                                      Reallocate reallocate) {
    if (properties.num < 0 || properties.max < 0 || properties.num > properties.max ||
        properties.max > 4096 || (properties.max && !properties.data))
        return LifetimeRegistration::invalid;
    for (int i = 0; i < properties.num; ++i)
        if (properties.data[i].index == index) return LifetimeRegistration::present;
    if (properties.num == properties.max) {
        if (properties.max == 4096) return LifetimeRegistration::invalid;
        int32_t capacity = properties.num + 1;
        auto data = reallocate ? static_cast<LifetimeProperty*>(
            reallocate(properties.data, capacity * sizeof(LifetimeProperty), 0)) : nullptr;
        if (!data) return LifetimeRegistration::allocationFailed;
        properties.data = data;
        properties.max = capacity;
    }
    properties.data[properties.num++] = {index, 0, 0, 0};
    return LifetimeRegistration::added;
}

} // namespace detail

bool DumpReflection(const std::wstring& path, std::string& summary);
bool DumpObjects(const std::wstring& path, std::string& summary);
bool ShowTutorialProbe(ue::UObject* pawn, std::string& summary);
bool ShowSimpleTutorialProbe(ue::UObject* pawn, std::string& summary);
// Reports the engine's built-in networking state: net drivers, roles, replicated actors and properties.
bool ProbeNetwork(const std::wstring& path, ue::UObject* localPawn, std::string& summary);
// Phase 1 listen-server experiments: run the engine's own `open` console command.
// controllerClass/pawnClass: optional class names for joining players (empty keeps the game's classes).
bool NetListen(const std::string& controllerClass, const std::string& pawnClass, bool spectators, std::string& summary);
// True once a research listen server runs: the Steam transport then accepts P2P session requests from
// anyone, because the engine's net driver connects through Steam P2P as well.
bool AcceptAnyP2PSession();
// True once net-listen or net-connect ran: the engine's Steam net driver reads P2P channel 0 itself, so the
// mod's Steam transport must not drain it.
bool EngineOwnsP2P();
// Called first in the ProcessEvent hook on the game thread. Enabled drops require the controller's live
// NetConnection, preserving the listen host's local streaming calls. Joined-session teardown is unverified.
bool DropProcessEvent(ue::UObject* obj, ue::UObject* fn);
// Which level-streaming RPCs DropProcessEvent drops: the host's per-level status burst
// (ClientUpdateLevelStreamingStatus, ClientFlushLevelStreaming) and the guest's ServerUpdateLevelVisibility.
void SetStreamingRpcDrops(bool hostStatus, bool guestVisibility);
// Guest join: after MovePendingLevel clears World.NavigationSystem, enable bAllowClientSideNavigation on the
// navigation-system class and rerun the engine's InitializeForWorld, as LoadMap would on a navigating client.
void SetClientNavigation(bool enabled);
// Both sides, before net-listen/net-connect: replace empty Bend character overrides with stock ACharacter
// registration so engine-base fields replicate. Bend-specific CPF_Net fields may need separate registration.
void SetPawnReplication(bool enabled);
// Both sides, before the driver builds layouts: also register BendPawn.Health (COND_None).
// Frozen when PawnReplication installs its vtable wrapper; restart to change it.
void SetBendHealthReplication(bool enabled);
// Guest net-takeover: also run Bend's PlayerController Possess override locally for its client-side setup.
void SetClientPossess(bool enabled);
// Host: let the guest's character movement be client-authoritative (AGameNetworkManager::ClientAuthorativePosition).
void SetClientAuthoritativePosition(bool enabled);
// Host: spawn a pawn of pawnClass (empty: BendDefaultPlayerPawn_C) next to hostPawn and let the joined
// player's controller possess it.
bool NetPossess(ue::UObject* hostPawn, const std::string& pawnClass, std::string& summary);
// Log damage events on a net-possess pawn, including the damage's instigator and causer.
void NetPossessDamage(ue::UObject* obj, ue::UObject* fn, void* parms);
// Destroys net-possess pawns whose controller is gone (the guest disconnected). Game thread.
void NetPossessTick(double now);
// ProcessEvent hook: true while NetPossessTick destroys an orphaned pawn and obj is that pawn or one of its
// components. Their Blueprint teardown reaches the destroyed controller through a stale native pointer.
bool NetPossessSwallow(ue::UObject* obj, ue::UObject* fn);
// Guest: make the replicated controller the local player's controller, so this PC drives the pawn the host
// owns (thin-client test). Running it again gives the local player back its own controller.
bool NetTakeover(std::string& summary);
// Log roles, ownership (GetNetConnection), input and tick state of every player controller and player pawn.
bool NetDiag(std::string& summary);
// Guest: toggle the local controller's pawn between SimulatedProxy and a locally forced AutonomousProxy.
bool NetAutonomous(std::string& summary);
// Guest: call AddYawInput on the local controller, to test the input path without the viewport.
bool NetNudge(std::string& summary);
// First run: wrap APlayerController::InputKey/InputAxis to count viewport input per controller. Later runs log
// and reset the counts.
bool NetInput(std::string& summary);
// Feed AddMovementInput to the local controller's pawn every frame for 3 s and log how far it moved.
bool NetWalk(bool remote, bool consume, std::string& summary);
bool NetConnect(const std::string& host, std::string& summary);
// Runs the engine's own `disconnect` console command on a native client.
bool NetDisconnect(std::string& summary);
bool TraceStart(bool suppressConnectedLoading, std::string& summary);
bool TraceStop(const std::wstring& path, std::string& summary);
bool Tracing();
bool SkinCacheState(std::string& summary);
// Called from the ProcessEvent hook on the game thread.
void TraceEvent(ue::UObject* obj, ue::UObject* fn, void* parms);

// Mission lab. The ProcessEvent hook only sees events and native-to-script calls, not Blueprint-internal
// calls, so the watch also samples every job's completion/activity/state twice a second and logs diffs.
void MissionWatch(bool on);
bool MissionWatching();
void MissionWatchEvent(ue::UObject* obj, ue::UObject* fn, void* parms); // ProcessEvent hook, before the call
// The running story mission's checkpoint and objective states ("checkpoint 1/4 OBR1=2 OBR2=1"), or empty.
std::string ActiveMissionProgress();
void MissionWatchTick(double now);
// Writes the job/mission managers' functions, every job's state, the active jobs' properties and the live
// job-script objects to path.
bool MissionState(const std::wstring& path, std::string& summary);
// Read-only: every live minimap/map icon component with its owner, icon texture, type, colour and flags.
bool MinimapProbe(const std::wstring& path, std::string& summary);
// Read-only: streaming levels whose package name contains `filter` (case-insensitive), with their state.
bool LevelProbe(const std::wstring& path, const std::string& filter, std::string& summary);
struct ObjectiveProgress {
    std::string jobName;
    std::string identifier;
    uint16_t index = 0;
    uint8_t state = 0;
    bool unique = false;
};
// Reads every current objective entry from each active job. False means the snapshot is incomplete.
bool ReadActiveObjectiveProgress(std::vector<ObjectiveProgress>& result);
// Returns only completed objectives with a unique, wire-safe ID in each active job.
std::vector<ObjectiveProgress> CompletedObjectiveProgress();
// Applies a completed state idempotently; changed is true only if the game state changed.
bool ApplyObjectiveProgress(const std::string& jobName, const std::string& identifier, bool& changed);
// Invokes one function of BendJobManager/BendGameMission (or "<Class>.<Function>" on a live instance of that
// class): spec = "<Function> [ObjectName|-] [Param=Value ...]". The first object parameter takes ObjectName;
// Bool/Byte/Int/Float/Object parameters can be named. Logs the return value and the immediate state diff.
bool MissionAct(const std::string& spec, bool allowed, std::string& summary);
// Anim mirror lab: clone the nearest live AI pawn's body mesh 3 m away with the same anim class but no pawn,
// copy the source anim instance's state into it every frame and log the component-space bone error twice a
// second. Answers whether animation inputs can replace bone streaming.
enum class AnimMirrorMode {
    bare,      // copy nothing (control)
    variables, // the anim instance's own reflected variables
    nodes,     // variables plus anim-graph node state (state machine states, asset player times and assets)
    pawn,      // a real pawn of the source's class without AI, fed only the source's position, velocity and
               // movement mode, as a native client's simulated proxy is; its own anim instance does the rest
};
// options (pawn mode, comma-separated): keep-controller leaves the AI controller possessing the clone with its
// brain stopped; move-tick keeps the clone's movement component ticking.
bool AnimMirrorStart(ue::UObject* localPawn, AnimMirrorMode mode, const std::string& options, std::string& summary);
bool AnimMirrorStop(std::string& summary);
// asset-refs: where a named asset lives and which live objects reference it.
bool AssetReferences(const std::string& name, std::string& summary);
// spawn-types / spawn-horde: the ambient spawner's live spawn types, and spawning from one next to the player.
bool SpawnTypes(std::string& summary);
bool SpawnHorde(ue::UObject* localPawn, const std::string& arg, std::string& summary);
using WorldTrace = int (*)(const ue::FVector&, const ue::FVector&, ue::FVector*, bool, ue::UObject*);
// wake-horde: inspect or generate members; POI mutation is disabled.
bool WakeHorde(ue::UObject* localPawn, const std::string& arg, double now, WorldTrace trace,
               std::string& summary);
void HordeTransformProbeTick(double now);
// close-tutorial: closes an open tutorial popup (it pauses the game), as its Continue button does.
bool CloseTutorial(std::string& summary);
bool AnimMirroring();
void AnimMirrorTick(); // game thread, every frame
// Game thread, from ProcessEvent: the player's damage events and the mirror meshes' anim notifies. Returns true
// when the event is to be swallowed (the clone's notifies with mute-notifies). AnimMirrorEventDone follows
// every event that was not swallowed.
bool AnimMirrorEvent(ue::UObject* obj, ue::UObject* fn, void* parms);
void AnimMirrorEventDone(ue::UObject* obj, ue::UObject* fn);

} // namespace coop::research
