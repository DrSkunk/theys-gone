#include "coop.hpp"

#include "log.hpp"
#include "net.hpp"
#include "steam.hpp"
#include "save_guard.hpp"
#include "save_policy.hpp"
#include "save_transfer.hpp"
#include "story.hpp"
#include "mission_policy.hpp"
#include "streaming.hpp"
#include "streaming_hook.hpp"
#include "menu_time.hpp"
#include "menu.hpp"
#include "native_ui.hpp"
#include "session.hpp"
#include <ws2tcpip.h>
#include "motion.hpp"
#include "frameclock.hpp"
#include "appearance.hpp"
#include "combat.hpp"
#include "debug_commands.hpp"
#include "research.hpp"
#include "ride_prompt.hpp"
#include "regroup.hpp"
#include "sleep.hpp"
#include "tutorial_sync.hpp"

#ifndef COOP_VERSION
#define COOP_VERSION "dev"
#endif
#include "enemy.hpp"
#include "crowd.hpp"
#include "vehicle.hpp"
#include "gear.hpp"
#include "pose.hpp"
#include "skeleton.hpp"
#include "standin.hpp"
#include "ue.hpp"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <map>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace ue;

namespace coop {

namespace {

constexpr uint8_t kPrologue[19] = {0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56,
                                   0x41, 0x57, 0x48, 0x81, 0xEC, 0xF0, 0x00, 0x00, 0x00};
constexpr double kTickInterval = 1.0 / 60.0;
constexpr double kSendInterval = 1.0 / 30.0;
constexpr double kPeerTimeout = 5.0;
constexpr float kFarTeleport = 20000.f; // cm; beyond this a teleport waits for the destination ground to load
constexpr size_t kObjectiveProgressApplyPerTick = 16;
// Who was reported as connected without a matching disconnect yet (empty: nobody).
std::string g_announcedPartner;

std::wstring g_basePath;
Config g_cfg;
steam::SteamApp g_steamApp = steam::SteamApp::DaysGone;
MenuSettings g_settings;
struct ActiveMission {
    double sampledAt = -1e9;
    std::string code;
    uint16_t flags = 0;
    uint8_t id = 0; // BendMissionData.MissionID
} g_mission, g_peerMission; // the partner's, resolved from its state packets
uint8_t g_peerMissionSky = 0xff; // TempDefaultWeather of the partner's mission while its weather level is streamed
constexpr double kMissionSampleInterval = 1.0;
PartnerShortcuts g_shortcuts;
bool g_friendlyFireArmed = false; // PLAYER SETTINGS: the next friendly-fire press enables it
bool g_teleportRequested = false; // CO-OP > TELEPORT TO PARTNER, run after the pause menu closes
double g_returnToTitleAt = -1;    // a guest that left a borrowed save returns to the main menu then
std::atomic<DWORD> g_gameThread{0};
bool g_inTick = false;
bool g_failed = false;
bool g_ready = false;
double g_lastTick = 0, g_nextSend = 0, g_lastScan = -10;
UdpPeer g_udp;
SteamPeer g_steam;
Transport* g_net = &g_udp;
bool g_udpOpen = false;
session::Kind g_kind = session::Kind::None;
session::EventLog g_events;
session::LanDirectory g_lan;
bool g_sandboxJoinWarning = false;
bool g_saveTransferJoinWarning = false;
uint64_t g_notified = 0;
double g_notifyRetryAt = 0;
double g_tickNow = 0;

// Steam: the lobby owner hosts (every player in gameplay owns one until joining someone). LAN: the player who
// chose HOST LAN GAME (or has no PeerHost) hosts.
bool IsHost() {
    switch (g_kind) {
    case session::Kind::Steam: return g_steam.IsOwner();
    case session::Kind::LanJoin: return false;
    default: return true;
    }
}

// Playing in someone else's session: their save is authoritative and ours must stay untouched.
bool IsGuest() {
    return g_kind == session::Kind::LanJoin ||
           (g_kind == session::Kind::Steam && g_steam.InLobby() && !g_steam.IsOwner());
}

// The name shown to the partner: PlayerName from the INI, else the Steam persona name.
std::string LocalName() {
    static std::string cached;
    static double next = -1;
    if (!g_cfg.playerName.empty()) return g_cfg.playerName;
    if (g_tickNow >= next || cached.empty()) {
        next = g_tickNow + 5;
        std::string persona = g_steam.PersonaName();
        cached = persona.empty() ? "Deacon" : persona;
    }
    return cached;
}
uint32_t g_seq = 0;
uint32_t g_localShotSequence = 0;
uint32_t g_session = 0, g_consent = 1;
StatePacket g_peer{};
struct TutorialSyncState {
    UObject* widget = nullptr;
    std::string assetPath;
    std::string peerAssetPath;
    uint8_t localKind = kTutorialClosed;
    uint8_t peerKind = kTutorialClosed;
    uint32_t localSequence = 0;
    uint32_t peerSequence = 0;
    uint32_t dismissedPeerSequence = 0;
    uint32_t lastMirrorAttemptSequence = 0;
    double peerReceivedAt = -1e9;
    double lastSentAt = -1e9;
    double lastMirrorAttemptAt = -1e9;
    double nextWidgetCheck = 0;
    uint32_t lastSentSession = 0;
    bool localOpen = false;
    bool peerOpen = false;
    bool pauseManaged = false;
} g_tutorialSync;

// The host's game decides the session options. A guest learns them from the host's first state packet
// and ignores its own HostSave, MissionObjectiveSync and FreeRoam settings.
SessionOptions LocalOptions() { return {g_cfg.hostSave, g_cfg.missionObjectiveSync, g_cfg.freeRoam}; }
bool HostOptionsKnown() { return IsGuest() && g_peer.session != 0; }
SessionOptions Options() {
    if (!IsGuest()) return HostOptions(HostOptionFlags(LocalOptions()));
    return HostOptionsKnown() ? HostOptions(g_peer.flags) : SessionOptions{};
}
DamageChannel g_damage;
Appearance g_localAppearance, g_remoteAppearance;
UObject* g_localBike = nullptr;
struct BikePart {
    UObject* actor = nullptr;
    UObject* component = nullptr;
    bool mastered = false;
    FName socket{};
    FVector location{}, scale{1, 1, 1};
    FRotator rotation{};
};
struct BikeAvatar {
    UObject* actor = nullptr;
    UObject* component = nullptr;
    UObject* source = nullptr;
    std::vector<UObject*> parts;
    std::vector<BikePart> attachments;
    UObject* pose = nullptr;
    PoseWriter writer;
    bool posing = false;
} g_bike;
struct PoseSource {
    UObject* mesh = nullptr;
    UObject* asset = nullptr;
    BoneTable table;
    PoseReader reader;
    PoseTranslationTracker tracker;
    std::vector<int> subset; // streamed bone indices; empty streams every bone
    std::vector<uint32_t> names;
    std::vector<BonePose> all, bones;
};
PoseSource g_bodySource, g_bikeSource;
PoseBuffer g_bodyPoses, g_bikePoses;
double g_lastBodyPose = -10, g_lastBikePose = -10, g_nextPoseSend = 0;
constexpr double kPoseFresh = 0.5;
struct PoseStats {
    uint64_t sent = 0, bytes = 0, received = 0, rejected = 0, reads = 0;
    double readTime = 0;
} g_poseStats;
double g_lastBikeSpawn = -10;
std::string g_settingsError;
struct Avatar {
    UObject* actor = nullptr;
    UObject* component = nullptr;
    std::vector<UObject*> parts;
    UObject* currentAnim = nullptr;
    uint32_t lastShotSequence = 0;
    double shotUntil = 0;
    UObject* seatBike = nullptr;
    UObject* seatMesh = nullptr;
    FName seatSocket{}, pelvis{};
    bool hidden = false;
    // Streamed-pose body: a runtime PoseableMeshComponent; `component` keeps the clip-driven fallback.
    UObject* pose = nullptr;
    PoseWriter writer;
    bool posing = false;
    UObject* light = nullptr; // the partner's flashlight beam
    bool lightOn = false;
};
Avatar g_passengerAvatar;
Appearance g_passengerAppearance;
struct Passenger {
    UObject* pawn = nullptr;
    UObject* movement = nullptr;
    UObject* mesh = nullptr;
    UObject* controller = nullptr;
    UObject* gameMode = nullptr;
    UObject* seatMesh = nullptr;
    FName socket{};
    FName pelvis{};
    FVector boardingPosition{};
    std::vector<std::pair<UObject*, bool>> visibility;
    uint8_t movementMode = 1, customMode = 0;
    bool collision = true, savingBlocked = false;
    bool movementChanged = false, collisionChanged = false, moveBlocked = false, saveChanged = false, positioned = false;
} g_passenger;

struct Classes {
    UObject *playerController, *character, *skelMeshActor, *skelMeshComponent, *animSequence;
    UObject *statics, *worldManager; // GameplayStatics default object and BendWorldManager class
} C{};

struct WorldSnapshot {
    bool valid = false;
    float timeOfDay = 0;
    float relativeTime = 0;
    uint8_t weather = 0;
    uint8_t transitionRate = 0;
};
struct WorldRestore {
    UObject* manager = nullptr;
    WorldSnapshot state{};
};
WorldSnapshot g_worldState;
WorldRestore g_worldRestore;
UObject* g_worldManager = nullptr;
UObject* g_worldPawn = nullptr;
double g_worldScanAt = -10, g_worldUpdateAt = -10;
// The guest's own bed sleep: while active it keeps its clock and sends it (kSleeping) for the host to follow.
struct LocalSleep {
    double until = -1;
    float time = 0;
    float lastTime = 0;
    double lastAt = -1;
    bool Active(double now) const { return now < until; }
};
LocalSleep g_sleep;
WorldSnapshot g_hostWorld; // the host's last sent world state, kept while it pauses sending

struct DebugEnemy {
    std::shared_ptr<UObject> pawn;
    std::shared_ptr<UObject> controller;
    FVector start{};
    bool destroyRequested = false;
};
struct DebugSession {
    UObject *pawn = nullptr, *controller = nullptr, *gameMode = nullptr, *cheats = nullptr;
    std::shared_ptr<UObject> pawnHold, gameModeHold;
    bool originalSavingBlocked = false;
    uint8_t damageMask = 0;
    bool originalDamageable = true;
    std::vector<DebugEnemy> enemies;
    double expires = 0, reportAt = 0;
} g_debug;
DebugRequestGate g_debugRequests;
struct DebugPending {
    uint32_t request = 0;
    std::string command;
    double deadline = 0;
    bool ending = false;
} g_debugPending;

struct OwnedMeshCache {
    UObject* owner = nullptr;
    double refreshed = -10;
    std::vector<UObject*> meshes;
} g_characterMeshes, g_nativeBikeMeshes;

UObject* g_controller = nullptr;
UObject* g_localPlayer = nullptr;
UObject* g_pawn = nullptr;
UObject* g_discoveredPawn = nullptr;
UObject* g_debugDiscoveredPawn = nullptr;

using Snapshot = MotionSnapshot;
MotionBuffer g_motion;
regroup::Tracker g_regroup; // guest: the host's fast travels and teleports to follow
FrameClock g_frameClock;
std::string g_remoteName;
double g_lastRecv = -100;
bool g_hostSaidBye = false; // the host sent a goodbye packet
bool g_separated = false; // host only: free roam handed the distant guest its own region's enemies
double g_lastStatus = -100;
double g_lastSpawnAttempt = -100;
uint32_t g_lastRemoteSeq = 0;
uint64_t g_receivedStates = 0;
double g_ridingLookupTime = 0;
uint64_t g_ridingLookups = 0;

Avatar g_avatar;
UObject* g_localMesh = nullptr;
FVector g_localPos{};
double g_localSettledAt = 0;

void DestroyAvatar();
void DestroyBike();
void DestroyEnemyReplicas();
void DestroyCrowdReplicas();
void ReceiveCrowd(const char* data, int len, double now);
void ReceiveVehicle(const char* data, int len, double now);
bool VehicleReplicaAt(const FVector& at);
bool AcceptEnemies(double now);
void ReceiveEnemyPose(const PosePacket& packet, double now);
void ReceiveEnemyInfo(const char* data, int len, double now);
void ReceiveEnemyMaterials(const char* data, int len, double now);
void ReceiveEnemyScalars(const char* data, int len, double now);
struct EnemySource;
struct EnemyReplica;
bool PawnEnemiesActive();
constexpr double kStandInAckInterval = 1.0, kStandInAckTimeout = 2.5;
constexpr double kCorpseSettle = 3.0, kCorpsePoseInterval = 1.0;
struct StandInStats {
    uint64_t motions = 0, events = 0, oneShots = 0, played = 0, missing = 0, spawned = 0, failed = 0;
    // Peaks of single calls, and of all stand-in updates in one tick.
    double lookupPeakMs = 0, spawnPeakMs = 0, feedPeakMs = 0, destroyPeakMs = 0, framePeakMs = 0;
} g_standInStats;

double Now();
struct PeakTimer {
    double& peak;
    double start = Now();
    ~PeakTimer() { peak = std::max(peak, (Now() - start) * 1000); }
};
void SendStandIn(EnemySource& e, const FVector& origin, uint32_t timeMs, double now);
void ReceiveEnemyMotion(const char* data, int len, double now);
void ReceiveEnemyEvent(const char* data, int len, double now);
bool UpdateStandIn(UObject* pawn, uint32_t entity, EnemyReplica& r, const FVector& origin, double senderMs, double now);
void SendCompanionMaterials(const EnemySource& e);
std::string CompanionObjectChain(UObject* object);
void ApplyReplicaMaterials(EnemyReplica& r);
bool LookAtCompanion();
void ProbeCompanionMaterials();
void ProbeVehicles(UObject* pawn);
bool DebugEnterBike(std::string& summary);
bool DebugSpawnActor(UObject* pawn, const std::string& name, std::string& summary);
void RequestAssetLoad(const std::string& path);
void ReceiveGear(const char* data, int len, double now);
void ReceiveStory(const char* data, int len);
void ReceiveObjectiveProgress(const char* data, int len);
void ReceiveObjectiveText(const char* data, int len);
void ReceiveCutscene(const char* data, int len);
UObject* FindStreamingLevel(const std::string& package);
bool StreamingAction(const char* function, FName level, bool perform);
void SendGear(UObject* pawn, double now);
void DestroyGear();
void ReceiveDamage(const StatePacket& packet);
void ReceiveEnemyHit(const char* data, int len, double now);
void ReceivePartnerStrike(const char* data, int len);
bool UpdateGuestSaveProtection(bool hostSave);
bool IsPartnerProxy(UObject* pawn);
bool CrowdProbe();
bool ClassIsA(UObject* cls, UObject* base);
void QueueEnemyHit(bool melee, UObject* weapon);
bool HasEnemyReplicas();
bool DebugHitEnemy();
void UpdateDamageScope(double now);
bool EndPassenger(bool forced);
bool SpawnAvatar(UObject* localPawn, const FVector& at, Avatar& avatar);
void AttachPoseable(UObject* actor, UObject* fallback, UObject* source, UObject*& pose, PoseWriter& writer, const char* label);
bool SetPosing(bool on, bool& posing, UObject* pose, UObject* fallback, const std::vector<UObject*>& masteredParts);
UObject* g_anims[4] = {};
bool g_teleportHeld = false;
bool OwnWindowFocused();
std::string Narrow(const std::wstring& w);
void SaveSettings() {
    std::wstring ini = g_basePath + L".ini";
    const std::pair<const wchar_t*, int> values[] = {{L"JacketColor", g_settings.jacket}, {L"TrousersColor", g_settings.trousers},
        {L"CapColor", g_settings.capColor}, {L"ShowCap", g_settings.cap},
        {L"AllowPassenger", g_settings.passengers}};
    for (auto [key, value] : values) {
        auto text = std::to_wstring(value);
        if (!WritePrivateProfileStringW(L"Coop", key, text.c_str(), ini.c_str()))
        {
            g_settingsError = "Settings could not be saved; check the plugin log";
            Log("settings: could not save %s (error %lu)", Narrow(std::wstring(key)).c_str(), GetLastError());
        }
    }
}

double Now() {
    static LARGE_INTEGER freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) / static_cast<double>(freq.QuadPart);
}

std::string Narrow(const std::wstring& w) {
    std::string s;
    for (wchar_t c : w) s.push_back(c < 128 ? static_cast<char>(c) : '?');
    return s;
}

std::string IniString(const std::wstring& ini, const wchar_t* key, const char* def) {
    wchar_t buf[256];
    std::wstring wdef(def, def + std::strlen(def));
    GetPrivateProfileStringW(L"Coop", key, wdef.c_str(), buf, 256, ini.c_str());
    return Narrow(buf);
}

UObject* Prop(UObject* obj, const char* name) {
    UObject* v = nullptr;
    return obj && GetProp(obj, name, v) ? v : nullptr;
}

UObject* WeakProp(UObject* obj, const char* name) {
    uint64_t v = 0;
    return obj && GetProp(obj, name, v) ? ResolveWeak(v) : nullptr;
}

struct WheelTimeState {
    UObject* controller = nullptr;
    UObject* statics = nullptr;
    int requestOffset = -1;
    BoundFunction reset, set;
    WheelTimePolicy policy;
    float dilation = 1;
    bool ready = false, failed = false;
} g_wheelTime;

void UpdateWeaponWheelTime(double now);
bool DebugError(const char* message);

struct MenuPauseState {
    UObject* controller = nullptr;
    BoundFunction status, set;
    bool localMenu = false, managed = false, ready = false, failed = false;
} g_menuPause;

void UpdateMenuPause(double now);
void UpdateTutorialSync(double now);
void SyncTutorialDiagnostic(bool opened, uint8_t kind = kTutorialMulti);

bool ReadPauseMenu(bool& open) {
    Call pause(g_controller, "IsPauseMenuActive");
    if (!pause.invoke()) return false;
    Call get(FindDefaultObject("UIManager"), "GetUIManager");
    if (!get.invoke()) return false;
    auto manager = get.get<UObject*>("ReturnValue");
    // Escape belongs to the controller; UIManager's query covers map/inventory, not Escape.
    Call active(manager, "IsPauseMenuActive");
    if (!IsLive(manager) || !active.invoke()) return false;
    open = pause.get<bool>("ReturnValue") || active.get<bool>("ReturnValue");
    return true;
}

bool ProbeMenuTime() {
    if (!IsLive(g_controller)) return DebugError("time-probe needs a local controller");
    bool wheel = false;
    int32_t request = -1, focusRequest = -1;
    float scale = 0;
    Call dilation(C.statics, "GetGlobalTimeDilation"), paused(g_controller, "GetPausedStatus"),
        active(g_controller, "IsPauseMenuActive");
    if (!GetBoolProp(g_controller, "WeaponWheelActive", wheel) ||
        !GetProp(g_controller, "WeaponWheel_DID", request) ||
        !GetProp(g_controller, "WeaponWheelTimeDilation", scale) ||
        !GetProp(g_controller, "FocusSlowMo_DID", focusRequest) ||
        !dilation.set("WorldContextObject", g_controller).invoke() || !paused.invoke() || !active.invoke())
        return DebugError("time-probe could not resolve menu timing state");
    Log("menu time: wheel=%d request=%d scale=%.4f global=%.4f paused=%d camera-tick=%d focus-request=%d",
        wheel, request, scale, dilation.get<float>("ReturnValue"), paused.get<bool>("IsGamePaused"),
        paused.get<bool>("CameraTickEnabled"), focusRequest);
    Log("menu pause: native-menu=%d local=%d peer=%d managed=%d",
        active.get<bool>("ReturnValue"), g_menuPause.localMenu, (g_peer.flags & kMenuPause) != 0, g_menuPause.managed);
    bool menu = false;
    if (!ReadPauseMenu(menu)) return DebugError("time-probe could not read the UI menu state");
    Log("menu pause: ui-menu=%d", menu);
    return true;
}

// Modular character parts: Bend "look part" components, or anything slaved to the body mesh.
bool IsCharacterPart(UObject* comp, UObject* mainMesh) {
    return Name(comp->cls).find("LookPart") != std::string::npos || WeakProp(comp, "MasterPoseComponent") == mainMesh;
}

const std::vector<UObject*>& OwnedMeshes(OwnedMeshCache& cache, UObject* owner, double now) {
    if (cache.owner != owner || !IsLive(owner)) {
        cache.owner = owner;
        cache.refreshed = -10;
        cache.meshes.clear();
    }
    if (!IsLive(owner) || now - cache.refreshed < 1) return cache.meshes;
    cache.refreshed = now;
    cache.meshes.clear();
    for (int32_t i = 0, n = ObjectCount(); i < n; ++i) {
        auto component = ObjectAt(i);
        // The object array owns these pointers; reject unrelated objects before expensive validation.
        if (component && component->outer == owner && IsLive(component) && IsA(component, C.skelMeshComponent))
            cache.meshes.push_back(component);
    }
    return cache.meshes;
}

FVector WorldOrigin(UObject* context) {
    Call c(C.statics, "GetWorldOriginLocation");
    if (!c.ok()) return {0, 0, 0};
    c.set("WorldContextObject", context);
    if (!c.invoke()) return {0, 0, 0};
    auto o = c.get<FIntVector>("ReturnValue");
    return {static_cast<float>(o.x), static_cast<float>(o.y), static_cast<float>(o.z)};
}

bool ResolveEngine() {
    std::string diag;
    if (!InitNames(diag)) {
        Log("FATAL: %s", diag.c_str());
        return false;
    }
    Log("%s", diag.c_str());
    if (!DetectPropertyOffsetField(diag)) {
        Log("FATAL: %s", diag.c_str());
        return false;
    }
    Log("%s", diag.c_str());
    C.playerController = FindClass("PlayerController");
    C.character = FindClass("Character");
    C.skelMeshActor = FindClass("SkeletalMeshActor");
    C.skelMeshComponent = FindClass("SkeletalMeshComponent");
    C.animSequence = FindClass("AnimSequence");
    C.statics = FindDefaultObject("GameplayStatics");
    C.worldManager = FindClass("BendWorldManager");
    Log("classes: PlayerController=%p Character=%p SkeletalMeshActor=%p SkeletalMeshComponent=%p "
        "AnimSequence=%p GameplayStatics CDO=%p BendWorldManager=%p",
        (void*)C.playerController, (void*)C.character, (void*)C.skelMeshActor, (void*)C.skelMeshComponent,
        (void*)C.animSequence, (void*)C.statics, (void*)C.worldManager);
    if (!C.playerController || !C.character || !C.skelMeshActor || !C.skelMeshComponent || !C.statics) {
        Log("FATAL: required engine classes are missing");
        return false;
    }
    const std::string* names[4] = {&g_cfg.animIdle, &g_cfg.animWalk, &g_cfg.animRun, &g_cfg.animSprint};
    for (int i = 0; i < 4; ++i) {
        if (names[i]->empty()) continue;
        g_anims[i] = FindObject(names[i]->c_str(), C.animSequence);
        Log("animation slot %d '%s' -> %s", i, names[i]->c_str(), g_anims[i] ? "found" : "not loaded yet");
    }
    std::string net;
    g_steam.Open(g_cfg.playerName, g_cfg.steamPumpCallbacks, g_steamApp, net);
    Log("network: %s", net.c_str());
    g_udpOpen = g_udp.Open(g_cfg.port, net);
    Log("network: %s%s", net.c_str(), g_udpOpen ? "" : "; LAN play is unavailable");
    g_udp.SetBeaconHandler([](const char* data, int size, uint32_t address) {
        session::Beacon beacon;
        if (session::DecodeBeacon(data, size, beacon) && beacon.session != g_session) g_lan.Heard(beacon, address, g_tickNow);
    });
    g_net = &g_udp;
    if (g_cfg.autoLan && g_udpOpen) {
        if (g_cfg.peerHost.empty()) {
            g_udp.Listen();
            g_kind = session::Kind::LanHost;
            Log("network: LAN host on UDP %u (Transport=udp)", g_cfg.port);
        } else if (g_udp.Connect(g_cfg.peerHost, static_cast<uint16_t>(g_cfg.peerPort), net)) {
            g_kind = session::Kind::LanJoin;
            Log("network: LAN %s (Transport=udp)", net.c_str());
        } else {
            Log("network: %s", net.c_str());
        }
    }
    return true;
}

UObject* FindWorldManager() {
    if (!C.worldManager) C.worldManager = FindClass("BendWorldManager");
    if (!C.worldManager) return nullptr;
    // A full object-array walk costs tens of milliseconds; reuse the manager while it lives.
    static UObject* cached = nullptr;
    if (IsLive(cached) && IsA(cached, C.worldManager)) return cached;
    cached = nullptr;
    for (int32_t i = 0, n = ObjectCount(); i < n; ++i) {
        auto object = ObjectAt(i);
        if (IsLive(object) && !IsDefaultOrArchetype(object) && IsA(object, C.worldManager)) return cached = object;
    }
    return nullptr;
}

bool ReadWorldSnapshot(UObject* manager, WorldSnapshot& state) {
    if (!IsLive(manager)) return false;
    Call mission(manager, "GetIsMissionActive"), cinematic(manager, "GetIsCinematicActive");
    bool missionAvailable = mission.invoke();
    bool cinematicAvailable = cinematic.invoke();
    bool missionActive = missionAvailable && mission.get<bool>("ReturnValue");
    bool cinematicActive = cinematicAvailable && cinematic.get<bool>("ReturnValue");
    static ULONGLONG lastDiagnostic = 0;
    ULONGLONG now = GetTickCount64();
    // Missions run only on the host, so its mission time and weather are sent too; cinematics set their own.
    if (!missionAvailable || !cinematicAvailable || cinematicActive) {
        if (now - lastDiagnostic >= 10000) {
            Log("world sync: snapshot paused mission-api=%d cinematic-api=%d mission=%d cinematic=%d",
                missionAvailable, cinematicAvailable, missionActive, cinematicActive);
            lastDiagnostic = now;
        }
        return false;
    }
    Call time(manager, "GetWorldTimeOfDay"), relative(manager, "GetWorldTimeFractional");
    uint8_t transitionRate = 0, weather = 0;
    bool timeAvailable = time.invoke();
    bool relativeAvailable = relative.invoke();
    // GetWorldWeather() always returns 0 in this build; the property tracks the selected weather.
    bool weatherAvailable = GetProp(manager, "WorldWeather", weather);
    bool transitionAvailable = GetProp(manager, "WeatherTransitionType", transitionRate);
    if (!timeAvailable || !relativeAvailable || !weatherAvailable || !transitionAvailable) {
        if (now - lastDiagnostic >= 10000) {
            Log("world sync: getters time=%d relative=%d weather=%d transition=%d",
                timeAvailable, relativeAvailable, weatherAvailable, transitionAvailable);
            lastDiagnostic = now;
        }
        return false;
    }
    state.timeOfDay = time.get<float>("ReturnValue");
    state.relativeTime = relative.get<float>("ReturnValue");
    state.weather = weather;
    state.transitionRate = transitionRate;
    state.valid = std::isfinite(state.timeOfDay) && std::fabs(state.timeOfDay) < 1e6f &&
                  std::isfinite(state.relativeTime) && std::fabs(state.relativeTime) < 1e6f;
    return state.valid;
}

// The joining player follows the host's time and weather unless its own game runs a mission script or a
// cinematic. A reloaded host mission-start save marks a mission active without running it.
bool WorldSyncAllowed(UObject* manager) {
    if (!IsLive(manager) || !g_mission.code.empty()) return false;
    Call cinematic(manager, "GetIsCinematicActive");
    return cinematic.invoke() && !cinematic.get<bool>("ReturnValue");
}

void ApplyWorldSnapshot(UObject* manager, const WorldSnapshot& state) {
    if (!state.valid || !WorldSyncAllowed(manager)) return;
    WorldSnapshot current{};
    if (!ReadWorldSnapshot(manager, current)) return;
    // Small corrections keep lighting from visibly stepping while the client clock drifts.
    if (std::fabs(current.timeOfDay - state.timeOfDay) > 0.02f) {
        if (Call(manager, "SetWorldTimeOfDay").set("TimeOfDay", state.timeOfDay)
                .setBool("CanAdvanceDay", false).invoke())
            if (std::fabs(current.timeOfDay - state.timeOfDay) > 0.25f)
                Log("world sync: time %.3f -> %.3f", current.timeOfDay, state.timeOfDay);
    }
    bool transitioning = true;
    // While the host's mission weather level is streamed here, its sky preset comes from the mission data.
    uint8_t weather = g_peerMissionSky != 0xff ? g_peerMissionSky : state.weather;
    if (current.weather != weather && GetProp(manager, "IsWeatherTransitioning", transitioning) &&
        !transitioning) {
        if (Call(manager, "SelectWorldWeather")
                .set("NewWeather", weather)
                .set("NewWeatherTransitionRate", state.transitionRate)
                .set("RelativeTime", state.relativeTime).invoke())
            Log("world sync: weather %u -> %u", current.weather, weather);
    }
}

void RestoreWorldSnapshot() {
    auto manager = g_worldRestore.manager;
    auto state = g_worldRestore.state;
    if (!state.valid || !IsLive(manager) || !WorldSyncAllowed(manager)) return;
    WorldSnapshot current{};
    if (!ReadWorldSnapshot(manager, current)) return;
    if (std::fabs(current.timeOfDay - state.timeOfDay) > 0.1f &&
        !Call(manager, "SetWorldTimeOfDay").set("TimeOfDay", state.timeOfDay)
            .setBool("CanAdvanceDay", false).invoke()) return;
    bool transitioning = true;
    if (current.weather != state.weather) {
        if (!GetProp(manager, "IsWeatherTransitioning", transitioning) || transitioning) return;
        if (!Call(manager, "SelectWorldWeather")
                .set("NewWeather", state.weather)
                .set("NewWeatherTransitionRate", state.transitionRate)
                .set("RelativeTime", state.relativeTime).invoke()) return;
    }
    Log("world sync: restored local session time %.3f -> %.3f weather %u -> %u",
        current.timeOfDay, state.timeOfDay, current.weather, state.weather);
    g_worldRestore = {};
}

// While the guest sleeps it keeps its own fast-forwarding clock; returns true then. `applying` is false
// while the host's world state is paused, so the clock is not about to be moved to the host's.
bool UpdateLocalSleep(double now, const WorldSnapshot& remote, bool applying = true) {
    WorldSnapshot current{};
    if (!ReadWorldSnapshot(g_worldManager, current)) return false;
    bool flagged = false;
    if (IsLive(g_controller)) GetBoolProp(g_controller, "IsSleeping", flagged);
    bool racing = g_sleep.lastAt >= 0 &&
                  sleep::FastForwarding(g_sleep.lastTime, current.timeOfDay, now - g_sleep.lastAt);
    if (flagged || racing) {
        if (!g_sleep.Active(now))
            Log("sleep: local sleep at %.2f (host %.2f, IsSleeping=%d fast-forward=%d); sending this clock to the host",
                current.timeOfDay, remote.timeOfDay, flagged, racing);
        g_sleep.until = now + sleep::kWakeHold;
    }
    g_sleep.time = current.timeOfDay;
    g_sleep.lastAt = now;
    if (g_sleep.Active(now)) {
        g_sleep.lastTime = current.timeOfDay;
        return true;
    }
    if (g_sleep.until >= 0) {
        g_sleep.until = -1;
        Log("sleep: local sleep ended at %.2f; host %.2f", current.timeOfDay, remote.timeOfDay);
        if (sleep::HoursAhead(remote.timeOfDay, current.timeOfDay) > 0.5f)
            ui::Notify("Theys Gone", "Time follows " + g_remoteName + "'s game, which is busy with a mission");
    }
    // ApplyWorldSnapshot moves the clock to the host's when they differ by more than 0.02 h.
    g_sleep.lastTime = applying && std::fabs(current.timeOfDay - remote.timeOfDay) > 0.02f ? remote.timeOfDay
                                                                                          : current.timeOfDay;
    return false;
}

// The host follows a sleeping guest's clock forward unless its own game runs a mission or cinematic
// (which also leaves `valid` false).
void FollowPartnerSleep(WorldSnapshot& state, bool valid, double now) {
    static bool following = false, refused = false;
    bool asleep = now - g_lastRecv <= kPeerTimeout && (g_peer.extra & kSleeping);
    if (!asleep) {
        if (following || refused)
            Log(valid ? "sleep: partner awake; host time %.2f" : "sleep: partner awake", state.timeOfDay);
        following = refused = false;
        return;
    }
    if (!valid || !WorldSyncAllowed(g_worldManager)) {
        if (!refused) {
            Log("sleep: partner sleeps at %.2f; not followed during a mission or cinematic", g_peer.worldTimeOfDay);
            ui::Notify("Theys Gone", g_remoteName + " is sleeping; time runs on here during the mission");
        }
        refused = true;
        return;
    }
    if (!following) {
        Log("sleep: partner sleeps; following its clock from %.2f", state.timeOfDay);
        ui::Notify("Theys Gone", g_remoteName + " is sleeping; time passes");
        following = true;
    }
    float target = g_peer.worldTimeOfDay;
    if (sleep::HoursAhead(state.timeOfDay, target) < 0.02f) return;
    if (Call(g_worldManager, "SetWorldTimeOfDay").set("TimeOfDay", target)
            .setBool("CanAdvanceDay", sleep::NextDay(state.timeOfDay, target)).invoke())
        state.timeOfDay = target;
}

void UpdateWorldSync(UObject* pawn, double now) {
    if (pawn != g_worldPawn) {
        if (g_worldRestore.state.valid && g_worldRestore.manager == g_worldManager)
            RestoreWorldSnapshot();
        g_worldPawn = pawn;
        g_worldManager = nullptr;
        g_worldRestore = {};
        g_worldState = {};
        g_sleep = {};
        g_worldScanAt = -10;
        g_worldUpdateAt = -10;
    }
    if (!pawn) {
        g_worldState = {};
        return;
    }
    if (!IsLive(g_worldManager) && now >= g_worldScanAt) {
        g_worldScanAt = now + 2.0;
        g_worldManager = FindWorldManager();
        if (IsLive(g_worldManager)) Log("world sync: manager %s", FullName(g_worldManager).c_str());
    }
    if (!IsLive(g_worldManager)) {
        g_worldState = {};
        return;
    }
    if (now < g_worldUpdateAt) return;
    g_worldUpdateAt = now + 0.5;
    if (IsHost()) {
        // A former client (e.g. after leaving a Steam lobby) first returns to its own time and weather.
        if (g_worldRestore.state.valid) {
            if (g_worldRestore.manager == g_worldManager) RestoreWorldSnapshot();
            else g_worldRestore = {};
            if (g_worldRestore.state.valid) {
                g_worldState = {};
                return;
            }
        }
        WorldSnapshot state{};
        bool valid = ReadWorldSnapshot(g_worldManager, state);
        FollowPartnerSleep(state, valid, now);
        if (valid && (!g_worldState.valid || std::fabs(g_worldState.timeOfDay - state.timeOfDay) > 0.1f ||
                      g_worldState.weather != state.weather))
            Log("world sync: host time=%.3f relative=%.3f weather=%u transition=%u",
                state.timeOfDay, state.relativeTime, state.weather, state.transitionRate);
        g_worldState = valid ? state : WorldSnapshot{};
        return;
    }
    bool peerConnected = now - g_lastRecv <= kPeerTimeout;
    if (!WorldSyncAllowed(g_worldManager)) {
        g_sleep = {};
        return;
    }
    if (!peerConnected) {
        g_sleep = {};
        RestoreWorldSnapshot();
        g_hostWorld = {};
        return;
    }
    // The host sends no world state during its own cinematics; keep the current sky until it resumes.
    if (!(g_peer.flags & kWorldState)) {
        if (g_worldRestore.state.valid) UpdateLocalSleep(now, g_hostWorld, false);
        return;
    }
    if (!g_worldRestore.state.valid || g_worldRestore.manager != g_worldManager) {
        WorldSnapshot original{};
        if (!ReadWorldSnapshot(g_worldManager, original)) return;
        g_worldRestore = {g_worldManager, original};
        Log("world sync: captured local session time/weather");
    }
    WorldSnapshot remote{true, g_peer.worldTimeOfDay, g_peer.worldRelativeTime,
                         g_peer.worldWeather, g_peer.worldTransitionRate};
    g_hostWorld = remote;
    if (UpdateLocalSleep(now, remote)) return;
    ApplyWorldSnapshot(g_worldManager, remote);
}

// Stale controllers from an unloaded world can linger until GC, so prefer the newest one whose pawn
// points back at it.
UObject* FindLocalController() {
    if (IsLive(g_localPlayer)) {
        auto current = Prop(g_localPlayer, "PlayerController");
        if (IsLive(current) && Prop(current, "Player") == g_localPlayer) return current;
    }
    UObject* best = nullptr;
    // A joined player's controller on a listen server has its NetConnection as Player; only a LocalPlayer counts.
    static UObject* localPlayerClass = FindClass("LocalPlayer");
    for (int32_t i = 0, n = ObjectCount(); i < n; ++i) {
        auto o = ObjectAt(i);
        if (!o || !IsA(o, C.playerController) || IsDefaultOrArchetype(o) || !IsLive(o)) continue;
        auto pawn = Prop(o, "Pawn");
        auto player = Prop(o, "Player");
        if (!IsLive(pawn) || Prop(pawn, "Controller") != o || !IsLive(player)) continue;
        if (localPlayerClass && !IsA(player, localPlayerClass)) continue;
        if (!best || o->internalIndex > best->internalIndex) best = o;
    }
    if (best) g_localPlayer = Prop(best, "Player");
    return best;
}

void DumpClass(FILE* file, UObject* cls, bool includeParents = true) {
    for (auto type = cls; type; type = includeParents ? Super(type) : nullptr) {
        std::fprintf(file, "\nCLASS %s\n", FullName(type).c_str());
        auto field = *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(type) + off::StructChildren);
        for (int budget = 0; field && budget < 4096; ++budget) {
            bool function = Name(field->cls) == "Function";
            std::fprintf(file, "  %s %s offset=%d\n", Name(field->cls).c_str(), Name(field).c_str(),
                         function ? -1 : PropertyOffset(field));
            if (function) {
                auto parameter = *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(field) + off::StructChildren);
                for (int p = 0; parameter && p < 128; ++p) {
                    std::fprintf(file, "    %s %s offset=%d size=%d\n", Name(parameter->cls).c_str(),
                                 Name(parameter).c_str(), PropertyOffset(parameter),
                                 *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(parameter) + off::PropertyElementSize));
                    parameter = *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(parameter) + off::FieldNext);
                }
            }
            field = *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(field) + off::FieldNext);
        }
    }
}

void DumpObjectReferences(FILE* file, UObject* object) {
    std::fprintf(file, "REFS %s\n", FullName(object).c_str());
    for (auto type = IsLive(object) ? object->cls : nullptr; type; type = Super(type)) {
        auto field = *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(type) + off::StructChildren);
        for (int budget = 0; field && budget < 4096; ++budget) {
            auto kind = Name(field->cls);
            if (kind == "ObjectProperty" || kind == "ClassProperty") {
                UObject* value = nullptr;
                std::memcpy(&value, reinterpret_cast<uint8_t*>(object) + PropertyOffset(field), sizeof value);
                if (value) std::fprintf(file, "  %s.%s = %s\n", Name(type).c_str(), Name(field).c_str(), FullName(value).c_str());
            }
            field = *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(field) + off::FieldNext);
        }
    }
}

void DiscoverMenus() {
    FILE* file = _wfopen((g_basePath + L"-menus.txt").c_str(), L"w");
    if (!file) {
        Log("menu discovery: cannot write native menu report");
        return;
    }
    std::unordered_set<UObject*> classes;
    auto classType = FindClass("Class");
    auto widgetType = FindClass("Widget");
    auto menuType = FindClass("BaseMenu");
    for (int32_t i = 0, count = ObjectCount(); i < count; ++i) {
        auto object = ObjectAt(i);
        if (!IsLive(object) || !IsLive(object->cls)) continue;
        std::string name = Name(object);
        std::string lower = name;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (classType && IsA(object, classType)) {
            if (lower.find("menu") != std::string::npos || lower.find("widget") != std::string::npos ||
                lower.find("button") != std::string::npos || lower.find("textblock") != std::string::npos ||
                lower.find("panel") != std::string::npos || lower.find("uimanager") != std::string::npos)
                classes.insert(object);
            continue;
        }
        if (IsDefaultOrArchetype(object)) continue;
        std::string typeName = Name(object->cls);
        std::string lowerType = typeName;
        std::transform(lowerType.begin(), lowerType.end(), lowerType.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if ((widgetType && IsA(object, widgetType)) || lowerType.find("menu") != std::string::npos ||
            lowerType.find("uimanager") != std::string::npos || (menuType && IsA(object, menuType))) {
            std::fprintf(file, "\nOBJECT %s\n", FullName(object).c_str());
            DumpObjectReferences(file, object);
            if (Name(object->cls) == "UI_MainMenuWidget_C") {
                for (auto key : {"CursorPosition", "MaxMenuOptions", "ActiveMenuPageIndex"}) {
                    int value = 0;
                    if (GetProp(object, key, value)) std::fprintf(file, "  VALUE %s=%d\n", key, value);
                }
                struct Array { void* data; int32_t count, capacity; };
                for (auto key : {"MenuOptionNames_Text", "MainTextFields", "ActiveTextFields", "ActiveOptionsNames_Text"}) {
                    Array value{};
                    if (GetProp(object, key, value))
                        std::fprintf(file, "  ARRAY %s count=%d capacity=%d\n", key, value.count, value.capacity);
                }
            }
            classes.insert(object->cls);
        }
    }
    for (auto name : {"KismetTextLibrary", "KismetSystemLibrary", "GameplayStatics"})
        if (auto cls = FindClass(name)) classes.insert(cls);
    if (auto library = FindDefaultObject("UIManager")) {
        Call get(library, "GetUIManager");
        if (get.invoke()) {
            auto manager = get.get<UObject*>("ReturnValue");
            if (IsLive(manager)) {
                std::fprintf(file, "\nUI MANAGER %s\n", FullName(manager).c_str());
                DumpObjectReferences(file, manager);
                struct Array { uint8_t* data; int32_t count, capacity; };
                for (auto key : {"MenuWidgetClass", "Menus", "HudMenus"}) {
                    Array entries{};
                    if (!GetProp(manager, key, entries) || entries.count < 0 ||
                        entries.count > 128 || entries.count > entries.capacity) continue;
                    std::fprintf(file, "  ARRAY %s count=%d capacity=%d\n", key, entries.count, entries.capacity);
                }
            }
        }
    }
    for (int32_t i = 0, count = ObjectCount(); i < count; ++i) {
        auto object = ObjectAt(i);
        if (!IsLive(object) || !IsLive(object->cls) || Name(object->cls) != "ScriptStruct") continue;
        std::string name = Name(object);
        if (name.find("Notification") == std::string::npos && name.find("MenuProfile") == std::string::npos &&
            name.find("Category") == std::string::npos && name.find("MenuOption") == std::string::npos)
            continue;
        std::fprintf(file, "\nSTRUCT %s\n", FullName(object).c_str());
        auto field = *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(object) + off::StructChildren);
        for (int budget = 0; field && budget < 256; ++budget) {
            std::fprintf(file, "  %s %s offset=%d size=%d\n", Name(field->cls).c_str(), Name(field).c_str(),
                         PropertyOffset(field),
                         *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(field) + off::PropertyElementSize));
            field = *reinterpret_cast<UObject**>(reinterpret_cast<uint8_t*>(field) + off::FieldNext);
        }
    }
    std::vector<UObject*> sortedClasses(classes.begin(), classes.end());
    std::sort(sortedClasses.begin(), sortedClasses.end(),
              [](UObject* a, UObject* b) { return FullName(a) < FullName(b); });
    for (auto cls : sortedClasses) DumpClass(file, cls, false);
    std::fclose(file);
    Log("menu discovery: native widget report written (%u classes)", static_cast<unsigned>(classes.size()));
}

void Discover(UObject* pawn) {
    Log("discovery: controller %s", FullName(g_controller).c_str());
    std::string chain;
    for (auto c = pawn->cls; c; c = Super(c)) chain += Name(c) + (Super(c) ? " < " : "");
    Log("discovery: pawn %s (%s)", FullName(pawn).c_str(), chain.c_str());
    auto mainMesh = Prop(pawn, "Mesh");
    for (int32_t i = 0, n = ObjectCount(); i < n; ++i) {
        auto o = ObjectAt(i);
        if (!o || o->outer != pawn) continue;
        std::string extra;
        if (IsA(o, C.skelMeshComponent)) {
            extra = " mesh=" + FullName(Prop(o, "SkeletalMesh")) + " anim=" + FullName(Prop(o, "AnimBlueprintGeneratedClass")) +
                    " master=" + Name(WeakProp(o, "MasterPoseComponent")) + (o == mainMesh ? " [Mesh]" : "");
        }
        Log("discovery: component %s %s%s", Name(o->cls).c_str(), Name(o).c_str(), extra.c_str());
    }
    if (!C.animSequence) return;
    std::wstring path = g_basePath + L"-anims.txt";
    FILE* f = _wfopen(path.c_str(), L"w");
    int count = 0;
    for (int32_t i = 0, n = ObjectCount(); i < n; ++i) {
        auto o = ObjectAt(i);
        if (!o || !IsA(o, C.animSequence) || IsDefaultOrArchetype(o)) continue;
        if (f) std::fprintf(f, "%s\n", FullName(o).c_str());
        ++count;
    }
    if (f) std::fclose(f);
    Log("discovery: %d loaded AnimSequence objects listed in %s", count, Narrow(path).c_str());
    path = g_basePath + L"-reflection.txt";
    f = _wfopen(path.c_str(), L"w");
    if (!f) {
        Log("discovery: cannot write reflection report");
        return;
    }
    const char* classes[] = {"VehiclePawn", "BendVehicleSeatsComponent", "BendRideVehicleComponent",
                             "BendPlayerPawn", "BendWeapon", "HUD", "BendHUD", "Canvas", "MaterialInstanceDynamic",
                             "BendDamageComponent", "BendHealthComponent"};
    for (const char* name : classes)
        if (auto cls = FindClass(name)) DumpClass(f, cls);
    auto vehicles = FindClass("VehiclePawn");
    auto materials = FindClass("MaterialInstance");
    struct Array { uint8_t* data; int32_t count, capacity; };
    for (int32_t i = 0, n = ObjectCount(); i < n; ++i) {
        auto obj = ObjectAt(i);
        if (!IsLive(obj) || IsDefaultOrArchetype(obj)) continue;
        if (vehicles && IsA(obj, vehicles)) {
            std::fprintf(f, "\nVEHICLE %s\n", FullName(obj).c_str());
            for (int32_t j = 0; j < n; ++j) {
                auto component = ObjectAt(j);
                if (IsLive(component) && component->outer == obj)
                    std::fprintf(f, "  COMPONENT %s mesh=%s\n", FullName(component).c_str(),
                                 FullName(Prop(component, "SkeletalMesh")).c_str());
            }
        }
        if (materials && IsA(obj, materials)) {
            Array values{};
            if (!GetProp(obj, "VectorParameterValues", values) || !values.data ||
                values.count < 1 || values.count > 128 || values.count > values.capacity) continue;
            std::fprintf(f, "\nMATERIAL %s parent=%s\n", FullName(obj).c_str(), FullName(Prop(obj, "Parent")).c_str());
            for (int j = 0; j < values.count; ++j) {
                FName name{};
                std::memcpy(&name, values.data + j * 0x28, sizeof name);
                std::fprintf(f, "  VECTOR %s\n", NameString(name.index).c_str());
            }
            if (FullName(obj).find("/Characters/Deacon/") != std::string::npos) {
                for (auto field : {"ScalarParameterValues", "TextureParameterValues"}) {
                    Array entries{};
                    if (!GetProp(obj, field, entries) || !entries.data || entries.count < 0 ||
                        entries.count > 128 || entries.count > entries.capacity) continue;
                    for (int j = 0; j < entries.count; ++j) {
                        FName name{};
                        std::memcpy(&name, entries.data + j * 0x20, sizeof name);
                        if (std::strcmp(field, "TextureParameterValues") == 0) {
                            UObject* texture = nullptr;
                            std::memcpy(&texture, entries.data + j * 0x20 + 8, sizeof texture);
                            std::fprintf(f, "  TEXTURE %s = %s\n", NameString(name.index).c_str(), FullName(texture).c_str());
                        } else {
                            float value = 0;
                            std::memcpy(&value, entries.data + j * 0x20 + 8, sizeof value);
                            std::fprintf(f, "  SCALAR %s = %f\n", NameString(name.index).c_str(), value);
                        }
                    }
                }
            }
        }
    }
    const char* terms[] = {"time", "weather", "climate", "daynight", "worldmanager", "freaker",
                           "freakercontroller", "aipawn", "enemy", "infected", "aicontroller", "spawner"};
    auto matches = [&](std::string text) {
        std::transform(text.begin(), text.end(), text.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        for (const auto* term : terms)
            if (text.find(term) != std::string::npos) return true;
        return false;
    };
    auto classClass = FindClass("Class");
    auto actorClass = FindClass("Actor");
    auto componentClass = FindClass("ActorComponent");
    std::vector<UObject*> emittedClasses;
    int reportedObjects = 0;
    for (int32_t i = 0, n = ObjectCount(); i < n; ++i) {
        auto obj = ObjectAt(i);
        if (!IsLive(obj) || IsDefaultOrArchetype(obj) || !IsLive(obj->cls)) continue;
        bool classObject = classClass && IsA(obj, classClass);
        bool actorObject = actorClass && IsA(obj, actorClass);
        bool componentObject = componentClass && IsA(obj, componentClass);
        if (!classObject && !actorObject && !componentObject) continue;
        const std::string className = Name(classObject ? obj : obj->cls);
        const std::string objectName = Name(obj);
        if (!matches(className) && !matches(objectName)) continue;
        if (reportedObjects < 512) {
            std::fprintf(f, "\nDISCOVERY_MATCH %s class=%s\n", FullName(obj).c_str(), FullName(obj->cls).c_str());
            ++reportedObjects;
        }
        if (actorObject)
            std::fprintf(f, "  ACTOR %s\n", FullName(obj).c_str());
        UObject* candidateClass = classObject ? obj : obj->cls;
        if (emittedClasses.size() < 64 &&
            std::find(emittedClasses.begin(), emittedClasses.end(), candidateClass) == emittedClasses.end()) {
            emittedClasses.push_back(candidateClass);
            DumpClass(f, candidateClass);
        }
    }
    Log("discovery: wrote %d time/weather/enemy candidate objects and %d candidate classes",
        reportedObjects, static_cast<int>(emittedClasses.size()));
    std::fclose(f);
    Log("discovery: reflection report written to %s", Narrow(path).c_str());
}

UObject* SpawnMeshActor(UObject* context, const FVector& at);

bool DiscoverDebug(UObject* pawn) {
    auto path = g_basePath + L"-debug.txt";
    FILE* file = _wfopen(path.c_str(), L"w");
    if (!file) {
        g_settingsError = "Cannot write the native debug API report";
        Log("debug: cannot write discovery report");
        return false;
    }
    std::fprintf(file, "CONTEXT pawn=%s controller=%s cheat-manager=%s cheat-class=%s\n",
        FullName(pawn).c_str(), FullName(g_controller).c_str(),
        FullName(Prop(g_controller, "CheatManager")).c_str(), FullName(Prop(g_controller, "CheatClass")).c_str());
    const char* required[] = {"PlayerController", "BendPlayerController", "BendPlayerPawn", "BendPawn",
        "BendGameMode", "GameMode", "GameplayStatics", "AIBlueprintHelperLibrary", "AIController",
        "BendAIController", "BendAIPawn", "BendFreakerPawn", "CheatManager",
        "BrainComponent", "BehaviorTreeComponent", "NavigationSystem"};
    std::vector<UObject*> emitted;
    for (const auto* name : required) {
        if (auto cls = FindClass(name)) {
            emitted.push_back(cls);
            DumpClass(file, cls, false);
        }
    }
    auto classClass = FindClass("Class");
    auto aiPawnClass = FindClass("BendAIPawn");
    auto matches = [](std::string name) {
        std::transform(name.begin(), name.end(), name.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        for (const auto* term : {"cheat", "debug", "spawner", "spawnmanager", "population", "horde", "swarmer"})
            if (name.find(term) != std::string::npos) return true;
        return false;
    };
    int aiCount = 0;
    UObject* nearestAI = nullptr;
    float nearestDistance = 1e12f;
    Call playerAt(pawn, "K2_GetActorLocation");
    FVector player = playerAt.invoke() ? playerAt.get<FVector>("ReturnValue") : FVector{};
    for (int32_t i = 0, count = ObjectCount(); i < count; ++i) {
        auto object = ObjectAt(i);
        if (!IsLive(object) || IsDefaultOrArchetype(object) || !IsLive(object->cls)) continue;
        if (classClass && IsA(object, classClass) && matches(Name(object)) &&
            std::find(emitted.begin(), emitted.end(), object) == emitted.end()) {
            emitted.push_back(object);
            DumpClass(file, object, false);
        }
        if (aiPawnClass && IsA(object, aiPawnClass)) {
            ++aiCount;
            Call location(object, "K2_GetActorLocation");
            float health = 0;
            if (!location.invoke() || !GetProp(object, "Health", health)) {
                std::fprintf(file, "AI unreadable=%s\n", FullName(object).c_str());
                continue;
            }
            auto at = location.get<FVector>("ReturnValue");
            std::fprintf(file, "AI %s health=%.3f at=(%.1f %.1f %.1f) controller=%s mesh=%s\n",
                FullName(object).c_str(), health, at.x, at.y, at.z,
                FullName(Prop(object, "Controller")).c_str(),
                FullName(Prop(Prop(object, "Mesh"), "SkeletalMesh")).c_str());
            float d = (at.x - player.x) * (at.x - player.x) + (at.y - player.y) * (at.y - player.y);
            if (Prop(Prop(object, "Mesh"), "SkeletalMesh") && d < nearestDistance) {
                nearestDistance = d;
                nearestAI = object;
            }
        } else if (matches(Name(object->cls))) {
            std::fprintf(file, "INSTANCE %s\n", FullName(object).c_str());
        }
    }
    if (auto manager = FindWorldManager()) DumpClass(file, manager->cls, true);
    for (const auto* name : {"SkinnedMeshComponent", "PoseableMeshComponent", "SkeletalMeshComponent",
                             "Actor", "BlueprintGeneratedClass", "SkeletalMeshActor", "StaticMeshComponent"})
        if (auto cls = FindClass(name)) DumpClass(file, cls, false);
    auto dumpBones = [&](const char* label, UObject* mesh) {
        BoneTable table;
        if (!IsLive(mesh) || !ReadBoneTable(mesh, table)) {
            std::fprintf(file, "\nBONES %s unavailable\n", label);
            return;
        }
        std::fprintf(file, "\nBONES %s %s mesh=%s count=%zu\n", label, FullName(mesh).c_str(),
                     FullName(table.asset).c_str(), table.names.size());
        for (size_t b = 0; b < table.names.size(); ++b)
            std::fprintf(file, "  %zu %s parent=%d\n", b, NameString(table.names[b].index).c_str(), table.parents[b]);
        PoseReader reader;
        std::vector<BonePose> pose;
        double start = Now();
        bool read = reader.Read(mesh, table, table.names.size(), pose);
        std::fprintf(file, "POSEREAD %s ok=%d bones=%zu ms=%.3f\n", label, read, pose.size(), (Now() - start) * 1000);
        for (size_t b = 0; read && b < pose.size() && b < 4; ++b)
            std::fprintf(file, "  %zu t=(%.2f %.2f %.2f) q=(%.3f %.3f %.3f %.3f)\n", b, pose[b].t.x, pose[b].t.y,
                         pose[b].t.z, pose[b].q[0], pose[b].q[1], pose[b].q[2], pose[b].q[3]);
    };
    dumpBones("player", Prop(pawn, "Mesh"));
    if (IsLive(g_localBike)) {
        dumpBones("bike", Prop(g_localBike, "VehicleMesh"));
        auto sceneClass = FindClass("SceneComponent");
        for (int32_t i = 0, n = ObjectCount(); i < n; ++i) {
            auto o = ObjectAt(i);
            if (!o || o->outer != g_localBike || !IsLive(o) || !IsA(o, sceneClass)) continue;
            Call visible(o, "IsVisible");
            int vis = visible.invoke() ? visible.get<bool>("ReturnValue") : -1;
            FName socket{};
            GetProp(o, "AttachSocketName", socket);
            std::fprintf(file, "BIKECOMP %s class=%s skel=%s static=%s parent=%s socket=%s master=%s visible=%d\n",
                         Name(o).c_str(), Name(o->cls).c_str(), FullName(Prop(o, "SkeletalMesh")).c_str(),
                         FullName(Prop(o, "StaticMesh")).c_str(), Name(Prop(o, "AttachParent")).c_str(),
                         NameString(socket.index).c_str(), Name(WeakProp(o, "MasterPoseComponent")).c_str(), vis);
        }
        for (auto part : OwnedMeshes(g_nativeBikeMeshes, g_localBike, Now()))
            std::fprintf(file, "BIKEPART %s mesh=%s master=%s anim=%s\n", FullName(part).c_str(),
                         FullName(Prop(part, "SkeletalMesh")).c_str(), Name(WeakProp(part, "MasterPoseComponent")).c_str(),
                         FullName(Prop(part, "AnimBlueprintGeneratedClass")).c_str());
    }
    auto dumpEnemy = [&](const char* label, UObject* enemyPawn) {
            auto enemyMesh = Prop(enemyPawn, "Mesh");
            dumpBones(label, enemyMesh);
            std::fprintf(file, "ENEMYLOOK pawn=%s lookComponent=%s meshLook=%s\n", FullName(enemyPawn).c_str(),
                         FullName(Prop(enemyPawn, "LookComponent")).c_str(), FullName(Prop(enemyMesh, "Look")).c_str());
            if (auto look = Prop(enemyPawn, "LookComponent"); IsLive(look)) {
                DumpClass(file, look->cls, false);
                DumpObjectReferences(file, look);
            }
            DumpObjectReferences(file, enemyPawn);
            for (int32_t i = 0, n = ObjectCount(); i < n; ++i) {
                auto o = ObjectAt(i);
                if (!o || !IsLive(o) || !IsA(o, C.skelMeshComponent)) continue;
                if (o->outer != enemyPawn && Prop(o, "AttachParent") != enemyMesh) continue;
                Call visible(o, "IsVisible");
                std::fprintf(file, "ENEMYPART %s class=%s outer=%s mesh=%s master=%s look=%s visible=%d\n", FullName(o).c_str(),
                             Name(o->cls).c_str(), Name(o->outer).c_str(), FullName(Prop(o, "SkeletalMesh")).c_str(),
                             Name(WeakProp(o, "MasterPoseComponent")).c_str(), FullName(Prop(o, "Look")).c_str(),
                             visible.invoke() ? visible.get<bool>("ReturnValue") : -1);
            }
    };
    for (const auto& enemy : g_debug.enemies)
        if (IsLive(enemy.pawn.get())) {
            dumpEnemy("enemy", enemy.pawn.get());
            break;
        }
    if (IsLive(nearestAI)) {
        std::fprintf(file, "\nNEARESTAI %s distance=%.0f\n", FullName(nearestAI).c_str(), std::sqrt(nearestDistance));
        dumpEnemy("nearest-ai", nearestAI);
    }
    if (auto held = Call(pawn, "GetEquippedItemCurrentlyInHand"); held.invoke()) {
        auto weapon = held.get<UObject*>("ReturnValue");
        std::fprintf(file, "\nWEAPON %s class=%s\n", FullName(weapon).c_str(), IsLive(weapon) ? FullName(weapon->cls).c_str() : "-");
        for (int32_t i = 0, n = IsLive(weapon) ? ObjectCount() : 0; i < n; ++i) {
            auto o = ObjectAt(i);
            if (o && o->outer == weapon && IsLive(o))
                std::fprintf(file, "  WEAPONPART %s class=%s mesh=%s static=%s attach=%s\n", FullName(o).c_str(),
                             Name(o->cls).c_str(), FullName(Prop(o, "SkeletalMesh")).c_str(),
                             FullName(Prop(o, "StaticMesh")).c_str(), Name(Prop(o, "AttachParent")).c_str());
        }
    }
    Call pawnAt(pawn, "K2_GetActorLocation");
    FVector below = pawnAt.invoke() ? pawnAt.get<FVector>("ReturnValue") : FVector{};
    below.z -= 500;
    if (auto test = SpawnMeshActor(pawn, below)) {
        auto playerMesh = Prop(pawn, "Mesh");
        auto created = CreatePoseableComponent(test);
        bool meshSet = created && Call(created, "SetSkeletalMesh").set("NewMesh", Prop(playerMesh, "SkeletalMesh")).invoke();
        PoseWriter writer;
        bool attached = meshSet && writer.Attach(created);
        bool applied = false, matched = false;
        if (attached) {
            BoneTable table;
            PoseReader reader;
            std::vector<BonePose> pose;
            if (ReadBoneTable(playerMesh, table) && reader.Read(playerMesh, table, table.names.size(), pose)) {
                PoseFrame frame;
                frame.names = table.hashes;
                frame.bones = pose;
                applied = writer.Apply(frame);
                Call get(created, "GetBoneTransformByName");
                size_t probe = std::min<size_t>(1, pose.size() - 1);
                get.set("BoneName", table.names[probe]).set<uint8_t>("BoneSpace", 1);
                Call ref(playerMesh, "GetSocketTransform");
                ref.set("InSocketName", table.names[probe]).set<uint8_t>("TransformSpace", 2);
                if (applied && get.invoke() && ref.invoke()) {
                    auto a = get.get<FTransform>("ReturnValue").translation, b = ref.get<FTransform>("ReturnValue").translation;
                    matched = std::fabs(a.x - b.x) + std::fabs(a.y - b.y) + std::fabs(a.z - b.z) < 0.5f;
                    std::fprintf(file, "POSEWRITE probe=%zu poseable=(%.2f %.2f %.2f) source=(%.2f %.2f %.2f)\n", probe,
                                 a.x, a.y, a.z, b.x, b.y, b.z);
                }
            }
        }
        std::fprintf(file, "POSEABLE_SELFTEST created=%s mesh=%d attach=%d offset=%d applied=%d matched=%d\n",
                     FullName(created).c_str(), meshSet, attached, attached ? writer.Offset() : -1, applied, matched);
        Log("debug: poseable self-test created=%d mesh=%d attach=%d applied=%d matched=%d", created != nullptr, meshSet,
            attached, applied, matched);
        Call(test, "K2_DestroyActor").invoke();
    }
    auto poseable = FindClass("PoseableMeshComponent");
    auto bpgc = FindClass("BlueprintGeneratedClass");
    for (int32_t i = 0, count = ObjectCount(); i < count; ++i) {
        auto object = ObjectAt(i);
        if (!object || !IsLive(object->cls)) continue;
        if (poseable && IsA(object, poseable))
            std::fprintf(file, "POSEABLE %s outer=%s\n", FullName(object).c_str(), FullName(object->outer).c_str());
        if (bpgc && IsA(object, bpgc) && IsLive(object)) {
            struct Array { UObject** data; int32_t count, capacity; } templates{};
            if (GetProp(object, "ComponentTemplates", templates) && templates.data && templates.count > 0 &&
                templates.count <= templates.capacity && templates.count < 256)
                for (int t = 0; t < templates.count; ++t)
                    if (poseable && templates.data[t] && IsA(templates.data[t], poseable))
                        std::fprintf(file, "POSEABLE_TEMPLATE %s in %s\n", FullName(templates.data[t]).c_str(),
                                     FullName(object).c_str());
        }
    }
    std::fprintf(file, "\nSUMMARY classes=%llu ai-pawns=%d\n",
        static_cast<unsigned long long>(emitted.size()), aiCount);
    bool written = std::ferror(file) == 0;
    written = std::fclose(file) == 0 && written;
    if (!written) {
        g_settingsError = "Writing the native debug API report failed";
        Log("debug: discovery report write failed");
        return false;
    }
    Log("debug: report %s classes=%llu ai-pawns=%d", Narrow(path).c_str(),
        static_cast<unsigned long long>(emitted.size()), aiCount);
    return true;
}

bool ReadPoseSource(PoseSource& source, UObject* mesh, bool body) {
    if (!IsLive(mesh)) return false;
    auto asset = Prop(mesh, "SkeletalMesh");
    if (mesh != source.mesh || asset != source.asset || !source.table.Valid()) {
        source = PoseSource{};
        if (!ReadBoneTable(mesh, source.table)) return false;
        source.mesh = mesh;
        source.asset = asset;
        if (body) {
            std::vector<std::string> names;
            for (auto name : source.table.names) names.push_back(NameString(name.index));
            source.subset = BodyBoneSubset(names, source.table.parents, g_cfg.poseFace);
            for (int i : source.subset) source.names.push_back(source.table.hashes[i]);
        } else {
            source.names = source.table.hashes;
        }
        Log("pose: streaming %d of %d bones of %s", static_cast<int>(source.names.size()),
            static_cast<int>(source.table.hashes.size()), Name(asset).c_str());
    }
    if (source.names.empty()) return false;
    double start = Now();
    bool read;
    if (source.subset.empty()) {
        read = source.reader.Read(mesh, source.table, source.names.size(), source.bones);
    } else {
        read = source.reader.Read(mesh, source.table, static_cast<size_t>(source.subset.back()) + 1, source.all);
        source.bones.clear();
        if (read)
            for (int i : source.subset) source.bones.push_back(source.all[i]);
    }
    g_poseStats.readTime += Now() - start;
    ++g_poseStats.reads;
    return read;
}

// Streams the evaluated local pose of `mesh`; the receiver drives a poseable copy with it.
void SendPose(PoseKind kind, PoseSource& source, UObject* mesh, uint32_t timeMs, float health, bool withRoot) {
    if (!ReadPoseSource(source, mesh, kind == kPoseBody)) return;
    PoseHeader header{};
    header.kind = kind;
    header.session = g_session;
    header.timeMs = timeMs;
    header.health = std::clamp(health, 0.f, 100000.f);
    size_t real = source.names.size();
    if (withRoot) {
        BonePose root;
        Call rotation(mesh, "K2_GetComponentRotation");
        if (rotation.invoke()) {
            auto r = rotation.get<FRotator>("ReturnValue");
            RotatorToQuat(r.pitch, r.yaw, r.roll, root.q);
            header.yaw = r.yaw;
            source.names.push_back(kRootBoneHash);
            source.bones.push_back(root);
        }
    }
    EncodePose(header, source.names, source.bones, [](const char* packet, size_t size) {
        g_net->SendRaw(packet, static_cast<int>(size));
        ++g_poseStats.sent;
        g_poseStats.bytes += size;
    }, &source.tracker);
    source.names.resize(real);
    source.bones.resize(real);
}

void SendLocalState(UObject* pawn, double now) {
    StatePacket p{};
    p.magic = kMagic;
    p.version = kProtocolVersion;
    p.seq = ++g_seq;
    p.timeMs = static_cast<uint32_t>(static_cast<uint64_t>(now * 1000.0));
    p.session = g_session;
    p.targetSession = g_peer.session;
    p.consent = g_consent;
    p.jacket = static_cast<uint8_t>(g_settings.jacket);
    p.trousers = static_cast<uint8_t>(g_settings.trousers);
    p.capColor = static_cast<uint8_t>(g_settings.capColor);
    p.cap = g_settings.cap;
    if (IsHost() && g_worldState.valid) {
        p.flags |= kWorldState;
        p.worldTimeOfDay = g_worldState.timeOfDay;
        p.worldRelativeTime = g_worldState.relativeTime;
        p.worldWeather = g_worldState.weather;
        p.worldTransitionRate = g_worldState.transitionRate;
    } else if (!IsHost() && g_sleep.Active(now)) {
        p.extra |= kSleeping;
        p.worldTimeOfDay = g_sleep.time;
    }
    p.storyMission = g_mission.id;
    if (g_settings.friendlyFire) p.flags |= kFriendlyFire;
    if (g_settings.motorcycles) p.flags |= kSyncBikes;
    if (g_settings.enemies) p.flags |= kSyncEnemies;
    if (g_cfg.pawnEnemies) p.flags |= kPawnEnemies;
    if (g_cfg.debugTools && g_cfg.crowdDisplay) p.extra |= kCrowdDisplay;
    if (IsHost() && g_separated) p.flags |= kSeparated;
    if (IsHost()) p.flags |= HostOptionFlags(LocalOptions());
    if (g_menuPause.localMenu) p.flags |= kMenuPause;
    if (PassengerSeatOffered(g_settings.passengers, g_mission.flags)) p.flags |= kAcceptPassengers;
    std::snprintf(p.name, sizeof p.name, "%s", session::TruncateUtf8(LocalName(), sizeof p.name - 1).c_str());
    g_damage.Fill(p);
    if (pawn) {
        uint8_t crouched = 0;
        if (GetProp(pawn, "bIsCrouched", crouched) && crouched) p.actions |= kCrouched;
        Call aiming(pawn, "IsAiming");
        if (aiming.invoke() && aiming.get<bool>("ReturnValue")) p.actions |= kAiming;
        Call reloading(pawn, "IsReloading");
        if (reloading.invoke() && reloading.get<bool>("ReturnValue")) p.actions |= kReloading;
        Call flashlight(pawn, "IsUsingFlashlight");
        if (flashlight.invoke() && flashlight.get<bool>("ReturnValue")) p.extra |= kFlashlight;
        Call held(pawn, "GetEquippedItemCurrentlyInHand");
        UObject* weapon = held.invoke() ? held.get<UObject*>("ReturnValue") : nullptr;
        if (IsLive(weapon)) {
            Call crossbow(weapon, "IsCrossbow"), gun(weapon, "IsGun"), melee(weapon, "IsMelee");
            if (crossbow.invoke() && crossbow.get<bool>("ReturnValue")) p.weaponType = kWeaponCrossbow;
            else if (gun.invoke() && gun.get<bool>("ReturnValue")) p.weaponType = kWeaponGun;
            else if (melee.invoke() && melee.get<bool>("ReturnValue")) p.weaponType = kWeaponMelee;
        }
        p.shotSequence = g_localShotSequence;
        static uint8_t lastActions = 0xff, lastWeaponType = 0xff;
        if (g_cfg.discovery && (p.actions != lastActions || p.weaponType != lastWeaponType)) {
            Log("presentation: local actions=0x%x weapon=%u", p.actions, p.weaponType);
            lastActions = p.actions;
            lastWeaponType = p.weaponType;
        }
        UObject* mesh = g_passenger.pawn == pawn && IsLive(g_passengerAvatar.component) ?
            g_passengerAvatar.component : IsA(pawn, C.character) ? Prop(pawn, "Mesh") : nullptr;
        FVector pos{};
        FRotator rot{};
        if (mesh) {
            Call loc(mesh, "K2_GetComponentLocation"), r(mesh, "K2_GetComponentRotation");
            loc.invoke();
            r.invoke();
            pos = loc.get<FVector>("ReturnValue");
            rot = r.get<FRotator>("ReturnValue");
        } else {
            Call loc(pawn, "K2_GetActorLocation"), r(pawn, "K2_GetActorRotation");
            loc.invoke();
            r.invoke();
            pos = loc.get<FVector>("ReturnValue");
            rot = r.get<FRotator>("ReturnValue");
            p.flags |= kInVehicle;
        }
        Call vel(pawn, "GetVelocity");
        vel.invoke();
        FVector v = vel.get<FVector>("ReturnValue");
        FVector origin = WorldOrigin(pawn);
        p.flags |= kHasPawn;
        GetProp(pawn, "Health", p.health);
        // Native lethal damage can leave negative health; the wire uses zero for death.
        if (p.health < 0) p.health = 0;
        Call alive(pawn, "IsAlive");
        if (alive.invoke() && alive.get<bool>("ReturnValue")) p.flags |= kAlive;
        Call mounted(pawn, "IsInVehicle");
        if (mounted.invoke() && mounted.get<bool>("ReturnValue")) p.flags |= kInVehicle;
        if (g_passenger.pawn == pawn) p.flags |= kPassenger | kInVehicle;
        p.pos[0] = pos.x + origin.x;
        p.pos[1] = pos.y + origin.y;
        p.pos[2] = pos.z + origin.z;
        p.yaw = rot.yaw;
        p.pitch = rot.pitch;
        p.vel[0] = v.x;
        p.vel[1] = v.y;
        p.vel[2] = v.z;
        if (g_settings.motorcycles && IsLive(g_localBike)) {
            auto mesh = Prop(g_localBike, "VehicleMesh");
            Call location(mesh, "K2_GetComponentLocation"), rotation(mesh, "K2_GetComponentRotation");
            if (location.invoke() && rotation.invoke()) {
                auto at = location.get<FVector>("ReturnValue");
                auto r = rotation.get<FRotator>("ReturnValue");
                p.flags |= kHasBike;
                p.bikePos[0] = at.x + origin.x;
                p.bikePos[1] = at.y + origin.y;
                p.bikePos[2] = at.z + origin.z;
                p.bikeRotation[0] = r.pitch;
                p.bikeRotation[1] = r.yaw;
                p.bikeRotation[2] = r.roll;
            }
        }
    }
    g_net->Send(p);
    if (!(p.flags & kHasPawn) || now - g_lastRecv >= kPeerTimeout) return;
    SendGear(pawn, now);
    if (now < g_nextPoseSend) return;
    double poseInterval = 1.0 / g_cfg.poseRate;
    g_nextPoseSend += poseInterval;
    if (g_nextPoseSend <= now) g_nextPoseSend = now + poseInterval;
    UObject* mesh = g_passenger.pawn == pawn && IsLive(g_passengerAvatar.component) ? g_passengerAvatar.component :
        IsA(pawn, C.character) ? Prop(pawn, "Mesh") : nullptr;
    if (mesh) SendPose(kPoseBody, g_bodySource, mesh, p.timeMs, p.health, true);
    if (p.flags & kHasBike) SendPose(kPoseBike, g_bikeSource, Prop(g_localBike, "VehicleMesh"), p.timeMs, 0, false);
}

bool g_saveLoading = false, g_loadAfterAdopt = false;
double g_loadStartedAt = 0;
bool g_loadVerificationPending = false;
double g_loadVerificationAt = 0, g_loadVerificationDeadline = 0;
uint32_t g_loadExpectedSignature = 0;
int g_adoptedReloads = 0; // in-place reload attempts for the currently adopted host save

SaveTransferContext TransferContext(double now);

void ReceivePose(const char* data, int len, double now) {
    if (SaveTransferHandle(data, len, TransferContext(now))) return;
    uint32_t magic = 0;
    if (len >= 4) std::memcpy(&magic, data, 4);
    if (magic == kTutorialSyncMagic) {
        TutorialSyncPacket packet{};
        if (!DecodeTutorialSync(data, len, packet) || !g_peer.session ||
            packet.session != g_peer.session || packet.targetSession != g_session)
            return;
        if (packet.sequence == g_tutorialSync.peerSequence) {
            bool sameState = packet.kind == g_tutorialSync.peerKind &&
                (packet.kind == kTutorialClosed || g_tutorialSync.peerAssetPath == packet.assetPath);
            if (sameState) g_tutorialSync.peerReceivedAt = now;
            return;
        }
        if (g_tutorialSync.peerSequence &&
            !NewerSequence(packet.sequence, g_tutorialSync.peerSequence))
            return;
        g_tutorialSync.peerSequence = packet.sequence;
        g_tutorialSync.peerKind = packet.kind;
        g_tutorialSync.peerOpen = packet.kind != kTutorialClosed;
        g_tutorialSync.peerAssetPath = g_tutorialSync.peerOpen ? packet.assetPath : std::string();
        g_tutorialSync.peerReceivedAt = now;
        if (!g_tutorialSync.peerOpen) g_tutorialSync.dismissedPeerSequence = 0;
        Log("tutorial sync: peer %s%s", g_tutorialSync.peerOpen ? "opened " : "closed",
            g_tutorialSync.peerOpen ? g_tutorialSync.peerAssetPath.c_str() : "");
        return;
    }
    if (magic == kEnemyInfoMagic) {
        ReceiveEnemyInfo(data, len, now);
        return;
    }
    if (magic == kCrowdMagic) {
        ReceiveCrowd(data, len, now);
        return;
    }
    if (magic == kVehicleMagic) {
        ReceiveVehicle(data, len, now);
        return;
    }
    if (magic == kGearMagic) {
        ReceiveGear(data, len, now);
        return;
    }
    if (magic == kStoryMagic) {
        ReceiveStory(data, len);
        return;
    }
    if (magic == kObjectiveProgressMagic) {
        ReceiveObjectiveProgress(data, len);
        return;
    }
    if (magic == kObjectiveTextMagic) {
        ReceiveObjectiveText(data, len);
        return;
    }
    if (magic == kCutsceneMagic) {
        ReceiveCutscene(data, len);
        return;
    }
    if (magic == kEnemyMaterialsMagic) {
        ReceiveEnemyMaterials(data, len, now);
        return;
    }
    if (magic == kEnemyScalarsMagic) {
        ReceiveEnemyScalars(data, len, now);
        return;
    }
    if (magic == kEnemyHitMagic) {
        ReceiveEnemyHit(data, len, now);
        return;
    }
    if (magic == kPartnerStrikeMagic) {
        ReceivePartnerStrike(data, len);
        return;
    }
    if (magic == kEnemyMotionMagic) {
        ReceiveEnemyMotion(data, len, now);
        return;
    }
    if (magic == kEnemyEventMagic) {
        ReceiveEnemyEvent(data, len, now);
        return;
    }
    PosePacket packet;
    if (!DecodePose(data, len, packet) || packet.header.session != g_peer.session || !g_peer.session) {
        ++g_poseStats.rejected;
        return;
    }
    ++g_poseStats.received;
    if (packet.header.kind == kPoseBody && g_bodyPoses.Push(packet, now)) g_lastBodyPose = now;
    else if (packet.header.kind == kPoseBike && g_bikePoses.Push(packet, now)) g_lastBikePose = now;
    else if (packet.header.kind == kPoseEnemy) ReceiveEnemyPose(packet, now);
}

void ReceiveRemote(double now) {
    StatePacket p;
    auto other = [now](const char* data, int len) { ReceivePose(data, len, now); };
    for (int budget = 0; budget < 64 && g_net->Receive(p, other); ++budget) {
        if (p.extra & kLeaving) {
            // A goodbye from the current partner ends the link now instead of after the timeout.
            if (g_peer.session && p.session == g_peer.session && now - g_lastRecv <= kPeerTimeout) {
                Log("peer %s is leaving the session", p.name);
                g_lastRecv = -100;
                if (IsGuest()) g_hostSaidBye = true;
            }
            continue;
        }
        bool reconnect = now - g_lastRecv > kPeerTimeout || p.session != g_peer.session;
        if (!reconnect && !NewerSequence(p.seq, g_lastRemoteSeq)) continue;
        if (IsGuest() && !UpdateGuestSaveProtection(HostOptions(p.flags).hostSave)) {
            Log("save guard: refused unprotected host state before processing other packets");
            return;
        }
        if (reconnect) {
            ++g_consent;
            g_tutorialSync.peerOpen = false;
            g_tutorialSync.peerAssetPath.clear();
            g_tutorialSync.peerSequence = 0;
            g_tutorialSync.peerKind = kTutorialClosed;
            g_tutorialSync.peerReceivedAt = -1e9;
            g_tutorialSync.dismissedPeerSequence = 0;
            g_motion.Clear();
            g_regroup.Reset();
            g_bodyPoses.Clear();
            g_bikePoses.Clear();
            Log("peer %s (%s) connected", p.name, g_net->PeerText().c_str());
            std::string name = g_kind == session::Kind::Steam ? g_steam.PartnerName() : std::string(p.name);
            if (name.empty()) name = "Your partner";
            g_events.Add(name + " connected");
            g_announcedPartner = name;
            DestroyAvatar();  // Rebuild from the player's current look; also a manual "respawn" lever.
            DestroyBike();
            DestroyEnemyReplicas();
        }
        g_lastRecv = now;
        ++g_receivedStates;
        g_lastRemoteSeq = p.seq;
        g_remoteName = g_kind == session::Kind::Steam ? g_steam.PartnerName() : std::string(p.name);
        if ((p.flags ^ g_peer.flags) & kAcceptPassengers)
            Log("passenger: partner %s the passenger seat", p.flags & kAcceptPassengers ? "offers" : "no longer offers");
        g_peer = p;
        UpdateDamageScope(now);
        g_damage.Acknowledge(p);
        ReceiveDamage(p);
        g_regroup.Observe({p.pos[0], p.pos[1], p.pos[2]}, p.flags & kHasPawn, p.flags & kAlive, now);
        if (!g_motion.Push(p, now))
            Log("network: rejected backward motion timestamp session=%u seq=%u time=%u", p.session, p.seq, p.timeMs);
    }
}

bool SampleRemote(double now, Snapshot& out) {
    return g_motion.Sample(now, out);
}

bool WorldTransform(UObject* component, FName socket, FTransform& out) {
    Call world(component, "GetSocketTransform");
    if (!world.set("InSocketName", socket).set("TransformSpace", static_cast<uint8_t>(0)).invoke()) return false;
    out = world.get<FTransform>("ReturnValue");
    for (float f : {out.rotation.x, out.rotation.y, out.rotation.z, out.rotation.w, out.translation.x, out.translation.y,
                    out.translation.z, out.scale.x, out.scale.y, out.scale.z})
        if (!std::isfinite(f)) return false;
    return true;
}

BonePose AsPose(const FTransform& x) {
    BonePose pose;
    pose.q[0] = x.rotation.x;
    pose.q[1] = x.rotation.y;
    pose.q[2] = x.rotation.z;
    pose.q[3] = x.rotation.w;
    NormalizeQuat(pose.q);
    pose.t = x.translation;
    return pose;
}

// PoseWriter fills the poseable's bone array directly, which bypasses the engine's child-transform update, so
// actors mounted on a streamed socket are re-placed from the live socket every tick.
bool FollowSocket(UObject* actor, UObject* parent, FName socket, const BonePose& offset) {
    FTransform at{};
    if (!IsLive(actor) || !IsLive(parent) || !WorldTransform(parent, socket, at)) return false;
    BonePose world = ComposePose(offset, AsPose(at));
    float pitch = 0, yaw = 0, roll = 0;
    QuatToRotator(world.q, pitch, yaw, roll);
    return Call(actor, "K2_SetActorLocationAndRotation").set("NewLocation", world.t)
        .set("NewRotation", FRotator{pitch, yaw, roll}).setBool("bSweep", false).setBool("bTeleport", true).invoke();
}

UObject* SpawnMeshActor(UObject* context, const FVector& at) {
    FTransform xf{};
    xf.rotation = {0, 0, 0, 1};
    xf.translation = at;
    xf.scale = {1, 1, 1};
    Call begin(C.statics, "BeginSpawningActorFromClass");
    begin.set("WorldContextObject", context).set("ActorClass", C.skelMeshActor).set("SpawnTransform", xf);
    begin.setBool("bNoCollisionFail", true);
    if (!begin.invoke()) return nullptr;
    auto actor = begin.get<UObject*>("ReturnValue");
    if (!actor) return nullptr;
    Call finish(C.statics, "FinishSpawningActor");
    finish.set("Actor", actor).set("SpawnTransform", xf);
    finish.invoke();
    Call(actor, "SetActorEnableCollision").setBool("bNewActorEnableCollision", false).invoke();
    return actor;
}

void DestroyMeshAvatar(Avatar& avatar) {
    for (auto a : avatar.parts)
        if (IsLive(a)) Call(a, "K2_DestroyActor").invoke();
    if (IsLive(avatar.actor)) Call(avatar.actor, "K2_DestroyActor").invoke();
    avatar = {};
}

void DestroyAvatar() {
    DestroyGear();
    DestroyMeshAvatar(g_avatar);
    g_remoteAppearance.Clear();
}

bool CopyMeshAppearance(UObject* source, UObject* destination) {
    Call mesh(destination, "SetSkeletalMesh");
    mesh.set("NewMesh", Prop(source, "SkeletalMesh"));
    if (!mesh.invoke()) {
        Log("avatar: SetSkeletalMesh failed");
        return false;
    }
    Call count(source, "GetNumMaterials");
    if (!count.invoke()) {
        Log("avatar: GetNumMaterials failed");
        return false;
    }
    int materials = count.get<int32_t>("ReturnValue");
    if (materials < 0 || materials > 64) {
        Log("avatar: invalid material count %d", materials);
        return false;
    }
    for (int i = 0; i < materials; ++i) {
        Call get(source, "GetMaterial");
        get.set("ElementIndex", i);
        if (!get.invoke()) {
            Log("avatar: GetMaterial failed for slot %d", i);
            return false;
        }
        auto material = get.get<UObject*>("ReturnValue");
        if (!material) continue;
        material = g_localAppearance.BaseMaterial(source, i, material);
        if (!IsLive(material)) {
            Log("avatar: original material unavailable for slot %d", i);
            return false;
        }
        if (!Call(destination, "SetMaterial").set("ElementIndex", i).set("Material", material).invoke()) {
            Log("avatar: SetMaterial failed for slot %d", i);
            return false;
        }
    }
    return true;
}

void DestroyBike() {
    EndPassenger(true);
    for (auto part : g_bike.parts)
        if (IsLive(part)) Call(part, "K2_DestroyActor").invoke();
    if (IsLive(g_bike.actor)) Call(g_bike.actor, "K2_DestroyActor").invoke();
    g_bike = {};
}

// The player's own bike, ridden or parked.
UObject* PlayerVehicle(UObject* pawn) {
    Call mode(C.statics, "GetGameMode");
    if (!mode.set("WorldContextObject", pawn).invoke()) return nullptr;
    auto gameMode = mode.get<UObject*>("ReturnValue");
    auto vehicleClass = Prop(gameMode, "CurrentPlayerVehicle");
    Call vehicle(gameMode, "GetVehicle");
    UObject* bike = vehicleClass && vehicle.set("VehicleClass", vehicleClass).invoke() ? vehicle.get<UObject*>("ReturnValue")
                                                                                       : nullptr;
    return IsLive(bike) ? bike : nullptr;
}

void FindLocalBike(UObject* pawn) {
    UObject* bike = nullptr;
    Call riding(pawn, "GetVehicle");
    if (riding.invoke()) bike = riding.get<UObject*>("ReturnValue");
    if (!IsLive(bike)) bike = PlayerVehicle(pawn);
    bike = IsLive(bike) ? bike : nullptr;
    if (g_localBike != bike) {
        Log("bike: local bike %s", FullName(bike).c_str());
        g_localBike = bike;
        DestroyBike();
    }
}

// Socket-mounted parts hang off whichever chassis body is visible so they follow its bones.
void AttachBikeParts() {
    UObject* chassis = g_bike.posing && IsLive(g_bike.pose) ? g_bike.pose : g_bike.component;
    for (const auto& part : g_bike.attachments) {
        if (part.mastered) continue;
        bool attached = Call(part.actor, "K2_AttachRootComponentTo").set("InParent", chassis).set("InSocketName", part.socket)
            .set("AttachLocationType", static_cast<uint8_t>(2)).invoke() &&
            Call(part.actor, "K2_SetActorRelativeLocation").set("NewRelativeLocation", part.location).invoke() &&
            Call(part.actor, "K2_SetActorRelativeRotation").set("NewRelativeRotation", part.rotation).invoke() &&
            Call(part.actor, "SetActorRelativeScale3D").set("NewRelativeScale", part.scale).invoke();
        if (!attached) Log("bike: could not mount %s at %s", Name(Prop(part.component, "SkeletalMesh")).c_str(),
                           NameString(part.socket.index).c_str());
    }
}

std::vector<UObject*> MasteredBikeParts() {
    std::vector<UObject*> parts;
    for (const auto& part : g_bike.attachments)
        if (part.mastered) parts.push_back(part.component);
    return parts;
}

bool SpawnBike(UObject* pawn, const FVector& at) {
    auto source = Prop(g_localBike, "VehicleMesh");
    if (!IsLive(source)) return false;
    g_bike.actor = SpawnMeshActor(pawn, at);
    g_bike.component = Prop(g_bike.actor, "SkeletalMeshComponent");
    if (!IsLive(g_bike.component) || !CopyMeshAppearance(source, g_bike.component)) {
        Log("bike: failed to clone chassis");
        DestroyBike();
        return false;
    }
    g_bike.source = Prop(source, "SkeletalMesh");
    AttachPoseable(g_bike.actor, g_bike.component, source, g_bike.pose, g_bike.writer, "bike");
    int mastered = 0, mounted = 0;
    for (auto component : OwnedMeshes(g_nativeBikeMeshes, g_localBike, Now())) {
        if (!IsLive(component) || component == source) continue;
        auto mesh = Prop(component, "SkeletalMesh");
        Call visible(component, "IsVisible");
        if (!IsLive(mesh) || !visible.invoke() || !visible.get<bool>("ReturnValue")) continue;
        auto actor = SpawnMeshActor(pawn, at);
        BikePart part;
        part.actor = actor;
        part.component = Prop(actor, "SkeletalMeshComponent");
        if (!IsLive(part.component) || !CopyMeshAppearance(component, part.component)) {
            if (IsLive(actor)) Call(actor, "K2_DestroyActor").invoke();
            Log("bike: could not clone part %s", Name(mesh).c_str());
            DestroyBike();
            return false;
        }
        g_bike.parts.push_back(actor);
        // Parts either share the chassis skeleton (master pose) or are rigid pieces mounted on a chassis socket.
        part.mastered = WeakProp(component, "MasterPoseComponent") == source;
        if (part.mastered) {
            if (!Call(actor, "K2_AttachRootComponentToActor").set("InParentActor", g_bike.actor)
                    .set("AttachLocationType", static_cast<uint8_t>(2)).invoke() ||
                !Call(part.component, "SetMasterPoseComponent").set("NewMasterBoneComponent", g_bike.component).invoke()) {
                Log("bike: could not slave part %s", Name(mesh).c_str());
                DestroyBike();
                return false;
            }
            ++mastered;
        } else {
            GetProp(component, "AttachSocketName", part.socket);
            GetProp(component, "RelativeLocation", part.location);
            GetProp(component, "RelativeRotation", part.rotation);
            GetProp(component, "RelativeScale3D", part.scale);
            if (Prop(component, "AttachParent") != source)
                Log("bike: part %s is mounted on %s; approximating on the chassis", Name(mesh).c_str(),
                    Name(Prop(component, "AttachParent")).c_str());
            ++mounted;
        }
        g_bike.attachments.push_back(part);
    }
    AttachBikeParts();
    auto animation = FindObject("/Game/Vehicles/BikeHero/bike_basic_anim.bike_basic_anim", C.animSequence);
    if (!animation || !Call(g_bike.component, "PlayAnimation").set("NewAnimToPlay", animation)
            .setBool("bLooping", true).invoke() || !Call(g_bike.component, "Stop").invoke()) {
        Log("bike: neutral chassis pose unavailable");
        DestroyBike();
        return false;
    }
    Log("bike: cloned chassis, %d skeleton-shared parts and %d socket-mounted parts; streamed pose %s", mastered, mounted,
        g_bike.pose ? "ready" : "unavailable");
    return true;
}

void UpdateBike(UObject* pawn, double now) {
    Snapshot sample{};
    bool have = g_settings.motorcycles && pawn && now - g_lastRecv < kPeerTimeout &&
                SampleRemote(now, sample) && (sample.flags & kHasBike) && now >= g_localSettledAt;
    FVector origin = WorldOrigin(pawn);
    FVector position{sample.bikePos.x - origin.x, sample.bikePos.y - origin.y, sample.bikePos.z - origin.z};
    if (!have || !IsLive(g_localBike) || VehicleReplicaAt(position)) {
        if (IsLive(g_bike.actor)) DestroyBike();
        return;
    }
    if (IsLive(g_bike.actor) && g_bike.source != Prop(Prop(g_localBike, "VehicleMesh"), "SkeletalMesh")) DestroyBike();
    if (!IsLive(g_bike.actor)) {
        if (now - g_lastBikeSpawn < 2) return;
        g_lastBikeSpawn = now;
        if (!SpawnBike(pawn, position)) return;
    }
    PoseFrame frame;
    bool streamed = g_bike.pose && now - g_lastBikePose < kPoseFresh &&
        g_bikePoses.Sample(g_motion.SenderMs(), frame) && g_bike.writer.Apply(frame);
    bool wasPosing = g_bike.posing;
    SetPosing(streamed, g_bike.posing, g_bike.pose, g_bike.component, MasteredBikeParts());
    if (wasPosing != g_bike.posing) {
        AttachBikeParts();
        Log("bike: %s", g_bike.posing ? "following the partner's streamed chassis" : "chassis stream stale; neutral pose");
    }
    Call(g_bike.actor, "K2_SetActorLocationAndRotation").set("NewLocation", position).set("NewRotation", sample.bikeRotation)
        .setBool("bSweep", false).setBool("bTeleport", true).invoke();
    if (!g_bike.posing) return;
    for (const auto& part : g_bike.attachments) {
        if (part.mastered) continue;
        BonePose offset;
        RotatorToQuat(part.rotation.pitch, part.rotation.yaw, part.rotation.roll, offset.q);
        offset.t = part.location;
        FollowSocket(part.actor, g_bike.pose, part.socket, offset);
    }
}

bool Alive(UObject* pawn) {
    Call alive(pawn, "IsAlive");
    return alive.invoke() && alive.get<bool>("ReturnValue");
}

FName PassengerSocket() {
    struct Array { uint8_t* data; int32_t count, capacity; } seats{};
    auto component = Prop(g_localBike, "SeatsComponent");
    FName socket{};
    if (component && GetProp(component, "SeatSetups", seats) && seats.data &&
        seats.count > 0 && seats.count <= 8 && seats.count <= seats.capacity) {
        for (int i = 0; i < seats.count; ++i) {
            uint8_t driver = 1;
            if (!ReadStructFields(seats.data + i * 0x20, 0x20, {{"BendSeatSetup", "bIsDriverSeat"}}, &driver, sizeof driver)) break;
            if (!(driver & 1) &&
                ReadStructFields(seats.data + i * 0x20, 0x20, {{"BendSeatSetup", "SeatSocketName"}}, &socket, sizeof socket)) break;
        }
    }
    return socket;
}

FName HipBone(UObject* mesh, std::string& names) {
    for (int i = 0; i < 24; ++i) {
        Call bone(mesh, "GetBoneName");
        if (!bone.set("BoneIndex", static_cast<int32_t>(i)).invoke()) break;
        auto name = bone.get<FName>("ReturnValue");
        std::string text = NameString(name.index);
        names += text + " ";
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
        if (text.find("pelvis") != std::string::npos || text.find("hips") != std::string::npos || text == "hip") return name;
    }
    return {};
}

void UpdateDamageScope(double now) {
    bool eligible = g_settings.friendlyFire && g_pawn && Alive(g_pawn) && now >= g_localSettledAt &&
        now - g_lastRecv < kPeerTimeout && (g_peer.flags & kFriendlyFire) && (g_peer.flags & kAlive);
    g_damage.Configure(g_session, g_consent, g_peer, eligible);
    if (g_damage.Expire(now)) {
        g_settingsError = "A friendly-fire event timed out; stopped retrying that attack";
        Log("combat: outgoing damage event expired without acknowledgement");
    }
}

int TraceWorld(const FVector& start, const FVector& end, FVector* impact = nullptr, bool capsule = false,
               UObject* ignore = nullptr) {
    auto library = FindDefaultObject("KismetSystemLibrary");
    UObject* ignored[] = {g_pawn, ignore};
    struct Array { UObject** data; int32_t count, capacity; } actors{ignored, ignore ? 2 : 1, 2};
    Call trace(library, capsule ? "CapsuleTraceSingle_NEW" : "LineTraceSingle_NEW");
    if (capsule) trace.set("Radius", 42.f).set("HalfHeight", 90.f);
    if (!trace.set("WorldContextObject", g_pawn).set("Start", start).set("End", end)
            .set("TraceChannel", static_cast<uint8_t>(0)).setBool("bTraceComplex", !capsule)
            .set("ActorsToIgnore", actors).set("DrawDebugType", static_cast<uint8_t>(0))
            .setBool("bIgnoreSelf", true).invoke()) {
        g_settingsError = "World trace unavailable; unsafe actions are blocked";
        Log("gameplay: world trace invocation failed");
        return -1;
    }
    if (!trace.get<bool>("ReturnValue")) return 0;
    if (impact && !trace.member("OutHit", {{"HitResult", "ImpactPoint"}}, *impact)) return -1;
    return 1;
}

bool DebugError(const char* message) {
    g_settingsError = message;
    Log("debug: ERROR %s", message);
    return false;
}

// A fixed absolute point standing in for a distant partner, so the host can verify streaming alone.
struct StreamDebug {
    bool active = false;
    FVector absolute{};
} g_streamDebug;

constexpr float kDebugFocusMin = 15000.f; // cm; closer debug focuses are covered by the host's own selection

// Host only. The host decides separation for both players, so regional enemy ownership has one owner.
void UpdatePartnerStreaming(double now) {
    bool partner = g_cfg.freeRoam && IsHost() && now - g_lastRecv < kPeerTimeout && (g_peer.flags & kHasPawn);
    bool active = false;
    FVector local{};
    Call me(g_pawn, "K2_GetActorLocation");
    if ((partner || g_streamDebug.active) && IsLive(g_pawn) && me.invoke()) {
        FVector origin = WorldOrigin(g_pawn), at = me.get<FVector>("ReturnValue");
        auto toLocal = [&](float x, float y, float z) { return FVector{x - origin.x, y - origin.y, z - origin.z}; };
        if (partner) {
            FVector peer = toLocal(g_peer.pos[0], g_peer.pos[1], g_peer.pos[2]);
            bool separated = streaming::NextSeparated(g_separated, std::hypot(peer.x - at.x, peer.y - at.y));
            if (separated != g_separated)
                Log("free roam: %s (%.0f m apart)", separated ? "players separated; the guest owns new enemies in its region"
                    : "players reunited; the host owns new enemies", std::hypot(peer.x - at.x, peer.y - at.y) / 100);
            g_separated = separated;
            if (separated) local = peer, active = true;
        }
        if (g_streamDebug.active) {
            local = toLocal(g_streamDebug.absolute.x, g_streamDebug.absolute.y, g_streamDebug.absolute.z);
            active = std::hypot(local.x - at.x, local.y - at.y) > kDebugFocusMin;
        }
    }
    if (!partner && g_separated) {
        g_separated = false;
        Log("free roam: partner gone; the host owns all enemies");
    }
    if (streaming::Installed()) streaming::SetSecondFocus(active, local);
}

bool SetStreamFocus(const std::string& arg) {
    if (arg == "off") {
        g_streamDebug.active = false;
        Log("streaming: debug focus cleared");
        return true;
    }
    float dx = 0, dy = 0;
    if (!streaming::ParseOffsetMeters(arg, dx, dy))
        return DebugError("stream-focus needs \"<east m> <north m>\" within 20 km, or \"off\"");
    Call me(g_pawn, "K2_GetActorLocation");
    if (!IsLive(g_pawn) || !me.invoke()) return DebugError("stream-focus needs a gameplay pawn");
    FVector origin = WorldOrigin(g_pawn), at = me.get<FVector>("ReturnValue");
    g_streamDebug = {true, {at.x + origin.x + dx * 100, at.y + origin.y + dy * 100, at.z + origin.z}};
    Log("streaming: debug focus %.0f m, %.0f m from the host", dx, dy);
    return true;
}

bool ProbePartnerStreaming() {
    auto r = streaming::Report();
    if (!r.installed) return DebugError("stream-probe needs FreeRoam=1 at launch");
    Log("streaming probe: separated=%d active=%d focus=(%.0f, %.0f, %.0f) merges=%llu host=%d partner=%d merged=%d "
        "extra=%d finer=%d one-shot=%d refresh=%.0f m", g_separated, r.active, r.focus.x, r.focus.y, r.focus.z,
        static_cast<unsigned long long>(r.merges), r.primaryVisible, r.secondaryVisible, r.mergedVisible, r.added,
        r.refined, r.forced, r.thresholdMeters);
    if (!IsLive(g_pawn)) return true;
    FVector origin = WorldOrigin(g_pawn), f = r.focus;
    if (!r.active && g_streamDebug.active) {
        f = {g_streamDebug.absolute.x - origin.x, g_streamDebug.absolute.y - origin.y,
             g_streamDebug.absolute.z - origin.z};
    }
    FVector hit{};
    int ground = TraceWorld({f.x, f.y, f.z + 50000}, {f.x, f.y, f.z - 50000}, &hit);
    static UObject* levelClass = FindClass("Level");
    static UObject* aiClass = FindClass("BendAIPawn");
    int levels = 0, ai = 0, controlled = 0;
    for (int32_t i = 0, count = ObjectCount(); i < count; ++i) {
        auto o = ObjectAt(i);
        if (!o || !o->cls || !o->outer || IsDefaultOrArchetype(o) || !IsLive(o)) continue;
        if (o->cls == levelClass) ++levels;
        else if (aiClass && ClassIsA(o->cls, aiClass)) {
            Call where(o, "K2_GetActorLocation");
            if (!where.invoke()) continue;
            auto p = where.get<FVector>("ReturnValue");
            if (std::hypot(p.x - f.x, p.y - f.y) > 15000) continue;
            ++ai;
            controlled += IsLive(Prop(o, "Controller")) && Alive(o);
        }
    }
    Log("streaming probe: ground=%d%s%.0f, loaded levels=%d, AI within 150 m of focus=%d (%d controlled)",
        ground, ground == 1 ? " z=" : " ", ground == 1 ? hit.z : 0.f, levels, ai, controlled);
    return true;
}

// A free spot `distance` beside `center` (a standing actor or an object on the floor) where a player's capsule
// stands on the floor: no wall in between, a floor below and room for a player. Teleporting onto the partner's own
// position or straight up put a guest inside a ceiling once. The capsule height is fixed: measuring it below the
// center gave about 0 for a bedroll, and the capsule then sat in the floor.
bool SpotBeside(const FVector& center, float yaw, FVector& out, float distance = 150, UObject* ignore = nullptr) {
    constexpr float kStand = 100; // capsule half-height 90 plus clearance
    FVector floor{};
    int walled = 0, floorless = 0, crowded = 0;
    // Crowded places (an encampment's fast-travel spot) can leave no room at the first distance.
    for (float reach : {distance, distance * 2, distance * 0.6f}) {
        for (float turn : {90.f, -90.f, 180.f, 45.f, -45.f, 135.f, -135.f, 0.f}) {
            float r = (yaw + turn) * 3.14159265f / 180;
            FVector c{center.x + std::cos(r) * reach, center.y + std::sin(r) * reach, center.z};
            if (TraceWorld({center.x, center.y, center.z + 40}, {c.x, c.y, c.z + 40}, nullptr, false, ignore) != 0) {
                ++walled;
                continue;
            }
            if (TraceWorld({c.x, c.y, c.z + 100}, {c.x, c.y, c.z - 400}, &floor, false, ignore) != 1) {
                ++floorless;
                continue;
            }
            FVector at{c.x, c.y, floor.z + kStand};
            if (TraceWorld(at, {at.x, at.y, at.z + 1}, nullptr, true, ignore) != 0) {
                ++crowded;
                continue;
            }
            out = at;
            return true;
        }
    }
    Log("spot beside: none within %.0f m of (%.0f %.0f %.0f): wall %d, no floor %d, no room %d", distance * 2 / 100,
        center.x, center.y, center.z, walled, floorless, crowded);
    return false;
}

// Relocation the ground at the destination is not loaded for yet: the pawn is held in place until a ground trace
// succeeds. Debug move-by knows no height there; a partner teleport places beside the partner's latest position.
struct PendingMove {
    bool active = false;
    FVector absolute{};
    double started = 0;
    bool partner = false;
} g_move;

bool StartMoveBy(const std::string& arg, double now) {
    float dx = 0, dy = 0;
    if (!streaming::ParseOffsetMeters(arg, dx, dy)) return DebugError("move-by needs \"<east m> <north m>\" within 20 km");
    Call me(g_pawn, "K2_GetActorLocation");
    if (!IsLive(g_pawn) || !me.invoke()) return DebugError("move-by needs a gameplay pawn");
    Call riding(g_pawn, "IsInVehicle");
    if (riding.invoke() && riding.get<bool>("ReturnValue")) return DebugError("Dismount before move-by");
    FVector origin = WorldOrigin(g_pawn), at = me.get<FVector>("ReturnValue");
    g_move = {true, {at.x + origin.x + dx * 100, at.y + origin.y + dy * 100, at.z + origin.z}, now, false};
    Log("move-by: moving %.0f m, %.0f m", dx, dy);
    return true;
}

void StepMoveBy(double now) {
    if (!g_move.active) return;
    // Terrain 1–2 km away took more than 13 s to stream in on the lab PC; a partner teleport waits longer.
    if (now - g_move.started > (g_move.partner ? 60 : 30)) {
        g_move.active = false;
        Log("move-by: gave up; no ground at the destination after %.0f s", now - g_move.started);
        return;
    }
    // A far teleport can make the game save and rebuild the pawn at the held spot; a partner teleport then
    // finishes on the new pawn.
    if (!IsLive(g_pawn)) {
        if (g_move.partner) return;
        g_move.active = false;
        Log("move-by: stopped; the local pawn is gone");
        return;
    }
    FVector origin = WorldOrigin(g_pawn);
    float yaw = 0;
    if (g_move.partner && !g_motion.Empty() && (g_motion.Latest().flags & kHasPawn)) {
        const auto& s = g_motion.Latest();
        g_move.absolute = {s.pos.x, s.pos.y, s.pos.z};
        yaw = s.yaw;
    }
    FVector at{g_move.absolute.x - origin.x, g_move.absolute.y - origin.y, g_move.absolute.z - origin.z};
    FVector hit{};
    bool ground = false, besidePartner = false;
    if (g_move.partner) {
        // The partner stands there, so the floor is just below it; a trace from high above could find a roof.
        ground = TraceWorld({at.x, at.y, at.z + 40}, {at.x, at.y, at.z - 1000}, &hit, true) == 1;
        FVector beside{};
        besidePartner = ground && SpotBeside(at, yaw, beside);
        if (besidePartner) at = beside;
        else if (ground) at.z = hit.z + 120;
        else {
            // Until the ground loads, wait 3 m to the partner's side rather than inside it.
            float radians = (yaw + 90) * 3.14159265f / 180;
            at.x += 300 * std::cos(radians);
            at.y += 300 * std::sin(radians);
        }
    } else {
        // A capsule sweep uses simple collision like the pawn does; a complex line trace stopped on canopy once and
        // the pawn fell to its death.
        ground = TraceWorld({at.x, at.y, at.z + 50000}, {at.x, at.y, at.z - 50000}, &hit, true) == 1;
        if (ground) at.z = hit.z + 120;
    }
    Call(Prop(g_pawn, "CharacterMovement"), "StopMovementImmediately").invoke();
    Call(g_pawn, "K2_SetActorLocation").set("NewLocation", at).setBool("bSweep", false).setBool("bTeleport", true).invoke();
    if (!ground) return;
    g_move.active = false;
    if (g_move.partner) Log("teleported %s partner %s after %.1f s", besidePartner ? "beside" : "on",
                            g_remoteName.c_str(), now - g_move.started);
    else Log("move-by: placed on ground z=%.0f after %.1f s", hit.z, now - g_move.started);
}

bool DebugSetDamageable(bool damageable) {
    if (!IsLive(g_debug.pawn) || !g_debug.damageMask) return DebugError("Debug protection state is unavailable");
    auto property = FindChild(g_debug.pawn->cls, "bCanBeDamaged");
    int offset = property ? PropertyOffset(property) : -1;
    uint8_t current = 0, checked = 0;
    if (offset < 0 || !GetProp(g_debug.pawn, "bCanBeDamaged", current))
        return DebugError("Cannot read the native damage flag");
    // The mask was measured from God(), not guessed; preserve every adjacent bitfield.
    uint8_t updated = DebugMaskedFlag(current, g_debug.damageMask, damageable);
    std::memcpy(reinterpret_cast<uint8_t*>(g_debug.pawn) + offset, &updated, sizeof updated);
    if (!GetProp(g_debug.pawn, "bCanBeDamaged", checked) || checked != updated)
        return DebugError("Could not verify the native damage flag");
    Log("debug: native damageable=%d mask=0x%02x flags=0x%02x", damageable, g_debug.damageMask, checked);
    return true;
}

bool DebugGod(bool enabled) {
    if (!g_debug.damageMask) {
        uint8_t before = 0, after = 0;
        if (!IsLive(g_debug.pawn) || Prop(g_debug.controller, "Pawn") != g_debug.pawn ||
            !GetProp(g_debug.pawn, "bCanBeDamaged", before) ||
            !Call(g_debug.cheats, "God").invoke() || !GetProp(g_debug.pawn, "bCanBeDamaged", after))
            return DebugError("Native God could not be measured; restart before continuing tests");
        g_debug.damageMask = DebugDamageMask(before, after);
        if (!g_debug.damageMask) {
            if (before != after && !Call(g_debug.cheats, "God").invoke())
                Log("debug: ERROR unexpected God flag change could not be reverted");
            return DebugError("Native God did not change exactly one damage flag; protection is unverified");
        }
        g_debug.originalDamageable = (before & g_debug.damageMask) != 0;
    }
    return DebugSetDamageable(!enabled);
}

bool DebugCleanup() {
    for (auto it = g_debug.enemies.begin(); it != g_debug.enemies.end();) {
        auto pawn = it->pawn.get(), controller = it->controller.get();
        if (!it->destroyRequested) {
            if (IsLive(controller)) {
                auto possessed = Prop(controller, "Pawn");
                if (possessed && possessed != pawn)
                    return DebugError("A test controller changed ownership; cleanup stopped without touching its new pawn");
                if (!Call(controller, "K2_DestroyActor").invoke())
                    return DebugError("A test controller could not be destroyed; saving remains blocked");
            }
            if (IsLive(pawn) && !Call(pawn, "K2_DestroyActor").invoke())
                return DebugError("A test pawn could not be destroyed; saving remains blocked");
            it->destroyRequested = true;
        }
        if (!IsLive(pawn) && !IsLive(controller)) it = g_debug.enemies.erase(it);
        else ++it;
    }
    // Actor destruction can complete on a later engine frame; acknowledge only once observed.
    if (!g_debug.enemies.empty()) return false;
    Log("debug: owned test actors cleaned up");
    return true;
}

bool DebugEnd() {
    if (!g_debug.pawn) return true;
    if (!DebugCleanup()) return false;
    if (g_debug.damageMask && IsLive(g_debug.pawn) && !DebugSetDamageable(g_debug.originalDamageable)) return false;
    if (IsLive(g_debug.gameMode)) {
        Call blocked(g_debug.gameMode, "IsSavingBlockedByBlueprint");
        if (!Call(g_debug.gameMode, "SetSavingBlockedByBlueprint")
                .setBool("SavingBlocked", g_debug.originalSavingBlocked).invoke() ||
            !blocked.invoke() || blocked.get<bool>("ReturnValue") != g_debug.originalSavingBlocked)
            return DebugError("Could not restore saving; restart the game before continuing");
    }
    Log("debug: session ended; original damage and saving state restored");
    g_debug = {};
    return true;
}

// Debug sessions block saving and change damage, which a mission's own checkpoint saves and save blocks could
// capture or overwrite, so they normally stay out of missions and cinematics. [Research] DebugInMissions lets a lab
// clone, whose saves are thrown away, test mission content; cinematics stay excluded.
bool DebugWorldAllowed(UObject* manager) {
    if (!g_cfg.debugInMissions) return WorldSyncAllowed(manager);
    Call cinematic(manager, "GetIsCinematicActive");
    return IsLive(manager) && cinematic.invoke() && !cinematic.get<bool>("ReturnValue");
}

bool DebugBegin(double now) {
    if (g_debug.pawn) return DebugError("A debug session is already active; end it first");
    Call riding(g_pawn, "IsInVehicle"), mode(C.statics, "GetGameMode");
    if (!IsLive(g_pawn) || !Alive(g_pawn) || g_passenger.pawn || now < g_localSettledAt ||
        !riding.invoke() || riding.get<bool>("ReturnValue") || !mode.set("WorldContextObject", g_pawn).invoke())
        return DebugError("Debug sessions require a living, settled gameplay pawn on foot, not a passenger");
    auto manager = FindWorldManager();
    if (!DebugWorldAllowed(manager))
        return DebugError("Debug sessions are blocked during missions, cinematics, or unavailable world state");
    if (g_cfg.debugInMissions && !g_mission.code.empty())
        Log("debug: WARNING session during mission '%s' ([Research] DebugInMissions); its saves may capture test state",
            g_mission.code.c_str());
    auto gameMode = mode.get<UObject*>("ReturnValue");
    Call blocked(gameMode, "IsSavingBlockedByBlueprint");
    if (!blocked.invoke()) return DebugError("Cannot capture the original saving state");
    g_debug.pawn = g_pawn;
    g_debug.controller = g_controller;
    g_debug.cheats = Prop(g_controller, "CheatManager");
    g_debug.gameMode = gameMode;
    g_debug.pawnHold = RetainObject(g_pawn);
    g_debug.gameModeHold = RetainObject(gameMode);
    g_debug.originalSavingBlocked = blocked.get<bool>("ReturnValue");
    g_debug.expires = now + 300;
    if (!Call(gameMode, "SetSavingBlockedByBlueprint").setBool("SavingBlocked", true).invoke() ||
        !blocked.invoke() || !blocked.get<bool>("ReturnValue"))
        return DebugError("Saving could not be blocked; no test mutations were permitted, send end to restore");
    Log("debug: session started; saving blocked, previous=%d; expires after 300 seconds without commands",
        g_debug.originalSavingBlocked);
    return true;
}

void DebugStatus(double now) {
    float health = 0;
    if (IsLive(g_pawn) && !GetProp(g_pawn, "Health", health)) {
        DebugError("The player's native health could not be inspected");
        return;
    }
    std::string savingBlocked = "?";
    if (IsLive(g_debug.gameMode)) {
        Call blocked(g_debug.gameMode, "IsSavingBlockedByBlueprint");
        if (blocked.has("ReturnValue") && blocked.invoke())
            savingBlocked = blocked.get<bool>("ReturnValue") ? "true" : "false";
    }
    Log("debug: status active=%d playerHealth=%.3f owned=%llu mission='%s' missionFlags=0x%03x "
        "currentPawn=%s savingBlocked=%s settled=%s", g_debug.pawn != nullptr, health,
        static_cast<unsigned long long>(g_debug.enemies.size()), g_mission.code.c_str(), g_mission.flags,
        g_debug.pawn && g_debug.pawn == g_pawn ? "true" : "false", savingBlocked.c_str(),
        IsLive(g_pawn) && now >= g_localSettledAt ? "true" : "false");
    auto origin = IsLive(g_pawn) ? WorldOrigin(g_pawn) : FVector{};
    for (const auto& enemy : g_debug.enemies) {
        auto pawn = enemy.pawn.get(), controller = enemy.controller.get();
        if (!IsLive(pawn)) { Log("debug: owned pawn is destroyed"); continue; }
        Call where(pawn, "K2_GetActorLocation");
        if (!where.invoke() || !GetProp(pawn, "Health", health)) {
            DebugError("An owned enemy's location or health could not be inspected");
            continue;
        }
        auto at = where.get<FVector>("ReturnValue");
        float dx = at.x + origin.x - enemy.start.x, dy = at.y + origin.y - enemy.start.y;
        auto brain = IsLive(controller) ? Prop(controller, "BrainComponent") : nullptr;
        int running = -1;
        if (IsLive(brain) && FindFunction(brain->cls, "IsRunning")) {
            Call check(brain, "IsRunning");
            if (check.invoke()) running = check.get<bool>("ReturnValue");
        }
        Log("debug: owned=%s health=%.3f at=(%.1f %.1f %.1f) moved=%.1f controller=%s brain=%s running=%d",
            FullName(pawn).c_str(), health, at.x, at.y, at.z, std::sqrt(dx * dx + dy * dy),
            IsLive(controller) ? FullName(controller).c_str() : "none", brain ? FullName(brain).c_str() : "none", running);
    }
}

bool DebugSpawn(size_t count, double now) {
    if (g_debug.enemies.size() + count > kDebugEnemyLimit)
        return DebugError("Test spawn limit is 16 owned enemies; clean up before spawning more");
    auto pawnClass = FindClass("SwarmerPawn_C"), library = FindDefaultObject("AIBlueprintHelperLibrary");
    Call where(g_pawn, "K2_GetActorLocation"), facing(g_pawn, "K2_GetActorRotation");
    if (!pawnClass || !library || !where.invoke() || !facing.invoke())
        return DebugError("Loaded swarmer class, spawn library, or player transform is unavailable");
    auto at = where.get<FVector>("ReturnValue");
    auto rotation = facing.get<FRotator>("ReturnValue");
    float yaw = rotation.yaw * 3.14159265f / 180;
    auto origin = WorldOrigin(g_pawn);
    for (size_t i = 0; i < count; ++i) {
        float forward = 600 + (i / 4) * 180.f, side = (static_cast<int>(i % 4) - 1.5f) * 180.f;
        FVector start{at.x + std::cos(yaw) * forward - std::sin(yaw) * side,
                      at.y + std::sin(yaw) * forward + std::cos(yaw) * side, at.z + 300};
        FVector ground{};
        if (TraceWorld(start, {start.x, start.y, at.z - 1500}, &ground) != 1)
            return DebugError("No verified ground at the test spawn point; any earlier spawns remain owned for cleanup");
        FVector position{ground.x, ground.y, ground.z + 100};
        if (TraceWorld(position, {position.x, position.y, position.z + 1}, nullptr, true) != 0)
            return DebugError("Test spawn clearance is blocked; any earlier spawns remain owned for cleanup");
        Call spawn(library, "SpawnAIFromClass");
        if (!spawn.set("WorldContextObject", g_pawn).set("PawnClass", pawnClass)
                .set("BehaviorTree", static_cast<UObject*>(nullptr)).set("Location", position)
                .set("Rotation", rotation).setBool("bNoCollisionFail", false).invoke())
            return DebugError("Native AI spawn failed; any earlier spawns remain owned for cleanup");
        auto pawn = spawn.get<UObject*>("ReturnValue");
        if (!IsLive(pawn)) return DebugError("Native AI spawn returned no live pawn; no ambient actors were adopted");
        auto controller = Prop(pawn, "Controller");
        // The population system normally assigns a look; bare spawns render nothing without one.
        auto body = Prop(pawn, "Mesh");
        if (IsLive(body) && !Prop(body, "SkeletalMesh")) {
            static UObject* meshClass = FindClass("SkeletalMesh");
            auto look = FindLoadedObject("/Game/Characters/Freaker/Swarmer/parts_combo/swarmer_horde_c.swarmer_horde_c", meshClass);
            bool dressed = look && Call(body, "SetSkeletalMesh").set("NewMesh", look).invoke();
            Log("debug: test pawn look %s", dressed ? "set to the pooled horde swarmer mesh" : "unavailable; it stays invisible");
        }
        g_debug.enemies.push_back({RetainObject(pawn), RetainObject(controller),
            {position.x + origin.x, position.y + origin.y, position.z + origin.z}});
        Log("debug: spawned owned pawn=%s controller=%s", FullName(pawn).c_str(),
            IsLive(controller) ? FullName(controller).c_str() : "none");
        if (!IsLive(controller)) return DebugError("Test pawn has no AI controller; send cleanup before retrying");
    }
    g_debug.reportAt = now + 3;
    DebugStatus(now);
    return true;
}

bool DebugProbe(bool player, bool lethal = false) {
    if (lethal && (player || !IsHost())) return DebugError("Lethal probes are for host-owned test enemies only");
    UObject* target = player ? g_pawn : nullptr;
    bool protectedPlayer = false;
    if (player) {
        uint8_t flags = 0;
        if (!g_debug.damageMask || !GetProp(g_pawn, "bCanBeDamaged", flags))
            return DebugError("Measure native debug protection with god-on or god-off before probing player damage");
        protectedPlayer = !(flags & g_debug.damageMask);
    } else {
        for (const auto& enemy : g_debug.enemies) {
            if (IsLive(enemy.pawn.get()) && Alive(enemy.pawn.get())) { target = enemy.pawn.get(); break; }
        }
    }
    float before = 0, after = 0;
    if (!IsLive(target) || !GetProp(target, "Health", before) || !std::isfinite(before) ||
        before <= (lethal ? 0 : 25))
        return DebugError(lethal ? "Lethal probe requires a live owned test enemy" :
                                  "Damage probe requires a live target with more than 25 health");
    if (lethal) {
        uint8_t role = 0;
        if (!GetProp(target, "Role", role) || role != 3 || before > 100000)
            return DebugError("Lethal probe requires an authoritative owned enemy with bounded health");
    }
    Call damage(C.statics, "ApplyDamage");
    if (!damage.set("DamagedActor", target).set("BaseDamage", lethal ? std::max(100.f, before * 4) : 5.f)
            .set("EventInstigator", g_controller).set("DamageCauser", g_pawn)
            .set("DamageTypeClass", FindClass("DamageType")).invoke())
        return DebugError("Native damage probe failed");
    if (lethal && !IsLive(target)) {
        Log("debug: lethal damage probe destroyed the owned enemy; before=%.3f", before);
        return true;
    }
    if (!GetProp(target, "Health", after) || !std::isfinite(after))
        return DebugError("Native damage probe outcome could not be measured");
    Log("debug: %sdamage probe target=%s before=%.3f after=%.3f",
        lethal ? "lethal " : "", protectedPlayer ? "protected player" : player ? "damageable player" : "owned enemy",
        before, after);
    if (lethal) {
        Call alive(target, "IsAlive");
        if (after > 0 || !alive.invoke() || alive.get<bool>("ReturnValue"))
            return DebugError("Lethal probe did not confirm enemy death; inspect the runtime log");
        return true;
    }
    if (protectedPlayer ? after != before : after >= before)
        return DebugError("Damage probe did not produce the required health outcome; inspect the runtime log");
    return true;
}

// Teleports the first live, authoritative owned test enemy 4 m east so a replication check does not depend on the
// enemy's AI choosing to move.
bool DebugMoveOwnedEnemy() {
    if (!IsHost()) return DebugError("Move owned test enemies on the host only");
    for (const auto& enemy : g_debug.enemies) {
        auto pawn = enemy.pawn.get();
        uint8_t role = 0;
        if (!IsLive(pawn) || !Alive(pawn) || !GetProp(pawn, "Role", role) || role != 3) continue;
        Call where(pawn, "K2_GetActorLocation");
        if (!where.invoke()) return DebugError("Owned test enemy location could not be read");
        FVector from = where.get<FVector>("ReturnValue");
        FVector to{from.x + 400, from.y, from.z};
        if (!Call(pawn, "K2_SetActorLocation").set("NewLocation", to).setBool("bSweep", false)
                 .setBool("bTeleport", true).invoke())
            return DebugError("Owned test enemy could not be moved");
        Call check(pawn, "K2_GetActorLocation");
        FVector now = check.invoke() ? check.get<FVector>("ReturnValue") : from;
        float moved = std::hypot(now.x - from.x, now.y - from.y) / 100;
        Log("debug: moved owned enemy %s %.1f m to (%.0f %.0f %.0f)", Name(pawn).c_str(), moved, now.x, now.y, now.z);
        if (moved < 3) return DebugError("Owned test enemy did not move; inspect the runtime log");
        return true;
    }
    return DebugError("Moving requires a live authoritative owned test enemy");
}

bool DebugEnemyHealthAllOn() {
    if (!IsHost()) return DebugError("Enable enemy health replication on the host only");
    size_t enabled = 0;
    for (const auto& enemy : g_debug.enemies) {
        auto pawn = enemy.pawn.get();
        if (!IsLive(pawn)) continue;
        uint8_t role = 0;
        if (!GetProp(pawn, "Role", role) || role != 3)
            return DebugError("Owned enemy is not authoritative; no health flag was changed on it");
        bool before = false, after = false;
        if (!ue::GetBoolProp(pawn, "bReplicateHealthToAll", before))
            return DebugError("Owned test enemy has no readable bReplicateHealthToAll property");
        if (!ue::SetBoolProp(pawn, "bReplicateHealthToAll", true) ||
            !ue::GetBoolProp(pawn, "bReplicateHealthToAll", after) || !after)
            return DebugError("Could not enable bReplicateHealthToAll on an owned test enemy");
        Log("debug: %s bReplicateHealthToAll %d -> %d", FullName(pawn).c_str(), before, after);
        ++enabled;
    }
    return enabled ? true : DebugError("Spawn a live owned test enemy first");
}

// Host-only world tests: the client must follow through the regular world-state stream.
bool DebugWorld(bool weather) {
    if (!IsHost()) return DebugError("World tests run on the host; the client follows the host");
    UObject* manager = FindWorldManager();
    WorldSnapshot current{};
    if (!DebugWorldAllowed(manager) || !ReadWorldSnapshot(manager, current))
        return DebugError("World state is unavailable during missions or cinematics");
    if (!weather) {
        float target = std::fmod(current.timeOfDay + 6.0f, 24.0f);
        if (!Call(manager, "SetWorldTimeOfDay").set("TimeOfDay", target).setBool("CanAdvanceDay", false).invoke())
            return DebugError("SetWorldTimeOfDay failed");
        Log("debug: host time %.3f -> %.3f", current.timeOfDay, target);
        return true;
    }
    bool transitioning = true;
    if (!GetProp(manager, "IsWeatherTransitioning", transitioning) || transitioning)
        return DebugError("Weather is transitioning; retry in a moment");
    uint8_t target = static_cast<uint8_t>((current.weather + 1) % 4);
    if (!Call(manager, "SelectWorldWeather").set("NewWeather", target)
            .set("NewWeatherTransitionRate", current.transitionRate).set("RelativeTime", current.relativeTime).invoke())
        return DebugError("SelectWorldWeather failed");
    WorldSnapshot after{};
    ReadWorldSnapshot(manager, after);
    Log("debug: host weather %u -> %u (now %u)", current.weather, target, after.weather);
    return true;
}

void DebugReply(uint32_t request, const std::string& command, bool success) {
    success = success && g_settingsError.empty();
    Log("debug: request=%u command=%s result=%s", request, command.c_str(), success ? "ok" : "error");
    auto result = g_basePath + L"-debug-result.ini";
    auto id = std::to_wstring(request);
    auto message = success ? std::wstring(L"See TheysGone.log for measured details") :
        std::wstring(g_settingsError.begin(), g_settingsError.end());
    bool written = WritePrivateProfileStringW(L"Result", L"State", success ? L"ok" : L"error", result.c_str()) &&
        WritePrivateProfileStringW(L"Result", L"Message", message.c_str(), result.c_str()) &&
        WritePrivateProfileStringW(L"Result", L"Request", id.c_str(), result.c_str());
    if (!written) DebugError("Could not write debug command acknowledgement; inspect the runtime log");
}

bool g_rideTest = false;
bool WriteSnapshot();
void HostLanSession();
void JoinLanSession(const session::LanHost& host);
void HostSteamSession();
void JoinSteamSession(uint64_t lobby);
void RunMenuCommand(const ui::Command& command);
bool PartnerConnected(double now);
bool DebugFastTravel(const std::string& arg);
bool DebugInteract(const std::string& arg);
bool BlackScreenActive();
void ProbeStory();
void ProbeSaves();
bool DivergeStory();

UObject* FindLive(const char* className) {
    static std::unordered_map<std::string, std::pair<UObject*, UObject*>> cache; // class name -> (class, instance)
    auto& [cls, instance] = cache[className];
    if (!cls) cls = FindClass(className);
    if (!cls) return nullptr;
    if (IsLive(instance) && IsA(instance, cls)) return instance;
    instance = nullptr;
    for (int32_t i = 0, n = ObjectCount(); i < n; ++i) {
        auto object = ObjectAt(i);
        if (IsLive(object) && !IsDefaultOrArchetype(object) && IsA(object, cls)) return instance = object;
    }
    return nullptr;
}

// Reloads the newest save in place, the way the game does after a mission failure. For a guest that
// has adopted the host's save, that newest save is the host's.
bool ReloadNewestSave() {
    Call reload(FindLive("BendGameMission"), "ReloadBecauseOfJobFailure");
    if (!reload.ok()) return false;
    reload.set<uint8_t>("Subject", 0);
    reload.set<uint8_t>("Reason", 0);
    reload.setBool("DisplayFailReason", false);
    bool invoked = reload.invoke();
    Log("save reload: ReloadBecauseOfJobFailure invoked=%d returned=%d", invoked, invoked && reload.get<bool>("ReturnValue"));
    return invoked;
}
std::string PartnerName();
void TogglePassenger(double now);

void UpdateDebugTools(double now) {
    if (!g_cfg.debugTools) return;
    static double pollAt = -10;
    if (now < pollAt) return;
    pollAt = now + 0.5;
    if (g_debugPending.request) {
        g_settingsError.clear();
        bool complete = g_debugPending.ending ? DebugEnd() : DebugCleanup();
        if (!complete && g_settingsError.empty() && now < g_debugPending.deadline) return;
        if (!complete && g_settingsError.empty())
            DebugError("Test actor cleanup timed out; saving remains blocked, restart before continuing");
        DebugReply(g_debugPending.request, g_debugPending.command, complete);
        g_debugPending = {};
        return;
    }
    if (g_debug.pawn) {
        Call riding(g_debug.pawn, "IsInVehicle");
        if (g_debug.pawn != g_pawn || !IsLive(g_debug.pawn) || !Alive(g_debug.pawn) ||
            !DebugWorldAllowed(FindWorldManager()) || !riding.invoke() || riding.get<bool>("ReturnValue") ||
            now >= g_debug.expires) {
            if (!DebugEnd()) return;
        }
    }
    if (g_debug.reportAt && now >= g_debug.reportAt) {
        g_debug.reportAt = 0;
        DebugStatus(now);
    }
    auto path = g_basePath + L"-debug.ini";
    uint32_t request = GetPrivateProfileIntW(L"Debug", L"Request", 0, path.c_str());
    if (!g_debugRequests.Accept(request)) return;
    wchar_t raw[64]{};
    GetPrivateProfileStringW(L"Debug", L"Command", L"", raw, 64, path.c_str());
    auto text = Narrow(std::wstring(raw));
    auto command = ParseDebugCommand(text);
    g_settingsError.clear();
    bool success = true;
    if (command == DebugCommand::unknown) success = DebugError("Unknown debug command; only documented commands are allowed");
    else if (command == DebugCommand::inspect) {
        if (IsLive(g_pawn)) success = DiscoverDebug(g_pawn);
        else success = DebugError("Debug inspection requires a gameplay pawn");
    } else if (command == DebugCommand::status) DebugStatus(now);
    else if (command == DebugCommand::continueTitle) {
        success = ui::ContinueTitle();
        if (!success) DebugError("continue-title requires a visible title splash or a title menu with Continue first");
    }
    else if (command == DebugCommand::uiProbe) {
        success = ui::ProbeRuntimeUi();
        if (!success) DebugError("ui-probe found no matching title, main-menu, mission-manager, or UX-testing objects");
    }
    else if (command == DebugCommand::storyProbe) ProbeStory();
    else if (command == DebugCommand::storyDiverge) {
        if (!DivergeStory()) success = DebugError("story-diverge needs a guest with the save sandbox active");
    }
    else if (command == DebugCommand::netListen || command == DebugCommand::netConnect || command == DebugCommand::netDisconnect ||
             command == DebugCommand::netPossess || command == DebugCommand::netTakeover ||
             command == DebugCommand::netDiag || command == DebugCommand::netAuto || command == DebugCommand::netNudge ||
             command == DebugCommand::netInput || command == DebugCommand::netWalk) {
        std::string summary;
        auto ini = g_basePath + L".ini";
        research::SetStreamingRpcDrops(GetPrivateProfileIntW(L"Research", L"DropStreamingStatus", 1, ini.c_str()) != 0,
                                       GetPrivateProfileIntW(L"Research", L"DropLevelVisibility", 1, ini.c_str()) != 0);
        research::SetClientNavigation(GetPrivateProfileIntW(L"Research", L"ClientNavigation", 0, ini.c_str()) != 0);
        research::SetPawnReplication(GetPrivateProfileIntW(L"Research", L"PawnReplication", 0, ini.c_str()) != 0);
        research::SetBendHealthReplication(GetPrivateProfileIntW(L"Research", L"BendHealthReplication", 0, ini.c_str()) != 0);
        research::SetClientPossess(GetPrivateProfileIntW(L"Research", L"ClientPossess", 0, ini.c_str()) != 0);
        research::SetClientAuthoritativePosition(
            GetPrivateProfileIntW(L"Research", L"ClientAuthoritativePosition", 0, ini.c_str()) != 0);
        if (command == DebugCommand::netPossess) {
            wchar_t pawnClass[96]{};
            GetPrivateProfileStringW(L"Research", L"GuestPawnClass", L"", pawnClass, 96, ini.c_str());
            success = research::NetPossess(IsLive(g_pawn) ? g_pawn : nullptr, Narrow(std::wstring(pawnClass)), summary);
        } else if (command == DebugCommand::netTakeover) {
            success = research::NetTakeover(summary);
        } else if (command == DebugCommand::netDiag) {
            success = research::NetDiag(summary);
        } else if (command == DebugCommand::netDisconnect) {
            success = research::NetDisconnect(summary);
        } else if (command == DebugCommand::netAuto) {
            success = research::NetAutonomous(summary);
        } else if (command == DebugCommand::netNudge) {
            success = research::NetNudge(summary);
        } else if (command == DebugCommand::netInput) {
            success = research::NetInput(summary);
        } else if (command == DebugCommand::netWalk) {
            wchar_t target[16]{};
            GetPrivateProfileStringW(L"Research", L"WalkTarget", L"", target, 16, ini.c_str());
            success = research::NetWalk(std::wstring(target) == L"remote",
                                        GetPrivateProfileIntW(L"Research", L"WalkConsume", 0, ini.c_str()) != 0,
                                        summary);
        } else if (command == DebugCommand::netListen) {
            wchar_t controller[96]{}, pawn[96]{};
            GetPrivateProfileStringW(L"Research", L"ControllerClass", L"", controller, 96, (g_basePath + L".ini").c_str());
            GetPrivateProfileStringW(L"Research", L"PawnClass", L"", pawn, 96, (g_basePath + L".ini").c_str());
            bool spectators = GetPrivateProfileIntW(L"Research", L"SpectatorJoin", 0, (g_basePath + L".ini").c_str()) != 0;
            success = research::NetListen(Narrow(std::wstring(controller)), Narrow(std::wstring(pawn)), spectators, summary);
        }
        else {
            // Read at command time so the target can change without a restart: [Research] ConnectUrl=steam.<id>
            wchar_t raw[128]{};
            GetPrivateProfileStringW(L"Research", L"ConnectUrl", L"", raw, 128, (g_basePath + L".ini").c_str());
            auto target = Narrow(std::wstring(raw));
            if (target.empty()) success = DebugError("net-connect needs [Research] ConnectUrl in the INI");
            else success = research::NetConnect(target, summary);
        }
        if (!summary.empty()) Log("research: %s: %s", text.c_str(), summary.c_str());
        if (!success && !summary.empty()) DebugError(summary.c_str());
    }
    else if (command == DebugCommand::hitEnemy) {
        if (!DebugHitEnemy()) success = DebugError("hit-enemy needs a live enemy replica");
    }
    else if (command == DebugCommand::missionWatchOn || command == DebugCommand::missionWatchOff) {
        if (!IsLive(g_pawn)) success = DebugError("mission-watch needs a gameplay pawn");
        else research::MissionWatch(command == DebugCommand::missionWatchOn);
    }
    else if (command == DebugCommand::levelProbe) {
        wchar_t arg[256]{};
        GetPrivateProfileStringW(L"Debug", L"Arg", L"", arg, 256, path.c_str());
        std::string summary;
        success = research::LevelProbe(g_basePath + L"-levels.txt", Narrow(std::wstring(arg)), summary);
        Log("research: %s: %s", text.c_str(), summary.c_str());
        if (!success) DebugError(summary.c_str());
    }
    else if (command == DebugCommand::materialProbe) ProbeCompanionMaterials();
    else if (command == DebugCommand::spawnActor) {
        wchar_t arg[256]{};
        GetPrivateProfileStringW(L"Debug", L"Arg", L"", arg, 256, path.c_str());
        std::string summary;
        if (!IsLive(g_pawn) || !DebugSpawnActor(g_pawn, Narrow(std::wstring(arg)), summary)) success = DebugError(summary.c_str());
        Log("debug: spawn-actor %s", summary.c_str());
    }
    else if (command == DebugCommand::vehicleProbe) {
        if (!IsLive(g_pawn)) success = DebugError("vehicle-probe needs a gameplay pawn");
        else ProbeVehicles(g_pawn);
    }
    else if (command == DebugCommand::vehicleEnter) {
        std::string summary;
        success = DebugEnterBike(summary);
        Log("vehicles: %s", summary.c_str());
        if (!success) DebugError(summary.c_str());
    }
    else if (command == DebugCommand::lookCompanion) {
        if (!LookAtCompanion()) success = DebugError("look-companion needs a companion replica and a player");
    }
    else if (command == DebugCommand::minimapProbe) {
        std::string summary;
        success = research::MinimapProbe(g_basePath + L"-minimap.txt", summary);
        Log("research: %s: %s", text.c_str(), summary.c_str());
        if (!success) DebugError(summary.c_str());
    }
    else if (command == DebugCommand::missionState || command == DebugCommand::missionAct) {
        std::string summary;
        if (command == DebugCommand::missionState) {
            success = research::MissionState(g_basePath + L"-missions.txt", summary);
        } else if (!IsLive(g_pawn)) {
            success = DebugError("mission-act needs a gameplay pawn");
        } else {
            wchar_t arg[256]{};
            GetPrivateProfileStringW(L"Debug", L"Arg", L"", arg, 256, path.c_str());
            bool allowed = GetPrivateProfileIntW(L"Research", L"MissionActions", 0, (g_basePath + L".ini").c_str()) != 0;
            success = research::MissionAct(Narrow(std::wstring(arg)), allowed, summary);
        }
        if (!summary.empty()) Log("research: %s: %s", text.c_str(), summary.c_str());
        if (!success && !summary.empty()) DebugError(summary.c_str());
    }
    else if (command == DebugCommand::streamFocus) {
        wchar_t arg[256]{};
        GetPrivateProfileStringW(L"Debug", L"Arg", L"", arg, 256, path.c_str());
        if (!streaming::Installed()) success = DebugError("stream-focus needs FreeRoam=1 at launch");
        else success = SetStreamFocus(Narrow(std::wstring(arg)));
    }
    else if (command == DebugCommand::streamProbe) success = ProbePartnerStreaming();
    else if (command == DebugCommand::timeProbe) success = ProbeMenuTime();
    else if (command == DebugCommand::crowdProbe) success = CrowdProbe();
    else if (command == DebugCommand::leaveSession) {
        if (g_kind == session::Kind::None && !g_steam.InLobby()) success = DebugError("Not in a session");
        else RunMenuCommand({session::Action::Leave, 0});
    }
    else if (command == DebugCommand::hostLan) {
        HostLanSession();
        if (g_kind != session::Kind::LanHost) success = DebugError("Could not host a LAN game; see the plugin log");
    }
    else if (command == DebugCommand::joinLan) {
        wchar_t arg[64]{};
        GetPrivateProfileStringW(L"Debug", L"Arg", L"", arg, 64, path.c_str());
        session::LanHost host{};
        host.name = Narrow(std::wstring(arg));
        if (!ParseLanAddress(host.name, host.address, host.port)) success = DebugError("join-lan needs <IPv4>:<port>");
        else {
            JoinLanSession(host);
            if (g_kind != session::Kind::LanJoin) success = DebugError("Could not join; UDP is unavailable");
        }
    }
    else if (command == DebugCommand::hostSteam || command == DebugCommand::joinSteam) {
        wchar_t arg[64]{};
        GetPrivateProfileStringW(L"Debug", L"Arg", L"", arg, 64, path.c_str());
        std::string text = Narrow(std::wstring(arg));
        session::Visibility visibility = g_steam.Visibility();
        uint64_t lobby = 0;
        if (!g_steam.Available()) success = DebugError("Steam is unavailable");
        else if (g_steam.Busy()) success = DebugError("Steam is busy; retry");
        else if (command == DebugCommand::hostSteam) {
            if (!text.empty() && !session::ParseVisibility(text, visibility))
                success = DebugError("host-steam takes private, friends or public");
            else {
                g_steam.SetVisibility(visibility);
                HostSteamSession();
            }
        } else if (!ParseSteamLobbyId(text, lobby)) success = DebugError("join-steam needs a Steam lobby ID");
        else JoinSteamSession(lobby);
    }
    else if (command == DebugCommand::snapshot) {
        if (!WriteSnapshot()) success = DebugError("Could not write TheysGone-snapshot.json");
    }
    else if (command == DebugCommand::teleport) {
        if (!PartnerConnected(now)) success = DebugError("No partner to teleport to");
        else RunMenuCommand({session::Action::Teleport, 0});
    }
    else if (command == DebugCommand::saveProbe) ProbeSaves();
    else if (command == DebugCommand::mainMenu) {
        if (!IsLive(g_pawn)) success = DebugError("main-menu needs gameplay");
        else g_returnToTitleAt = now;
    }
    else if (command == DebugCommand::showTutorial || command == DebugCommand::showSimpleTutorial) {
        Call blocked(g_debug.gameMode, "IsSavingBlockedByBlueprint");
        if (g_debug.pawn != g_pawn || !IsLive(g_pawn) ||
            !blocked.invoke() || !blocked.get<bool>("ReturnValue")) {
            success = DebugError("tutorial display requires a protected debug session with saving blocked");
        } else {
            std::string summary;
            uint8_t kind = command == DebugCommand::showTutorial ? kTutorialMulti : kTutorialSimple;
            success = command == DebugCommand::showTutorial ?
                research::ShowTutorialProbe(g_pawn, summary) : research::ShowSimpleTutorialProbe(g_pawn, summary);
            Log("research: %s: %s", text.c_str(), summary.c_str());
            if (success) SyncTutorialDiagnostic(true, kind);
            if (!success) DebugError(summary.c_str());
        }
    }
    else if (command == DebugCommand::closeTutorial) {
        std::string summary;
        success = research::CloseTutorial(summary);
        Log("research: close-tutorial: %s", summary.c_str());
        if (success) SyncTutorialDiagnostic(false);
        if (!success) DebugError(summary.c_str());
    }
    else if (command == DebugCommand::spawnTypes || command == DebugCommand::spawnHorde ||
             command == DebugCommand::wakeHorde) {
        std::string summary;
        if (command == DebugCommand::spawnTypes) success = research::SpawnTypes(summary);
        else if (!IsLive(g_pawn)) summary = text + " needs a gameplay pawn", success = false;
        else {
            wchar_t arg[128]{};
            GetPrivateProfileStringW(L"Debug", L"Arg", L"", arg, 128, path.c_str());
            success = command == DebugCommand::spawnHorde ? research::SpawnHorde(g_pawn, Narrow(std::wstring(arg)), summary)
                                                          : research::WakeHorde(g_pawn, Narrow(std::wstring(arg)), now,
                                                                                TraceWorld, summary);
        }
        Log("research: %s: %s", text.c_str(), summary.c_str());
        if (!success) DebugError(summary.c_str());
    }
    else if (command == DebugCommand::assetRefs) {
        wchar_t arg[128]{};
        GetPrivateProfileStringW(L"Debug", L"Arg", L"", arg, 128, path.c_str());
        std::string summary;
        success = research::AssetReferences(Narrow(std::wstring(arg)), summary);
        Log("research: asset-refs: %s", summary.c_str());
        if (!success) DebugError(summary.c_str());
    }
    else if (command == DebugCommand::animMirrorOn || command == DebugCommand::animMirrorBare ||
             command == DebugCommand::animMirrorNodes || command == DebugCommand::animMirrorPawn ||
             command == DebugCommand::animMirrorOff) {
        std::string summary;
        auto mode = command == DebugCommand::animMirrorPawn  ? research::AnimMirrorMode::pawn
                  : command == DebugCommand::animMirrorNodes ? research::AnimMirrorMode::nodes
                  : command == DebugCommand::animMirrorOn    ? research::AnimMirrorMode::variables
                                                             : research::AnimMirrorMode::bare;
        if (command == DebugCommand::animMirrorOff) success = research::AnimMirrorStop(summary);
        else if (!IsLive(g_pawn)) {
            summary = "anim-mirror needs a gameplay pawn";
            success = false;
        } else {
            wchar_t arg[128]{};
            GetPrivateProfileStringW(L"Debug", L"Arg", L"", arg, 128, path.c_str());
            success = research::AnimMirrorStart(g_pawn, mode, Narrow(std::wstring(arg)), summary);
        }
        Log("research: %s: %s", text.c_str(), summary.c_str());
        if (!success) DebugError(summary.c_str());
    }
    else if (command == DebugCommand::fastTravel) {
        wchar_t arg[256]{};
        GetPrivateProfileStringW(L"Debug", L"Arg", L"", arg, 256, path.c_str());
        success = DebugFastTravel(Narrow(std::wstring(arg)));
    }
    else if (command == DebugCommand::interact) {
        wchar_t arg[256]{};
        GetPrivateProfileStringW(L"Debug", L"Arg", L"", arg, 256, path.c_str());
        success = DebugInteract(Narrow(std::wstring(arg)));
    }
    else if (command == DebugCommand::moveBy) {
        wchar_t arg[256]{};
        GetPrivateProfileStringW(L"Debug", L"Arg", L"", arg, 256, path.c_str());
        success = StartMoveBy(Narrow(std::wstring(arg)), Now());
    }
    else if (command == DebugCommand::reloadSave) {
        if (!ReloadNewestSave()) success = DebugError("No mission manager to reload with");
    } else if (command == DebugCommand::rideTest) {
        g_rideTest = !g_rideTest;
        Log("ride prompt: test prompt %s", g_rideTest ? "on" : "off");
    } else if (command == DebugCommand::dumpReflection || command == DebugCommand::dumpObjects ||
             command == DebugCommand::traceOn || command == DebugCommand::traceOff ||
             command == DebugCommand::netProbe || command == DebugCommand::skinCacheState) {
        std::string summary = "trace running";
        if (command == DebugCommand::dumpReflection)
            success = research::DumpReflection(g_basePath + L"-reflection.txt", summary);
        else if (command == DebugCommand::dumpObjects)
            success = research::DumpObjects(g_basePath + L"-objects.txt", summary);
        else if (command == DebugCommand::netProbe)
            success = research::ProbeNetwork(g_basePath + L"-net.txt", IsLive(g_pawn) ? g_pawn : nullptr, summary);
        else if (command == DebugCommand::skinCacheState)
            success = research::SkinCacheState(summary);
        else if (command == DebugCommand::traceOn) {
            bool suppressConnectedLoading =
                GetPrivateProfileIntW(L"Research", L"SuppressConnectedLoading", 0, (g_basePath + L".ini").c_str()) != 0;
            success = research::TraceStart(suppressConnectedLoading, summary);
        }
        else success = research::TraceStop(g_basePath + L"-trace.txt", summary);
        Log("research: %s: %s", text.c_str(), summary.c_str());
        if (!success) DebugError(summary.c_str());
    } else if (command == DebugCommand::begin) success = DebugBegin(now);
    else if (command == DebugCommand::end || command == DebugCommand::cleanup) {
        if (command == DebugCommand::cleanup && !g_debug.pawn)
            success = DebugError("Send begin before using test tools");
        else {
            g_debugPending = {request, text, now + 10, command == DebugCommand::end};
            return;
        }
    }
    else if (!g_debug.pawn || !IsLive(g_pawn)) success = DebugError("Send begin before using test tools");
    else {
        Call blocked(g_debug.gameMode, "IsSavingBlockedByBlueprint");
        if (!blocked.invoke() || !blocked.get<bool>("ReturnValue"))
            success = DebugError("Saving is no longer blocked; test mutations stopped, send end");
        else switch (command) {
            case DebugCommand::godOn: success = DebugGod(true); break;
            case DebugCommand::godOff: success = DebugGod(false); break;
            case DebugCommand::spawnSingle: success = DebugSpawn(1, now); break;
            case DebugCommand::spawnPack: success = DebugSpawn(kDebugPackSize, now); break;
            case DebugCommand::probePlayer: success = DebugProbe(true); break;
            case DebugCommand::probeEnemy: success = DebugProbe(false); break;
            case DebugCommand::enemyHealthAllOn: success = DebugEnemyHealthAllOn(); break;
            case DebugCommand::killOwnedEnemy: success = DebugProbe(false, true); break;
            case DebugCommand::moveOwnedEnemy: success = DebugMoveOwnedEnemy(); break;
            case DebugCommand::timeShift: success = DebugWorld(false); break;
            case DebugCommand::weatherNext: success = DebugWorld(true); break;
            default: success = DebugError("Debug command is unavailable in the current session"); break;
        }
    }
    if (g_debug.pawn) g_debug.expires = now + 300;
    DebugReply(request, text, success);
}

bool PassengerExitPosition(FVector& destination) {
    if (!IsLive(g_passenger.pawn)) return false;
    Call where(g_passenger.pawn, "K2_GetActorLocation");
    if (!where.invoke()) return false;
    FVector at = where.get<FVector>("ReturnValue");
    for (auto offset : {FVector{200, 0, 0}, FVector{-200, 0, 0}, FVector{0, 200, 0}, FVector{0, -200, 0}}) {
        FVector start{at.x + offset.x, at.y + offset.y, at.z + 300};
        FVector end{start.x, start.y, at.z - 1500};
        FVector ground{};
        if (TraceWorld(start, end, &ground) != 1) continue;
        destination = {ground.x, ground.y, ground.z + 100};
        if (TraceWorld(destination, {destination.x, destination.y, destination.z + 1}, nullptr, true) == 0) return true;
    }
    return false;
}

bool EndPassenger(bool forced) {
    if (!g_passenger.pawn) return true;
    FVector destination{};
    bool samePawn = IsLive(g_passenger.pawn) && g_passenger.pawn == g_pawn;
    Call riding(g_passenger.pawn, "IsInVehicle");
    bool nativeVehicle = samePawn && riding.invoke() && riding.get<bool>("ReturnValue");
    bool safe = !g_passenger.positioned || nativeVehicle || (samePawn && PassengerExitPosition(destination));
    if (!safe && !forced) {
        g_settingsError = "No safe place to dismount; stop the motorcycle on level ground";
        Log("passenger: dismount blocked because no safe ground was found");
        return false;
    }
    auto state = std::move(g_passenger);
    g_passenger = {};
    DestroyMeshAvatar(g_passengerAvatar);
    g_passengerAppearance.Clear();
    bool restored = true;
    for (auto [component, visible] : state.visibility)
        if (IsLive(component) && !Call(component, "SetVisibility").setBool("bNewVisibility", visible)
                .setBool("bPropagateToChildren", false).invoke()) {
            Log("passenger: could not restore native mesh visibility");
            restored = false;
        }
    if (samePawn && state.positioned && !nativeVehicle) {
        if (!safe) {
            FVector origin = WorldOrigin(state.pawn);
            destination = {state.boardingPosition.x - origin.x, state.boardingPosition.y - origin.y,
                           state.boardingPosition.z - origin.z};
            Log("passenger: returning to boarding position because no safe exit was found");
        }
        restored = Call(state.pawn, "K2_SetActorLocation").set("NewLocation", destination)
            .setBool("bSweep", false).setBool("bTeleport", true).invoke() && restored;
    }
    if (state.collisionChanged && !nativeVehicle && IsLive(state.pawn) && Alive(state.pawn))
        restored = Call(state.pawn, "SetActorEnableCollision").setBool("bNewActorEnableCollision", state.collision).invoke() && restored;
    if (state.movementChanged && !nativeVehicle && IsLive(state.movement) && IsLive(state.pawn) && Alive(state.pawn))
        restored = Call(state.movement, "SetMovementMode").set("NewMovementMode", state.movementMode)
            .set("NewCustomMode", state.customMode).invoke() && restored;
    if (state.moveBlocked && IsLive(state.controller))
        restored = Call(state.controller, "SetIgnoreMoveInput").setBool("bNewMoveInput", false).invoke() && restored;
    if (state.saveChanged && IsLive(state.gameMode))
        restored = Call(state.gameMode, "SetSavingBlockedByBlueprint").setBool("SavingBlocked", state.savingBlocked).invoke() && restored;
    if (!restored) {
        g_settingsError = "Passenger state restoration failed; restart the game before continuing";
        Log("passenger: dismounted, but native state restoration was incomplete");
    } else Log("passenger: dismounted; native body, movement, collision, and saving restored");
    return restored;
}


// Offers the native "hold to interact" prompt on the partner's motorcycle.
void UpdateRidePrompt(double now) {
    bool visible = false;
    FVector at{};
    std::string label;
    bool riding = false;
    if (IsLive(g_pawn)) {
        Call inVehicle(g_pawn, "IsInVehicle");
        riding = inVehicle.invoke() && inVehicle.get<bool>("ReturnValue");
    }
    if (g_rideTest && IsLive(g_pawn) && !riding) {
        Call where(g_pawn, "K2_GetActorLocation"), forward(g_pawn, "GetActorForwardVector");
        if (where.invoke() && forward.invoke()) {
            auto p = where.get<FVector>("ReturnValue");
            auto f = forward.get<FVector>("ReturnValue");
            static FVector anchor{};
            static bool anchored = false;
            if (!anchored) anchor = {p.x + f.x * 300, p.y + f.y * 300, p.z}, anchored = true;
            at = anchor;
            visible = true;
            label = "Ride with " + PartnerName();
        }
    } else if (g_passenger.pawn) {
        Call where(g_bike.component, "K2_GetComponentLocation");
        if (IsLive(g_bike.component) && where.invoke()) {
            at = where.get<FVector>("ReturnValue");
            visible = true;
            label = "Get off";
        }
    } else if (IsLive(g_pawn) && !riding && !g_debug.pawn && g_settings.motorcycles && IsLive(g_bike.component) &&
               now - g_lastRecv < kPeerTimeout && (g_peer.flags & kAlive) && (g_peer.flags & kAcceptPassengers) &&
               (g_peer.flags & kInVehicle) && !(g_peer.flags & kPassenger) && now >= g_localSettledAt &&
               g_motion.BikeSpeed() <= 200) {
        constexpr float kPromptRange = 1000; // cm; well beyond the interact's own range
        Call where(g_bike.component, "K2_GetComponentLocation"), me(g_pawn, "K2_GetActorLocation");
        if (where.invoke() && me.invoke()) {
            at = where.get<FVector>("ReturnValue");
            auto mine = me.get<FVector>("ReturnValue");
            float dx = at.x - mine.x, dy = at.y - mine.y, dz = at.z - mine.z;
            if (dx * dx + dy * dy + dz * dz <= kPromptRange * kPromptRange) {
                visible = true;
                label = "Ride with " + PartnerName();
            }
        }
    }
    if (ride::Update(g_pawn, visible, at, label)) {
        if (g_rideTest) Log("ride prompt: test interaction completed");
        else TogglePassenger(now);
    }
}

void TogglePassenger(double now) {
    if (g_passenger.pawn) { EndPassenger(false); return; }
    if (g_debug.pawn) {
        g_settingsError = "End the debug test session before boarding a passenger seat";
        Log("passenger: boarding blocked by the active debug session");
        return;
    }
    if (!g_pawn || !Alive(g_pawn) || !g_settings.motorcycles || !IsLive(g_bike.component) ||
        now - g_lastRecv >= kPeerTimeout || !(g_peer.flags & kAlive) || !(g_peer.flags & kAcceptPassengers) ||
        !(g_peer.flags & kInVehicle) || (g_peer.flags & kPassenger) || now < g_localSettledAt) {
        g_settingsError = "Partner must be riding nearby, with motorcycles and passengers enabled";
        Log("passenger: boarding prerequisites not satisfied");
        return;
    }
    Call riding(g_pawn, "IsInVehicle"), where(g_pawn, "K2_GetActorLocation");
    if (!riding.invoke() || riding.get<bool>("ReturnValue") || !where.invoke()) {
        g_settingsError = "Dismount your own motorcycle before boarding your partner's";
        return;
    }
    auto position = where.get<FVector>("ReturnValue");
    FVector origin = WorldOrigin(g_pawn);
    float dx = position.x + origin.x - g_peer.bikePos[0], dy = position.y + origin.y - g_peer.bikePos[1];
    float dz = position.z + origin.z - g_peer.bikePos[2];
    float speed = g_motion.BikeSpeed();
    if (dx * dx + dy * dy + dz * dz > 450 * 450 || speed > 200) {
        g_settingsError = "Get within 4.5 m and ask your partner to stop before boarding";
        return;
    }
    FName socket = PassengerSocket();
    auto animation = FindObject("/Game/Animation/Deacon/bike/bikeBuddy/bike_basic_control_buddy.bike_basic_control_buddy", C.animSequence);
    Passenger state;
    state.pawn = g_pawn;
    state.controller = g_controller;
    state.mesh = Prop(g_pawn, "Mesh");
    std::string boneNames;
    state.pelvis = HipBone(state.mesh, boneNames);
    state.movement = Prop(g_pawn, "CharacterMovement");
    state.socket = socket;
    std::vector<UObject*> seatMeshes{g_bike.component};
    for (auto part : g_bike.parts) seatMeshes.push_back(Prop(part, "SkeletalMeshComponent"));
    for (auto mesh : seatMeshes) {
        Call hasSocket(mesh, "DoesSocketExist");
        if (hasSocket.set("InSocketName", socket).invoke() && hasSocket.get<bool>("ReturnValue")) {
            state.seatMesh = mesh;
            break;
        }
    }
    state.boardingPosition = {position.x + origin.x, position.y + origin.y, position.z + origin.z};
    Call mode(C.statics, "GetGameMode");
    if (mode.set("WorldContextObject", g_pawn).invoke()) state.gameMode = mode.get<UObject*>("ReturnValue");
    Call blocked(state.gameMode, "IsSavingBlockedByBlueprint"), collision(g_pawn, "GetActorEnableCollision");
    bool movementRead = IsLive(state.movement) && GetProp(state.movement, "MovementMode", state.movementMode) &&
        GetProp(state.movement, "CustomMovementMode", state.customMode);
    bool blockedRead = blocked.invoke(), collisionRead = collision.invoke();
    if (!socket.index || !state.pelvis.index || !animation || !state.seatMesh || !movementRead || state.movementMode != 1 ||
        !blockedRead || !collisionRead) {
        g_settingsError = "Passenger seat or animation unavailable; boarding was not attempted";
        Log("passenger: prerequisites socket=%s mesh=%p animation=%p movement=%d/%u saving=%d collision=%d",
            NameString(socket.index).c_str(), static_cast<void*>(state.seatMesh), static_cast<void*>(animation),
            movementRead, state.movementMode, blockedRead, collisionRead);
        if (!state.pelvis.index) Log("passenger: pelvis bone unavailable; first bones: %s", boneNames.c_str());
        return;
    }
    state.savingBlocked = blocked.get<bool>("ReturnValue");
    state.collision = collision.get<bool>("ReturnValue");
    g_passenger = state;
    bool changed = SpawnAvatar(g_pawn, position, g_passengerAvatar) &&
        Call(g_passengerAvatar.component, "PlayAnimation").set("NewAnimToPlay", animation).setBool("bLooping", true).invoke() &&
        Call(g_passengerAvatar.component, "Stop").invoke() &&
        (g_passenger.saveChanged = Call(state.gameMode, "SetSavingBlockedByBlueprint").setBool("SavingBlocked", true).invoke()) &&
        (g_passenger.moveBlocked = Call(state.controller, "SetIgnoreMoveInput").setBool("bNewMoveInput", true).invoke()) &&
        (g_passenger.movementChanged = Call(state.movement, "SetMovementMode").set("NewMovementMode", static_cast<uint8_t>(0))
            .set("NewCustomMode", static_cast<uint8_t>(0)).invoke()) &&
        (g_passenger.collisionChanged = Call(state.pawn, "SetActorEnableCollision").setBool("bNewActorEnableCollision", false).invoke());
    if (!changed) {
        g_settingsError = "Boarding failed; your original state has been restored";
        EndPassenger(true);
        return;
    }
    g_settingsError.clear();
    Log("passenger: boarded using socket %s and pelvis bone %s", NameString(socket.index).c_str(), NameString(state.pelvis.index).c_str());
}

void UpdatePassenger(double now) {
    if (!g_passenger.pawn) return;
    if (g_passenger.pawn != g_pawn || !IsLive(g_bike.component) || !IsLive(g_passengerAvatar.component) ||
        !Alive(g_pawn) || !g_settings.motorcycles ||
        now - g_lastRecv >= kPeerTimeout || !(g_peer.flags & kAcceptPassengers) || !(g_peer.flags & kAlive) ||
        !(g_peer.flags & kInVehicle) || (g_peer.flags & kPassenger)) {
        EndPassenger(true);
        return;
    }
    Call nativeVehicle(g_pawn, "IsInVehicle");
    bool vehicleKnown = nativeVehicle.invoke();
    if (!vehicleKnown || nativeVehicle.get<bool>("ReturnValue")) {
        g_settingsError = vehicleKnown ? "Native vehicle control took over; passenger attachment ended" :
            "Native vehicle state unavailable; passenger attachment ended";
        EndPassenger(true);
        return;
    }
    Call seat(g_passenger.seatMesh, "GetSocketLocation");
    if (!seat.set("InSocketName", g_passenger.socket).invoke()) { EndPassenger(true); return; }
    auto location = seat.get<FVector>("ReturnValue");
    Snapshot sample{};
    Call hip(g_passengerAvatar.component, "GetSocketTransform");
    if (!SampleRemote(now, sample) || !hip.set("InSocketName", g_passenger.pelvis)
            .set("TransformSpace", static_cast<uint8_t>(2)).invoke()) {
        g_settingsError = "Passenger pose unavailable; dismounting safely";
        EndPassenger(true);
        return;
    }
    // The avatar mesh is its actor root: component space already is actor space.
    auto offset = hip.get<FTransform>("ReturnValue").translation;
    FVector capsule = location;
    location = AlignBoneToSocket(location, offset, sample.yaw);
    static double lastSeatLog = 0;
    if (now - lastSeatLog >= 10) {
        lastSeatLog = now;
        Log("passenger: seat z=%.1f relative hips z=%.1f visual root z=%.1f",
            seat.get<FVector>("ReturnValue").z, offset.z, location.z);
    }
    bool movedPawn = Call(g_pawn, "K2_SetActorLocationAndRotation").set("NewLocation", capsule)
            .set("NewRotation", FRotator{0, sample.yaw + 90, 0})
            .setBool("bSweep", false).setBool("bTeleport", true).invoke();
    if (movedPawn) g_passenger.positioned = true;
    if (!movedPawn || !Call(g_passengerAvatar.actor, "K2_SetActorLocationAndRotation").set("NewLocation", location)
            .set("NewRotation", FRotator{0, sample.yaw, 0})
            .setBool("bSweep", false).setBool("bTeleport", true).invoke()) {
        g_settingsError = "Passenger positioning failed; dismounting safely";
        EndPassenger(true);
        return;
    }
    static double lastAppearance = -10;
    if (now - lastAppearance >= 0.25) {
        lastAppearance = now;
        g_passengerAppearance.Apply(g_passengerAvatar.component, g_settings);
        for (auto part : g_passengerAvatar.parts)
            g_passengerAppearance.Apply(Prop(part, "SkeletalMeshComponent"), g_settings);
        for (auto component : OwnedMeshes(g_characterMeshes, g_pawn, now)) {
            if (!IsLive(component)) continue;
            auto found = std::find_if(g_passenger.visibility.begin(), g_passenger.visibility.end(),
                [component](const auto& entry) { return entry.first == component; });
            if (found == g_passenger.visibility.end()) {
                Call visible(component, "IsVisible");
                if (!visible.invoke()) {
                    g_settingsError = "Native body visibility unavailable; dismounting safely";
                    EndPassenger(true);
                    return;
                }
                g_passenger.visibility.emplace_back(component, visible.get<bool>("ReturnValue"));
            }
            if (!Call(component, "SetVisibility").setBool("bNewVisibility", false)
                    .setBool("bPropagateToChildren", false).invoke()) {
                g_settingsError = "Native body could not be hidden; dismounting safely";
                EndPassenger(true);
                return;
            }
        }
    }
}

void ReceiveDamage(const StatePacket& packet) {
    if (!g_damage.Accept(packet)) return;
    Call location(Prop(g_pawn, "Mesh"), "K2_GetComponentLocation");
    if (!location.invoke() || !Alive(g_pawn) || !(packet.flags & kAlive)) return;
    FVector origin = WorldOrigin(g_pawn);
    FVector position = location.get<FVector>("ReturnValue");
    float dx = position.x + origin.x - packet.pos[0], dy = position.y + origin.y - packet.pos[1];
    float dz = position.z + origin.z - packet.pos[2];
    float range = packet.attackKind == 1 ? 350.f : 50000.f;
    if (dx * dx + dy * dy + dz * dz > range * range) {
        Log("combat: rejected out-of-range attack %u", packet.attackId);
        return;
    }
    float before = 0, after = 0;
    GetProp(g_pawn, "Health", before);
    Call damage(C.statics, "ApplyDamage");
    if (!damage.set("DamagedActor", g_pawn).set("BaseDamage", packet.damage)
            .set("EventInstigator", static_cast<UObject*>(nullptr)).set("DamageCauser", g_avatar.actor)
            .set("DamageTypeClass", FindClass("DamageType")).set("DamagedBodyIndex", static_cast<int32_t>(-1)).invoke()) {
        g_settings.friendlyFire = false;
        ++g_consent;
        g_settingsError = "Native damage failed; friendly fire has been switched off";
        Log("combat: ApplyDamage failed; friendly fire disabled");
        return;
    }
    GetProp(g_pawn, "Health", after);
    Log("combat: received attack=%u kind=%u requested=%.1f applied=%.1f health %.1f -> %.1f",
        packet.attackId, packet.attackKind, packet.damage, damage.get<float>("ReturnValue"), before, after);
}

// Midpoint of the weapon's native hit damage range.
bool WeaponDamage(bool melee, UObject* weapon, float& amount) {
    int32_t minimum = 0, maximum = 0;
    bool read = melee ?
        GetStructField(weapon, "CurWeaponConfig", {{"WeaponData", "MeleeData"}, {"WeaponMeleeData", "MeleeHitDamage"}}, minimum) &&
        GetStructField(weapon, "CurWeaponConfig", {{"WeaponData", "MeleeData"}, {"WeaponMeleeData", "MeleeHitDamageMax"}}, maximum) :
        GetStructField(weapon, "CurWeaponConfig", {{"WeaponData", "CoreData"}, {"WeaponCoreData", "MinHitDamage"}}, minimum) &&
        GetStructField(weapon, "CurWeaponConfig", {{"WeaponData", "CoreData"}, {"WeaponCoreData", "MaxHitDamage"}}, maximum);
    if (!read || minimum <= 0 || maximum < minimum || maximum > 1000) {
        g_settingsError = "Weapon damage data unavailable; attack was not sent";
        Log("combat: invalid native damage range %d..%d for %s", minimum, maximum, FullName(weapon).c_str());
        return false;
    }
    amount = (minimum + maximum) * 0.5f;
    return true;
}

void QueueAttack(bool melee, UObject* weapon) {
    if (!g_pawn || g_passenger.pawn || !g_settings.friendlyFire ||
        Now() < g_localSettledAt || Now() - g_lastRecv >= kPeerTimeout ||
        !(g_peer.flags & kFriendlyFire) || !(g_peer.flags & kAlive) || !Alive(g_pawn)) return;
    if (!IsLive(weapon)) return;
    if (!IsLive(g_avatar.actor) || g_avatar.hidden) return;
    Call rendered(g_avatar.actor, "K2_GetActorLocation");
    if (!rendered.invoke()) return;
    FVector target = rendered.get<FVector>("ReturnValue");
    target.z += 90;
    FVector start{};
    float distance = 0;
    if (melee) {
        Call at(Prop(g_pawn, "Mesh"), "K2_GetComponentLocation"), facing(Prop(g_pawn, "Mesh"), "K2_GetComponentRotation");
        if (!at.invoke() || !facing.invoke()) return;
        start = at.get<FVector>("ReturnValue");
        start.z += 90;
        float dx = target.x - start.x, dy = target.y - start.y, dz = target.z - start.z;
        distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        float yaw = (facing.get<FRotator>("ReturnValue").yaw + 90) * 3.14159265f / 180.f;
        if (distance > 250 || std::fabs(dz) > 140 ||
            dx * std::cos(yaw) + dy * std::sin(yaw) < distance * 0.35f) {
            if (g_cfg.discovery) Log("combat: melee missed partner range=%.0f facing=%.0f", distance,
                dx * std::cos(yaw) + dy * std::sin(yaw));
            return;
        }
    } else {
        auto camera = Prop(g_controller, "PlayerCameraManager");
        Call where(camera, "GetCameraLocation"), rotation(camera, "GetCameraRotation");
        if (!where.invoke() || !rotation.invoke()) return;
        start = where.get<FVector>("ReturnValue");
        auto r = rotation.get<FRotator>("ReturnValue");
        float yaw = r.yaw * 3.14159265f / 180.f, pitch = r.pitch * 3.14159265f / 180.f;
        FVector direction{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)};
        float dx = target.x - start.x, dy = target.y - start.y, dz = target.z - start.z;
        distance = dx * direction.x + dy * direction.y + dz * direction.z;
        if (distance < 0 || distance > 50000) return;
        FVector aim{start.x + distance * direction.x, start.y + distance * direction.y, start.z + distance * direction.z};
        float missX = aim.x - target.x, missY = aim.y - target.y;
        if (missX * missX + missY * missY > 45 * 45 || std::fabs(aim.z - target.z) > 80) {
            if (g_cfg.discovery) Log("combat: shot missed partner horizontal=%.0f vertical=%.0f",
                std::sqrt(missX * missX + missY * missY), aim.z - target.z);
            return;
        }
        target = aim;
    }
    if (TraceWorld(start, target) != 0) {
        if (g_cfg.discovery) Log("combat: world geometry blocked the attack");
        return;
    }
    float amount = 0;
    if (!WeaponDamage(melee, weapon, amount)) return;
    UpdateDamageScope(Now());
    if (!g_damage.Queue(melee ? 1 : 2, amount, Now())) {
        g_settingsError = "Friendly-fire queue unavailable; attack was not sent";
        Log("combat: could not queue damage event");
    } else Log("combat: queued %s damage %.1f from %s", melee ? "melee" : "gunshot", amount, Name(weapon).c_str());
}

void ObserveAttack(UObject* object, UObject* function, void* parameters) {
    static int shotName = FindNameIndex("OnWeaponFired_Event");
    if (object != g_pawn || function->name.index != shotName || !parameters) return;
    if (g_cfg.discovery) Log("combat: real shot observed localConsent=%d peerFlags=0x%x", g_settings.friendlyFire, g_peer.flags);
    UObject* weapon = nullptr;
    if (!ReadEventParam(function, parameters, "Weapon", weapon)) {
        Log("combat: shot event did not expose a weapon");
        return;
    }
    ++g_localShotSequence;
    QueueAttack(false, weapon);
    QueueEnemyHit(false, weapon);
}

void PollMelee() {
    static UObject* lastPawn = nullptr;
    static bool previousWindow = false, previousAttack = false;
    if (lastPawn != g_pawn) {
        lastPawn = g_pawn;
        previousWindow = previousAttack = false;
    }
    if (!g_pawn || (!g_settings.friendlyFire && !HasEnemyReplicas())) { previousWindow = false; return; }
    uint8_t attacking = 0;
    if (!GetProp(g_pawn, "m_bIsInMeleeAttack", attacking) || attacking > 1) {
        g_settingsError = "Melee state unavailable; melee friendly fire is blocked";
        Log("combat: invalid native melee attack state");
        return;
    }
    UObject* weapon = nullptr;
    Call held(g_pawn, "GetEquippedItemCurrentlyInHand");
    if (held.invoke()) weapon = held.get<UObject*>("ReturnValue");
    Call isMelee(weapon, "IsMelee");
    if (!isMelee.invoke() || !isMelee.get<bool>("ReturnValue")) {
        Call knife(g_pawn, "GetBootKnifeWeapon");
        if (knife.invoke()) weapon = knife.get<UObject*>("ReturnValue");
    }
    Call collision(weapon, "IsWeaponCollisionEnabled");
    bool window = attacking && collision.invoke() && collision.get<bool>("ReturnValue");
    if (g_cfg.discovery && (previousAttack != (attacking != 0) || previousWindow != window))
        Log("combat: native melee attack=%u collisionWindow=%d weapon=%s", attacking, window, Name(weapon).c_str());
    if (window && !previousWindow) {
        if (g_settings.friendlyFire) QueueAttack(true, weapon);
        QueueEnemyHit(true, weapon);
    }
    previousWindow = window;
    previousAttack = attacking != 0;
}

bool SpawnAvatar(UObject* localPawn, const FVector& at, Avatar& avatar) {
    auto localMesh = Prop(localPawn, "Mesh");
    auto skeletal = Prop(localMesh, "SkeletalMesh");
    if (!skeletal) return false;
    avatar.actor = SpawnMeshActor(localPawn, at);
    avatar.component = Prop(avatar.actor, "SkeletalMeshComponent");
    if (!avatar.component) {
        Log("avatar: spawn failed");
        DestroyMeshAvatar(avatar);
        return false;
    }
    if (!CopyMeshAppearance(localMesh, avatar.component)) {
        DestroyMeshAvatar(avatar);
        return false;
    }
    // Days Gone characters are modular: clone extra skinned parts and slave them to the body pose.
    for (int32_t i = 0, n = ObjectCount(); i < n; ++i) {
        auto o = ObjectAt(i);
        if (!o || o == localMesh || o->outer != localPawn || !IsA(o, C.skelMeshComponent) || !IsLive(o)) continue;
        auto partMesh = Prop(o, "SkeletalMesh");
        if (!partMesh || !IsCharacterPart(o, localMesh)) continue;
        auto part = SpawnMeshActor(localPawn, at);
        auto comp = Prop(part, "SkeletalMeshComponent");
        if (!comp) {
            Log("avatar: modular part spawn failed");
            if (IsLive(part)) Call(part, "K2_DestroyActor").invoke();
            continue;
        }
        if (!CopyMeshAppearance(o, comp)) {
            Call(part, "K2_DestroyActor").invoke();
            continue;
        }
        if (!Call(part, "K2_AttachRootComponentToActor")
            .set("InParentActor", avatar.actor)
            .set("AttachLocationType", static_cast<uint8_t>(2))
            .invoke() ||
            !Call(comp, "SetMasterPoseComponent").set("NewMasterBoneComponent", avatar.component).invoke()) {
            Log("avatar: modular attachment failed");
            Call(part, "K2_DestroyActor").invoke();
            DestroyMeshAvatar(avatar);
            return false;
        }
        avatar.parts.push_back(part);
        Log("avatar: part %s", Name(partMesh).c_str());
    }
    AttachPoseable(avatar.actor, avatar.component, localMesh, avatar.pose, avatar.writer, "avatar");
    Log("avatar: spawned %s with mesh %s, %d extra parts, streamed pose %s", Name(avatar.actor).c_str(),
        Name(skeletal).c_str(), static_cast<int>(avatar.parts.size()), avatar.pose ? "ready" : "unavailable");
    return true;
}

// Adds a hidden poseable copy of `source` under `actor`; on failure the clip-driven `fallback` stays in use.
void AttachPoseable(UObject* actor, UObject* fallback, UObject* source, UObject*& pose, PoseWriter& writer, const char* label) {
    pose = CreatePoseableComponent(actor);
    if (pose && CopyMeshAppearance(source, pose) && writer.Attach(pose) &&
        Call(pose, "SetVisibility").setBool("bNewVisibility", false).setBool("bPropagateToChildren", false).invoke()) {
        Log("%s: poseable body %s with %d bones (array +0x%x)", label, Name(pose).c_str(),
            static_cast<int>(writer.Table().names.size()),
            writer.Offset());
        return;
    }
    Log("%s: streamed pose unavailable; keeping animation clips", label);
    if (IsLive(pose)) Call(actor, "K2_DestroyComponent").set("Component", pose).invoke();
    if (IsLive(fallback)) Call(fallback, "SetVisibility").setBool("bNewVisibility", true).setBool("bPropagateToChildren", false).invoke();
    pose = nullptr;
    writer.Reset();
}

// Swaps which body renders; slaved parts follow whichever component is visible.
bool SetPosing(bool on, bool& posing, UObject* pose, UObject* fallback, const std::vector<UObject*>& masteredParts) {
    if (on == posing || (on && !IsLive(pose))) return posing;
    posing = on;
    if (IsLive(pose))
        Call(pose, "SetVisibility").setBool("bNewVisibility", on).setBool("bPropagateToChildren", false).invoke();
    Call(fallback, "SetVisibility").setBool("bNewVisibility", !on).setBool("bPropagateToChildren", false).invoke();
    for (auto part : masteredParts)
        Call(part, "SetMasterPoseComponent").set("NewMasterBoneComponent", on ? pose : fallback).invoke();
    return posing;
}

UObject* AvatarBody() {
    return g_avatar.posing && IsLive(g_avatar.pose) ? g_avatar.pose : g_avatar.component;
}

void SetAvatarLight(bool on) {
    if (!IsLive(g_avatar.light) || on == g_avatar.lightOn) return;
    if (Call(g_avatar.light, "SetVisibility").setBool("bNewVisibility", on).setBool("bPropagateToChildren", false).invoke()) {
        g_avatar.lightOn = on;
        Log("avatar: partner flashlight %s", on ? "on" : "off");
    }
}

void SetAvatarHidden(bool hidden) {
    if (g_avatar.hidden == hidden) return;
    g_avatar.hidden = hidden;
    Call(g_avatar.actor, "SetActorHiddenInGame").setBool("bNewHidden", hidden).invoke();
    for (auto a : g_avatar.parts) Call(a, "SetActorHiddenInGame").setBool("bNewHidden", hidden).invoke();
    if (hidden) SetAvatarLight(false);
}

// The spot light inside the local player's own flashlight, used to shape the partner's beam the same way.
UObject* LocalFlashlightBeam(UObject* localPawn) {
    Call get(localPawn, "GetPlayerFlashlight");
    UObject* flashlight = get.invoke() ? get.get<UObject*>("ReturnValue") : nullptr;
    auto spot = FindClass("SpotLightComponent");
    if (!IsLive(flashlight) || !spot) return nullptr;
    for (int32_t i = 0, n = ObjectCount(); i < n; ++i) {
        auto o = ObjectAt(i);
        if (o && o->outer == flashlight && IsLive(o) && IsA(o, spot) && !IsDefaultOrArchetype(o)) return o;
    }
    return nullptr;
}

// Shows the partner's flashlight (StatePacket.extra kFlashlight) as a spot light on the avatar's chest.
void UpdateAvatarFlashlight(UObject* localPawn, bool on) {
    if (on && !IsLive(g_avatar.light)) {
        static double lastAttempt = -10;
        if (g_tickNow - lastAttempt < 5) return;
        lastAttempt = g_tickNow;
        g_avatar.light = CreateRuntimeComponent(g_avatar.actor, "SpotLightComponent");
        g_avatar.lightOn = true; // a new light component starts visible
        if (!g_avatar.light) {
            Log("avatar: could not create the partner's flashlight");
            return;
        }
        float intensity = 5000, inner = 14, outer = 28, radius = 3000;
        auto beam = LocalFlashlightBeam(localPawn);
        if (beam) {
            GetProp(beam, "Intensity", intensity);
            GetProp(beam, "InnerConeAngle", inner);
            GetProp(beam, "OuterConeAngle", outer);
            GetProp(beam, "AttenuationRadius", radius);
        }
        Call(g_avatar.light, "SetIntensity").set("NewIntensity", intensity).invoke();
        Call(g_avatar.light, "SetInnerConeAngle").set("NewInnerConeAngle", inner).invoke();
        Call(g_avatar.light, "SetOuterConeAngle").set("NewOuterConeAngle", outer).invoke();
        Call(g_avatar.light, "SetAttenuationRadius").set("NewRadius", radius).invoke();
        Call(g_avatar.light, "SetCastShadows").setBool("bNewValue", false).invoke();
        // Character meshes face +Y; the avatar actor carries the mesh's rotation.
        Call(g_avatar.light, "K2_SetRelativeLocationAndRotation")
            .set("NewLocation", FVector{0, 20, 140}).set("NewRotation", FRotator{-8, 90, 0})
            .setBool("bSweep", false).setBool("bTeleport", true).invoke();
        Log("avatar: partner flashlight %s (shape from %s: intensity %.0f cone %.0f/%.0f radius %.0f)",
            Name(g_avatar.light).c_str(), beam ? FullName(beam).c_str() : "defaults", intensity, inner, outer, radius);
    }
    SetAvatarLight(on && !g_avatar.hidden);
}

void AnimateAvatar(const Snapshot& s, double now) {
    float speed = std::sqrt(s.vel.x * s.vel.x + s.vel.y * s.vel.y);
    int tier = speed < 30 ? 0 : speed < 250 ? 1 : speed < 520 ? 2 : 3;
    UObject* anim = nullptr;
    bool riding = (s.flags & kInVehicle) != 0;
    if (s.shotSequence && s.shotSequence != g_avatar.lastShotSequence) {
        g_avatar.lastShotSequence = s.shotSequence;
        if (!riding && (s.weaponType == kWeaponGun || s.weaponType == kWeaponCrossbow)) {
            const char* shotPath = s.weaponType == kWeaponCrossbow ?
                "/Game/Animation/Deacon/gun/gun_poses/dcn_gun_fire_crossbow.dcn_gun_fire_crossbow" :
                "/Game/Animation/Deacon/gun/gun_poses/dcn_gun_fire_ak47.dcn_gun_fire_ak47";
            anim = FindObject(shotPath, C.animSequence);
            if (anim) {
                g_avatar.currentAnim = anim;
                g_avatar.shotUntil = now + 0.3;
                Call(g_avatar.component, "PlayAnimation").set("NewAnimToPlay", anim).setBool("bLooping", false).invoke();
                return;
            }
        }
    }
    if (g_avatar.shotUntil > 0) {
        if (now < g_avatar.shotUntil) return;
        g_avatar.shotUntil = 0;
        g_avatar.currentAnim = nullptr;
    }
    if (s.flags & kInVehicle) {
        double started = Now();
        anim = FindObject(s.flags & kPassenger ?
            "/Game/Animation/Deacon/bike/bikeBuddy/bike_basic_control_buddy.bike_basic_control_buddy" :
            "/Game/Animation/Deacon/bike/bike_basic_control.bike_basic_control", C.animSequence);
        g_ridingLookupTime += Now() - started;
        ++g_ridingLookups;
    } else if (speed < 30 && (s.actions & kCrouched)) {
        anim = FindObject((s.actions & kAiming) && s.weaponType != kWeaponNone ?
            "/Game/Animation/Deacon/gun/aimed_locomotion/rifle_aimed_idle_crouch.rifle_aimed_idle_crouch" :
            "/Game/Animation/Deacon/crouch/dcn_idle_crouch.dcn_idle_crouch", C.animSequence);
    } else if (speed < 30 && (s.actions & kAiming) &&
               (s.weaponType == kWeaponGun || s.weaponType == kWeaponCrossbow)) {
        anim = FindObject(s.weaponType == kWeaponGun ?
            "/Game/Animation/Deacon/gun/aimed_locomotion/1lg2h_aimed_idle.1lg2h_aimed_idle" :
            "/Game/Animation/Deacon/gun/aimed_locomotion/pistol_aimed_idle.pistol_aimed_idle", C.animSequence);
    }
    for (int i = tier; i >= 0 && !anim; --i) {
        if (!IsLive(g_anims[i])) g_anims[i] = nullptr;
        anim = g_anims[i];
    }
    if (!anim) {
        const std::string* names[4] = {&g_cfg.animIdle, &g_cfg.animWalk, &g_cfg.animRun, &g_cfg.animSprint};
        for (int i = tier; i >= 0 && !anim; --i) {
            if (names[i]->empty()) continue;
            g_anims[i] = FindObject(names[i]->c_str(), C.animSequence);
            anim = g_anims[i];
        }
    }
    if (!anim || anim == g_avatar.currentAnim) return;
    g_avatar.currentAnim = anim;
    Call(g_avatar.component, "PlayAnimation").set("NewAnimToPlay", anim).setBool("bLooping", true).invoke();
    // These assets encode riding control poses rather than a timed idle loop.
    if ((s.flags & kInVehicle) && !Call(g_avatar.component, "Stop").invoke()) {
        Log("avatar: could not hold the riding control pose");
        g_avatar.currentAnim = nullptr;
    }
}

// Save loads and fast travel swap the player's meshes and play a dissolve-in; a copy taken then never renders.
void TrackLocalAppearance(UObject* localPawn, double now) {
    constexpr double kSettleSeconds = 5.0;
    bool changed = false;
    auto mesh = Prop(Prop(localPawn, "Mesh"), "SkeletalMesh");
    if (mesh != g_localMesh) {
        g_localMesh = mesh;
        changed = true;
    }
    Call where(localPawn, "K2_GetActorLocation");
    if (where.invoke()) {
        auto me = where.get<FVector>("ReturnValue");
        float dx = me.x - g_localPos.x, dy = me.y - g_localPos.y;
        changed |= dx * dx + dy * dy > 5000.f * 5000.f;
        g_localPos = me;
    }
    if (!changed) return;
    g_localSettledAt = now + kSettleSeconds;
    if (IsLive(g_avatar.actor)) {
        Log("avatar: local player reloaded or travelled, rebuilding avatar once settled");
        DestroyAvatar();
    }
}

bool AnchorRemotePassenger(FVector& location, float& yaw, double now) {
    if (!IsLive(g_localBike)) return false;
    if (g_avatar.seatBike != g_localBike || !IsLive(g_avatar.seatMesh)) {
        g_avatar.seatBike = g_localBike;
        g_avatar.seatMesh = nullptr;
        g_avatar.seatSocket = PassengerSocket();
        if (!g_avatar.seatSocket.index) return false;
        for (auto mesh : OwnedMeshes(g_nativeBikeMeshes, g_localBike, now)) {
            if (!IsLive(mesh)) continue;
            Call has(mesh, "DoesSocketExist");
            if (has.set("InSocketName", g_avatar.seatSocket).invoke() && has.get<bool>("ReturnValue")) {
                g_avatar.seatMesh = mesh;
                break;
            }
        }
    }
    if (!g_avatar.pelvis.index) {
        std::string names;
        g_avatar.pelvis = HipBone(AvatarBody(), names);
        if (!g_avatar.pelvis.index) return false;
    }
    Call seat(g_avatar.seatMesh, "GetSocketLocation"), hip(AvatarBody(), "GetSocketTransform");
    Call facing(Prop(g_pawn, "Mesh"), "K2_GetComponentRotation");
    if (!seat.set("InSocketName", g_avatar.seatSocket).invoke() ||
        !hip.set("InSocketName", g_avatar.pelvis).set("TransformSpace", static_cast<uint8_t>(2)).invoke() ||
        !facing.invoke()) return false;
    yaw = facing.get<FRotator>("ReturnValue").yaw;
    location = AlignBoneToSocket(seat.get<FVector>("ReturnValue"), hip.get<FTransform>("ReturnValue").translation, yaw);
    return true;
}

void UpdateAvatar(UObject* localPawn, double now) {
    bool peerAlive = now - g_lastRecv < kPeerTimeout;
    Snapshot s{};
    bool have = peerAlive && SampleRemote(now, s) && (s.flags & kHasPawn);
    if (localPawn) TrackLocalAppearance(localPawn, now);
    if (!localPawn || !have) {
        if (IsLive(g_avatar.actor)) SetAvatarHidden(true);
        return;
    }
    FVector origin = WorldOrigin(localPawn);
    FVector local{s.pos.x - origin.x, s.pos.y - origin.y, s.pos.z - origin.z};
    if (!IsLive(g_avatar.actor)) {
        // Copying the player's look mid-load would capture fade-in materials that never become visible.
        if (now < g_localSettledAt || now - g_lastSpawnAttempt < 2.0) return;
        g_lastSpawnAttempt = now;
        g_avatar = Avatar{};
        if (!SpawnAvatar(localPawn, local, g_avatar)) return;
        g_avatar.lastShotSequence = s.shotSequence;
    }
    PoseFrame frame;
    bool streamed = g_avatar.pose && now - g_lastBodyPose < kPoseFresh &&
        g_bodyPoses.Sample(g_motion.SenderMs(), frame) && g_avatar.writer.Apply(frame);
    std::vector<UObject*> mastered;
    for (auto part : g_avatar.parts) mastered.push_back(Prop(part, "SkeletalMeshComponent"));
    bool wasPosing = g_avatar.posing;
    SetPosing(streamed, g_avatar.posing, g_avatar.pose, g_avatar.component, mastered);
    if (wasPosing != g_avatar.posing) {
        Log("avatar: %s", g_avatar.posing ? "following the partner's streamed skeleton" : "pose stream stale; using animation clips");
        g_avatar.pelvis = {};
        g_avatar.currentAnim = nullptr;
    }
    if (!g_avatar.posing) AnimateAvatar(s, now);
    FRotator facing{0, s.yaw, 0};
    if (g_avatar.posing)
        if (auto root = FindBone(frame, kRootBoneHash)) QuatToRotator(root->q, facing.pitch, facing.yaw, facing.roll);
    if (s.flags & kPassenger) {
        if (!AnchorRemotePassenger(local, s.yaw, now)) {
            constexpr const char* error = "Partner passenger seat unavailable; waiting for the local bike";
            if (g_settingsError != error) Log("passenger: %s", error);
            g_settingsError = error;
            SetAvatarHidden(true);
            return;
        }
        if (g_settingsError == "Partner passenger seat unavailable; waiting for the local bike") g_settingsError.clear();
    }
    // A flashback mission plays in the past on one game; the other player does not belong in it.
    bool flashback = ((g_mission.flags | g_peerMission.flags) & kMissionFlashback) != 0;
    static bool flashbackLogged = false;
    if (flashback != flashbackLogged) {
        flashbackLogged = flashback;
        Log("avatar: partner %s (flashback mission)", flashback ? "hidden" : "shown again");
    }
    if (flashback) {
        SetAvatarHidden(true);
        return;
    }
    SetAvatarHidden(false);
    Call move(g_avatar.actor, "K2_SetActorLocationAndRotation");
    if (s.flags & kPassenger) facing = FRotator{0, s.yaw, 0};
    move.set("NewLocation", local).set("NewRotation", facing);
    bool moved = move.setBool("bSweep", false).setBool("bTeleport", true).invoke();
    UpdateAvatarFlashlight(localPawn, (g_peer.extra & kFlashlight) != 0);
    MenuSettings remoteSettings;
    remoteSettings.jacket = g_peer.jacket;
    remoteSettings.trousers = g_peer.trousers;
    remoteSettings.capColor = g_peer.capColor;
    remoteSettings.cap = g_peer.cap != 0;
    static double lastAppearance = -10;
    if (now - lastAppearance >= 0.25) {
        lastAppearance = now;
        g_remoteAppearance.Apply(g_avatar.component, remoteSettings);
        if (IsLive(g_avatar.pose)) g_remoteAppearance.Apply(g_avatar.pose, remoteSettings);
        for (auto part : g_avatar.parts) g_remoteAppearance.Apply(Prop(part, "SkeletalMeshComponent"), remoteSettings);
    }
    if (now - g_lastStatus >= 10.0) {
        g_lastStatus = now;
        Call at(g_avatar.actor, "K2_GetActorLocation"), me(localPawn, "K2_GetActorLocation");
        at.invoke();
        me.invoke();
        auto a = at.get<FVector>("ReturnValue");
        auto m = me.get<FVector>("ReturnValue");
        // Where the avatar lands on screen tells "not rendered" apart from "outside the camera view".
        Call project(g_controller, "ProjectWorldLocationToScreen");
        project.set("WorldLocation", FVector{a.x, a.y, a.z + 100.f});
        bool onScreen = project.invoke() && project.get<bool>("ReturnValue");
        struct Vec2 { float x, y; } screen = onScreen ? project.get<Vec2>("ScreenLocation") : Vec2{-1, -1};
        Call visible(AvatarBody(), "IsVisible");
        int vis = visible.invoke() ? visible.get<bool>("ReturnValue") : -1;
        Log("status: partner %s at (%.0f %.0f %.0f) moved=%d, avatar at (%.0f %.0f %.0f), you at (%.0f %.0f %.0f) "
            "origin (%.0f %.0f %.0f) anim=%s actions=0x%x weapon=%u shot=%u screen=(%.0f %.0f) visible=%d",
            g_remoteName.c_str(), local.x, local.y, local.z, moved, a.x, a.y, a.z, m.x, m.y, m.z, origin.x, origin.y,
            origin.z, g_avatar.posing ? "streamed" : Name(g_avatar.currentAnim).c_str(), s.actions, s.weaponType, s.shotSequence, screen.x, screen.y, vis);
    }
}

// Enemy replication. Each machine streams the evaluated skeletons of the AI pawns it owns; the other renders
// poseable copies. Replicas have no AI or collision; hits on them are sent to the owner (QueueEnemyHit).
struct EnemySource {
    UObject* pawn = nullptr;
    uint32_t entity = 0;
    UObject* mesh = nullptr;
    UObject* asset = nullptr;
    BoneTable table;
    PoseReader reader;
    PoseTranslationTracker tracker;
    std::vector<int> subset;
    std::vector<uint32_t> names;
    std::vector<BonePose> all, bones;
    std::vector<std::string> paths;
    double lastInfo = -10;
    double onGuest = -1e9; // last time it targeted the partner or the local proxy for them
    double lastMaterials = -10;
    int materialSends = 0;
    bool friendly = false; // a story companion (BendBuddyController): streamed for display only
    standin::Reader standIn; // [Research] PawnEnemies: movement, state and one-shots for the peer's stand-in
    bool wasAlive = true;
    double standInAck = -10; // last time the peer said it shows this enemy as a stand-in
    double diedAt = -1, lastCorpsePose = -10;
    size_t rank = 0;      // position in the distance-sorted selection
    float distanceSq = 0; // to the nearest player; negative for an enemy kept in a fight
    uint32_t updates = 0;
};
struct EnemyReplica {
    UObject* actor = nullptr;
    UObject* pose = nullptr;
    std::vector<UObject*> parts;
    PoseWriter writer;
    PoseBuffer poses;
    std::vector<std::string> paths;
    double lastInfo = -10, lastSpawnAttempt = -10;
    bool missingLogged = false, loadingLogged = false, alive = false;
    bool friendly = false; // the host's story companion: never a hit target
    bool incomplete = false; // built while some mesh parts were still loading
    struct Slot {
        std::string path; // empty: leave the slot as it is
        std::vector<EnemyMaterialScalar> scalars; // the host's runtime overrides; needs a dynamic instance
        bool operator==(const Slot& o) const {
            if (path != o.path || scalars.size() != o.scalars.size()) return false;
            for (size_t i = 0; i < scalars.size(); ++i)
                if (scalars[i].name != o.scalars[i].name || scalars[i].value != o.scalars[i].value) return false;
            return true;
        }
    };
    std::unordered_map<std::string, std::vector<Slot>> materials; // mesh path -> slots
    // mesh path -> per slot, the owner's full scalar set (DMSC); replaces the slot's short list when present
    std::unordered_map<std::string, std::array<std::vector<EnemyMaterialScalar>, kEnemyMaterialSlots>> scalarSets;
    bool materialsPending = false; // some slots still to apply (loading, or a new list arrived)
    double lastMaterialApply = -10;
    FVector at{}; // feet, in local engine coordinates
    // [Research] PawnEnemies: a pawn of the owner's class replaces the poseable mesh once the class is loaded.
    std::string pawnClass;
    std::string look; // the owner's look asset; empty when its mesh has none
    bool lookLogged = false;
    EnemyMotionBuffer motions;
    standin::StandIn standIn;
    double lastStandInAttempt = -10, lastStandInAck = -10;
    bool standInLogged = false;
    bool standInDone = false; // it died: the poseable replica shows the owner's corpse from here on
};
std::vector<EnemySource> g_enemySources;
std::unordered_map<uint32_t, EnemyReplica> g_enemyReplicas;

// Debug: turns the camera to the nearest companion replica, to check it renders.
bool LookAtCompanion() {
    Call self(g_pawn, "K2_GetActorLocation");
    if (!IsLive(g_pawn) || !IsLive(g_controller) || !self.invoke()) return false;
    FVector me = self.get<FVector>("ReturnValue");
    const EnemyReplica* nearest = nullptr;
    float best = 1e30f;
    for (const auto& [entity, replica] : g_enemyReplicas) {
        if (!replica.friendly || !IsLive(replica.actor)) continue;
        float dx = replica.at.x - me.x, dy = replica.at.y - me.y;
        if (dx * dx + dy * dy < best) {
            best = dx * dx + dy * dy;
            nearest = &replica;
        }
    }
    if (!nearest) return false;
    // The camera does not follow SetControlRotation, so the player is moved instead: 6 m behind the replica along
    // the current camera direction, which puts the replica in view.
    Call rotation(Prop(g_controller, "PlayerCameraManager"), "GetCameraRotation");
    float yaw = rotation.invoke() ? rotation.get<FRotator>("ReturnValue").yaw * 3.14159265f / 180.f : 0.f;
    FVector spot{nearest->at.x - std::cos(yaw) * 600.f, nearest->at.y - std::sin(yaw) * 600.f, nearest->at.z + 120.f};
    Call(g_pawn, "K2_SetActorLocation").set("NewLocation", spot).setBool("bSweep", false).setBool("bTeleport", true).invoke();
    Log("debug: placed 6 m from the companion replica (was %.0f m away)", std::sqrt(best) / 100);
    return true;
}
uint32_t g_nextEnemyEntity = 1;
double g_nextEnemySend = 0;
struct EnemyStats {
    uint64_t sent = 0, bytes = 0, infos = 0, reads = 0, applied = 0, rejected = 0;
    double readTime = 0;
} g_enemyStats;
constexpr size_t kEnemyMaxReplicas = kEnemyMaxStandIns + 8; // stand-ins plus companions

bool EnemyReplicationActive(double now) {
    return g_settings.enemies && now - g_lastRecv < kPeerTimeout;
}

bool PlayersSeparated() { return IsHost() ? g_separated : (g_peer.flags & kSeparated) != 0; }

// Enemies kept by their owner across an ownership change (free roam split or reunion), so a fight in
// progress continues instead of the enemies vanishing. The host keeps enemies fighting the guest's stand-in
// when the players split; the guest keeps enemies fighting it when they reunite.
struct KeptEnemy { double since, engaged; };
std::unordered_map<UObject*, KeptEnemy> g_kept;
bool g_wasSeparated = false;
double g_nextHandoffCheck = 0, g_guestPresentAt = -1e9;

// "Package.Asset" path that FindObject resolves on the other machine.
std::string AssetPath(UObject* asset) {
    if (!IsLive(asset) || !asset->outer || asset->outer->outer) return {};
    return Name(asset->outer) + "." + Name(asset);
}

bool TutorialWidgetVisible(UObject* widget) {
    if (!IsLive(widget)) return false;
    Call visible(widget, "IsVisible");
    return visible.invoke() && visible.get<bool>("ReturnValue");
}

UObject* FindTutorialAsset(uint8_t kind, FName name) {
    const char* className = kind == kTutorialMulti ? "BendTutorialMultiData" :
                            kind == kTutorialSimple ? "BendTutorialSimpleData" : nullptr;
    auto dataClass = className ? FindClass(className) : nullptr;
    for (int32_t i = 0; dataClass && i < ObjectCount(); ++i) {
        auto obj = ObjectAt(i);
        if (IsLive(obj) && !IsDefaultOrArchetype(obj) && IsA(obj, dataClass) &&
            IsFullyLoaded(obj) && obj->name.index == name.index && obj->name.number == name.number)
            return obj;
    }
    return nullptr;
}

void SetLocalTutorial(UObject* widget, const std::string& path, uint8_t kind) {
    if (!IsLive(widget) || !ValidTutorialPath(path.c_str()) ||
        (kind != kTutorialMulti && kind != kTutorialSimple))
        return;
    if (!g_tutorialSync.localOpen || g_tutorialSync.assetPath != path || g_tutorialSync.localKind != kind) {
        ++g_tutorialSync.localSequence;
        if (!g_tutorialSync.localSequence) ++g_tutorialSync.localSequence;
        g_tutorialSync.localOpen = true;
        g_tutorialSync.assetPath = path;
        g_tutorialSync.localKind = kind;
        Log("tutorial sync: local opened %s", path.c_str());
    }
    g_tutorialSync.widget = widget;
}

void CloseLocalTutorial(UObject* widget) {
    if (!g_tutorialSync.localOpen || (IsLive(widget) && widget != g_tutorialSync.widget)) return;
    if (g_tutorialSync.peerOpen && g_tutorialSync.localKind == g_tutorialSync.peerKind &&
        g_tutorialSync.assetPath == g_tutorialSync.peerAssetPath)
        g_tutorialSync.dismissedPeerSequence = g_tutorialSync.peerSequence;
    g_tutorialSync.localOpen = false;
    g_tutorialSync.localKind = kTutorialClosed;
    g_tutorialSync.assetPath.clear();
    g_tutorialSync.widget = nullptr;
    ++g_tutorialSync.localSequence;
    if (!g_tutorialSync.localSequence) ++g_tutorialSync.localSequence;
    Log("tutorial sync: local closed");
}

void ObserveTutorialEvent(UObject* obj, UObject* fn, void* parms) {
    if (!IsLive(fn)) return;
    std::string name = Name(fn);
    uint8_t kind = kTutorialClosed;
    UObject* asset = nullptr;
    if (name == "DisplayTutorialMulti" || name == "DisplayTutorialSimple") {
        kind = name == "DisplayTutorialMulti" ? kTutorialMulti : kTutorialSimple;
        if (!ReadEventParam(fn, parms, "DataAsset", asset) || !IsLive(asset)) return;
    } else if (name == "DisplayTutorialMultiByName" || name == "DisplayTutorialSimpleByName") {
        FName tutorialName{};
        kind = name == "DisplayTutorialMultiByName" ? kTutorialMulti : kTutorialSimple;
        if (!ReadEventParam(fn, parms, "TutorialName", tutorialName)) return;
        asset = FindTutorialAsset(kind, tutorialName);
        if (!IsLive(asset)) {
            Log("tutorial sync: could not resolve displayed tutorial name %s", NameString(tutorialName.index).c_str());
            return;
        }
    } else {
        if (obj == g_tutorialSync.widget &&
            (name == "OnTutorialClosedPressed" || name == "OnWidgetClosed" || name == "Destruct"))
            CloseLocalTutorial(obj);
        return;
    }

    UObject* widget = nullptr;
    if (!ReadEventParam(fn, parms, "Widget", widget) || !TutorialWidgetVisible(widget)) return;
    const char* className = kind == kTutorialMulti ? "BendTutorialMultiData" : "BendTutorialSimpleData";
    auto dataClass = FindClass(className);
    auto path = AssetPath(asset);
    if (dataClass && IsA(asset, dataClass)) SetLocalTutorial(widget, path, kind);
}

void SyncTutorialDiagnostic(bool opened, uint8_t kind) {
    const char* path = kind == kTutorialSimple ?
        "/Game/Libraries/Blueprints/Missions/Tutorials/Simple/Tutorial_Melee.Tutorial_Melee" :
        "/Game/Libraries/Blueprints/Missions/Tutorials/MultiPanel/Tutorial_HordeBehavior.Tutorial_HordeBehavior";
    if (opened) {
        auto panelClass = FindClass("TutorialWidget");
        UObject* latest = nullptr;
        for (int32_t i = 0; panelClass && i < ObjectCount(); ++i) {
            auto obj = ObjectAt(i);
            if (!IsLive(obj) || IsDefaultOrArchetype(obj) || !IsA(obj, panelClass) ||
                !TutorialWidgetVisible(obj))
                continue;
            if (!latest || obj->internalIndex > latest->internalIndex) latest = obj;
        }
        if (!latest) {
            Log("tutorial sync: diagnostic display returned without a visible tutorial panel");
            return;
        }
        SetLocalTutorial(latest, path, kind);
    } else if (g_tutorialSync.localOpen &&
               (!IsLive(g_tutorialSync.widget) || !TutorialWidgetVisible(g_tutorialSync.widget))) {
        CloseLocalTutorial(g_tutorialSync.widget);
    }
}

bool OpenPeerTutorial() {
    auto dataClass = FindClass(g_tutorialSync.peerKind == kTutorialMulti ?
        "BendTutorialMultiData" : "BendTutorialSimpleData");
    auto asset = dataClass ? FindLoadedObject(g_tutorialSync.peerAssetPath.c_str(), dataClass) : nullptr;
    auto library = FindDefaultObject("BendLib_UI_FunctionLibrary_C");
    if (!IsLive(g_pawn) || !IsLive(asset) || !IsFullyLoaded(asset) || !IsLive(library)) {
        Log("tutorial sync: cannot mirror %s (player, loaded asset or UI library unavailable)",
            g_tutorialSync.peerAssetPath.c_str());
        return false;
    }
    Call display(library, g_tutorialSync.peerKind == kTutorialMulti ?
                 "DisplayTutorialMulti" : "DisplayTutorialSimpleByName");
    bool invoked = g_tutorialSync.peerKind == kTutorialMulti ?
        display.set("DataAsset", asset).setBool("HiddenTutorial", false).set("__WorldContext", g_pawn).invoke() :
        display.set("TutorialName", asset->name).setBool("HiddenTutorial", false).set("__WorldContext", g_pawn).invoke();
    if (!invoked) {
        Log("tutorial sync: native display call failed for %s", g_tutorialSync.peerAssetPath.c_str());
        return false;
    }
    auto widget = display.get<UObject*>("Widget");
    if (!TutorialWidgetVisible(widget)) {
        Log("tutorial sync: native display returned no visible widget for %s",
            g_tutorialSync.peerAssetPath.c_str());
        return false;
    }
    SetLocalTutorial(widget, g_tutorialSync.peerAssetPath, g_tutorialSync.peerKind);
    Log("tutorial sync: mirrored %s", g_tutorialSync.peerAssetPath.c_str());
    return true;
}

void UpdateTutorialSync(double now) {
    bool connected = PartnerConnected(now);
    bool peerFresh = connected && g_tutorialSync.peerOpen &&
                     now - g_tutorialSync.peerReceivedAt <= 1.5;
    if (g_tutorialSync.localOpen && now >= g_tutorialSync.nextWidgetCheck) {
        g_tutorialSync.nextWidgetCheck = now + 0.2;
        if (!IsLive(g_tutorialSync.widget) || !TutorialWidgetVisible(g_tutorialSync.widget))
            CloseLocalTutorial(g_tutorialSync.widget);
    }

    if (peerFresh && !g_tutorialSync.localOpen &&
        g_tutorialSync.dismissedPeerSequence != g_tutorialSync.peerSequence &&
        (g_tutorialSync.lastMirrorAttemptSequence != g_tutorialSync.peerSequence ||
         now - g_tutorialSync.lastMirrorAttemptAt >= 1.0)) {
        g_tutorialSync.lastMirrorAttemptSequence = g_tutorialSync.peerSequence;
        g_tutorialSync.lastMirrorAttemptAt = now;
        OpenPeerTutorial();
    }

    if (!connected || !g_session || !g_peer.session) return;
    if (g_tutorialSync.lastSentSession == g_peer.session &&
        now - g_tutorialSync.lastSentAt < 0.5)
        return;
    if (!g_tutorialSync.localSequence) g_tutorialSync.localSequence = 1;
    TutorialSyncPacket packet{};
    packet.magic = kTutorialSyncMagic;
    packet.version = kTutorialSyncVersion;
    packet.kind = g_tutorialSync.localOpen ? g_tutorialSync.localKind :
                  static_cast<uint8_t>(kTutorialClosed);
    packet.session = g_session;
    packet.targetSession = g_peer.session;
    packet.sequence = g_tutorialSync.localSequence;
    if (g_tutorialSync.localOpen) {
        if (!ValidTutorialPath(g_tutorialSync.assetPath.c_str())) {
            Log("tutorial sync: refusing invalid local asset path");
            return;
        }
        std::snprintf(packet.assetPath, sizeof packet.assetPath, "%s", g_tutorialSync.assetPath.c_str());
    }
    g_net->SendRaw(&packet, sizeof packet);
    g_tutorialSync.lastSentAt = now;
    g_tutorialSync.lastSentSession = g_peer.session;
}

// The asset behind a material slot: runtime MaterialInstanceDynamics are walked up to their asset parent.
std::string MaterialAssetPath(UObject* material) {
    for (int depth = 0; IsLive(material) && depth < 4; ++depth) {
        auto path = AssetPath(material);
        if (!path.empty()) return path;
        material = Prop(material, "Parent");
    }
    return {};
}

// The runtime scalar parameters of a MaterialInstanceDynamic (FScalarParameterValue is 0x20 bytes here).
std::vector<EnemyMaterialScalar> DynamicScalars(UObject* material) {
    std::vector<EnemyMaterialScalar> out;
    if (!IsLive(material) || Name(material->cls) != "MaterialInstanceDynamic") return out;
    struct Array { uint8_t* data; int32_t count, capacity; } params{};
    if (!GetProp(material, "ScalarParameterValues", params) || !params.data || params.count > params.capacity) return out;
    for (int32_t p = 0; p < params.count && p < 24 && ReadableMemory(params.data + p * 0x20, 0x20); ++p) {
        FName name{};
        float value = 0;
        std::memcpy(&name, params.data + p * 0x20, sizeof name);
        std::memcpy(&value, params.data + p * 0x20 + 8, sizeof value);
        out.push_back({NameString(name.index), value});
    }
    return out;
}

// ---- Held item mirroring --------------------------------------------------------------------------------------

struct RemoteGear {
    GearPacket desc{};
    bool have = false;
    double lastInfo = -10, lastAttempt = -10;
    UObject* actor = nullptr;
    UObject* component = nullptr;
    UObject* parent = nullptr;
    bool hidden = false, missingLogged = false;
} g_gear;
struct LocalGear {
    GearPacket packet{};
    bool valid = false;
    double lastSent = -10;
    UObject* loggedItem = nullptr;
    bool loggedOk = false;
    int32_t loggedSocket = 0;
} g_localGear;

void DestroyGear() {
    if (IsLive(g_gear.actor)) Call(g_gear.actor, "K2_DestroyActor").invoke();
    g_gear.actor = g_gear.component = g_gear.parent = nullptr;
    g_gear.hidden = false;
}


// Finds the socket on `body` that the item's attach chain hangs from.
bool GearSocket(UObject* item, UObject* body, FName& socket) {
    UObject* node = item;
    for (int depth = 0; depth < 8 && IsLive(node); ++depth) {
        UObject* parent = Prop(node, "AttachParent");
        if (!parent) {
            Call get(node, "GetAttachParent");
            if (get.invoke()) parent = get.get<UObject*>("ReturnValue");
        }
        if (parent == body) {
            if (GetProp(node, "AttachSocketName", socket)) return true;
            Call name(node, "GetAttachSocketName");
            if (!name.invoke()) return false;
            socket = name.get<FName>("ReturnValue");
            return true;
        }
        node = parent;
    }
    return false;
}

bool DescribeGear(UObject* pawn, GearPacket& out) {
    static UObject* staticComponent = FindClass("StaticMeshComponent");
    auto none = [&] { return EncodeGear(g_session, kGearNone, {}, 0, {}, nullptr, nullptr, nullptr, out); };
    UObject* body = IsA(pawn, C.character) ? Prop(pawn, "Mesh") : nullptr;
    Call held(pawn, "GetEquippedItemCurrentlyInHand");
    UObject* item = held.invoke() ? held.get<UObject*>("ReturnValue") : nullptr;
    if (!IsLive(item) || !IsLive(body)) {
        if (g_localGear.loggedItem) Log("gear: hands empty");
        g_localGear.loggedItem = nullptr;
        return none();
    }
    Call meshCall(item, "GetItemMesh");
    UObject* mesh = meshCall.invoke() ? meshCall.get<UObject*>("ReturnValue") : nullptr;
    if (!IsLive(mesh)) mesh = Prop(item, "Mesh");
    uint8_t kind = kGearNone;
    UObject* asset = nullptr;
    if (IsLive(mesh) && IsA(mesh, C.skelMeshComponent)) {
        kind = kGearSkeletal;
        asset = Prop(mesh, "SkeletalMesh");
    } else if (IsLive(mesh) && staticComponent && IsA(mesh, staticComponent)) {
        kind = kGearStatic;
        asset = Prop(mesh, "StaticMesh");
    }
    std::string path = AssetPath(asset);
    FName socket{};
    FTransform socketWorld{}, itemWorld{};
    bool ok = kind != kGearNone && !path.empty() && GearSocket(mesh, body, socket) && socket.index &&
              WorldTransform(body, socket, socketWorld) && WorldTransform(mesh, FName{0, 0}, itemWorld);
    if (item != g_localGear.loggedItem || ok != g_localGear.loggedOk || socket.index != g_localGear.loggedSocket) {
        g_localGear.loggedItem = item;
        g_localGear.loggedOk = ok;
        g_localGear.loggedSocket = socket.index;
        Log("gear: holding %s mesh=%s socket=%s%s", Name(item).c_str(), path.empty() ? "-" : path.c_str(),
            socket.index ? NameString(socket.index).c_str() : "-", ok ? "" : " (not mirrored)");
    }
    if (!ok) return none();
    BonePose offset = RelativePose(AsPose(itemWorld), AsPose(socketWorld));
    float t[3] = {offset.t.x, offset.t.y, offset.t.z};
    auto ratio = [](float a, float b) { return std::fabs(b) > 1e-4f ? std::fabs(a / b) : 1.f; };
    float scale[3] = {ratio(itemWorld.scale.x, socketWorld.scale.x), ratio(itemWorld.scale.y, socketWorld.scale.y),
                      ratio(itemWorld.scale.z, socketWorld.scale.z)};
    return EncodeGear(g_session, kind, NameString(socket.index), static_cast<uint32_t>(socket.number), path, offset.q, t,
                      scale, out);
}

void SendGear(UObject* pawn, double now) {
    GearPacket packet;
    if (!DescribeGear(pawn, packet)) return;
    bool changed = !g_localGear.valid || !SameGear(packet, g_localGear.packet);
    if (!changed && now - g_localGear.lastSent < kGearInterval) return;
    g_localGear.packet = packet;
    g_localGear.valid = true;
    g_localGear.lastSent = now;
    g_net->SendRaw(&packet, sizeof packet);
}

void ReceiveGear(const char* data, int len, double now) {
    GearPacket packet;
    if (!DecodeGear(data, len, packet) || packet.session != g_peer.session || !g_peer.session) return;
    if (!g_gear.have || !SameGear(packet, g_gear.desc)) {
        bool sameAsset = g_gear.have && g_gear.desc.kind == packet.kind && !std::strcmp(g_gear.desc.path, packet.path);
        if (!sameAsset) {
            DestroyGear();
            g_gear.missingLogged = false;
            g_gear.lastAttempt = -10;
            if (packet.kind != kGearNone) Log("gear: peer holds %s at %s", packet.path, packet.socket);
        }
        g_gear.parent = nullptr; // re-mount with the new offset
    }
    g_gear.desc = packet;
    g_gear.have = true;
    g_gear.lastInfo = now;
}

// Days Gone fades fresh meshes in through per-instance materials, so asset defaults can stay invisible. Borrow
// the materials of a live component that already shows the same asset (usually the local player's own copy).
// The scan walks the whole object array (~80 ms), so remember each asset's donor while it stays valid.
UObject* LiveMeshUser(UObject* asset, bool skeletal, UObject* exclude) {
    static std::unordered_map<UObject*, UObject*> donors;
    const char* property = skeletal ? "SkeletalMesh" : "StaticMesh";
    if (auto cached = donors.find(asset); cached != donors.end()) {
        UObject* o = cached->second;
        if (o != exclude && IsLive(o) && Prop(o, property) == asset) return o;
        donors.erase(cached);
    }
    static UObject* staticComponent = FindClass("StaticMeshComponent");
    UObject* cls = skeletal ? C.skelMeshComponent : staticComponent;
    UObject* found = nullptr;
    for (int32_t i = 0, n = ObjectCount(); i < n && !found; ++i) {
        auto o = ObjectAt(i);
        if (!o || o == exclude || !IsLive(o) || IsDefaultOrArchetype(o) || !IsA(o, cls) || Prop(o, property) != asset) continue;
        Call visible(o, "IsVisible");
        if (visible.invoke() && visible.get<bool>("ReturnValue")) found = o;
    }
    if (found) donors[asset] = found;
    return found;
}

int CopyMaterials(UObject* from, UObject* to) {
    Call count(from, "GetNumMaterials");
    int n = count.invoke() ? count.get<int32_t>("ReturnValue") : 0, copied = 0;
    for (int i = 0; i < n && i < 64; ++i) {
        Call get(from, "GetMaterial");
        if (!get.set("ElementIndex", i).invoke()) continue;
        auto material = get.get<UObject*>("ReturnValue");
        if (IsLive(material) && Call(to, "SetMaterial").set("ElementIndex", i).set("Material", material).invoke()) ++copied;
    }
    return copied;
}

bool SpawnGear(UObject* context, const FVector& at) {
    static UObject* skeletalClass = FindClass("SkeletalMesh");
    static UObject* staticClass = FindClass("StaticMesh");
    bool skeletal = g_gear.desc.kind == kGearSkeletal;
    UObject* asset = FindLoadedObject(g_gear.desc.path, skeletal ? skeletalClass : staticClass);
    if (!IsLive(asset)) {
        if (!g_gear.missingLogged) Log("gear: %s is not loaded here; not shown", g_gear.desc.path);
        g_gear.missingLogged = true;
        return false;
    }
    g_gear.actor = SpawnMeshActor(context, at);
    UObject* carrier = Prop(g_gear.actor, "SkeletalMeshComponent");
    if (skeletal) {
        if (Call(carrier, "SetSkeletalMesh").set("NewMesh", asset).invoke()) g_gear.component = carrier;
    } else {
        UObject* component = CreateRuntimeComponent(g_gear.actor, "StaticMeshComponent");
        if (IsLive(component) && Call(component, "SetStaticMesh").set("NewMesh", asset).invoke()) g_gear.component = component;
        Call(g_gear.actor, "SetActorEnableCollision").setBool("bNewActorEnableCollision", false).invoke();
    }
    if (!IsLive(g_gear.component) || Prop(g_gear.component, skeletal ? "SkeletalMesh" : "StaticMesh") != asset) {
        if (!g_gear.missingLogged) Log("gear: could not build %s", g_gear.desc.path);
        g_gear.missingLogged = true;
        DestroyGear();
        return false;
    }
    double started = Now();
    UObject* donor = LiveMeshUser(asset, skeletal, g_gear.component);
    int copied = donor ? CopyMaterials(donor, g_gear.component) : 0;
    Call first(g_gear.component, "GetMaterial");
    UObject* material = first.set("ElementIndex", 0).invoke() ? first.get<UObject*>("ReturnValue") : nullptr;
    Log("gear: showing %s; %d materials from %s (%.1f ms), slot 0 %s", g_gear.desc.path, copied,
        donor ? FullName(donor).c_str() : "asset defaults", (Now() - started) * 1000, FullName(material).c_str());
    return true;
}

void UpdateGear(UObject* localPawn, double now) {
    UObject* body = AvatarBody();
    bool want = g_gear.have && g_gear.desc.kind != kGearNone && now - g_gear.lastInfo < kPeerTimeout &&
                IsLive(g_avatar.actor) && IsLive(body) && IsLive(localPawn);
    if (!want) {
        if (g_gear.actor) DestroyGear();
        return;
    }
    if (!IsLive(g_gear.actor)) {
        g_gear.actor = nullptr;
        if (now - g_gear.lastAttempt < kGearRetry) return;
        g_gear.lastAttempt = now;
        Call location(g_avatar.actor, "K2_GetActorLocation");
        if (!location.invoke() || !SpawnGear(localPawn, location.get<FVector>("ReturnValue"))) return;
        g_gear.parent = nullptr;
    }
    if (g_gear.parent != body) {
        int32_t index = FindNameIndex(g_gear.desc.socket);
        FName socket{index, static_cast<int32_t>(g_gear.desc.socketNumber)};
        float pitch = 0, yaw = 0, roll = 0;
        QuatToRotator(g_gear.desc.q, pitch, yaw, roll);
        bool mounted = index >= 0 &&
            Call(g_gear.actor, "K2_AttachRootComponentTo").set("InParent", body).set("InSocketName", socket)
                .set("AttachLocationType", static_cast<uint8_t>(2)).invoke() &&
            Call(g_gear.actor, "K2_SetActorRelativeLocation")
                .set("NewRelativeLocation", FVector{g_gear.desc.t[0], g_gear.desc.t[1], g_gear.desc.t[2]}).invoke() &&
            Call(g_gear.actor, "K2_SetActorRelativeRotation").set("NewRelativeRotation", FRotator{pitch, yaw, roll}).invoke() &&
            Call(g_gear.actor, "SetActorRelativeScale3D")
                .set("NewRelativeScale", FVector{g_gear.desc.scale[0], g_gear.desc.scale[1], g_gear.desc.scale[2]}).invoke();
        if (!mounted) {
            Log("gear: could not mount %s at %s", g_gear.desc.path, g_gear.desc.socket);
            DestroyGear();
            g_gear.lastAttempt = now;
            return;
        }
        g_gear.parent = body;
    }
    BonePose offset;
    std::memcpy(offset.q, g_gear.desc.q, sizeof offset.q);
    offset.t = {g_gear.desc.t[0], g_gear.desc.t[1], g_gear.desc.t[2]};
    if (int32_t index = FindNameIndex(g_gear.desc.socket); index >= 0)
        FollowSocket(g_gear.actor, body, FName{index, static_cast<int32_t>(g_gear.desc.socketNumber)}, offset);
    if (g_gear.hidden != g_avatar.hidden) {
        g_gear.hidden = g_avatar.hidden;
        Call(g_gear.actor, "SetActorHiddenInGame").setBool("bNewHidden", g_gear.hidden).invoke();
    }
}

// Enemies the host owns for both players: freakers, animals, and anyone hostile to the local player.
// Camp NPCs stay local; story companions have a separate display-only stream.
bool SharedEnemy(UObject* ai, UObject* player) {
    static UObject* freaker = FindClass("BendFreakerController");
    static UObject* animal = FindClass("BendAnimalController");
    static UObject* freakerPawn = FindClass("BendFreakerPawn");
    auto controller = Prop(ai, "Controller");
    // Horde members promoted to full pawns (HordeSwarmerPawn_C) are driven by a BendCrowdController actor and
    // have no AI controller; freakers are hostile to both players.
    if (!IsLive(controller)) return g_cfg.pawnEnemies && freakerPawn && IsA(ai, freakerPawn);
    if ((freaker && IsA(controller, freaker)) || (animal && IsA(controller, animal))) return true;
    Call enemy(controller, "IsEnemy");
    return enemy.set("BendPawn", player).invoke() && enemy.get<bool>("ReturnValue");
}

// A pawn waiting in one of the game's pools rather than in the world. The lab (2026-11-07) found pools parked
// in a row about 170 m below the player: AI pawns with their controller, and hidden HordeSwarmerPawn_C without
// one. A visible freaker pawn without a controller is a horde member in play.
bool ParkedPawn(UObject* ai) {
    static UObject* freakerPawn = FindClass("BendFreakerPawn");
    // With stand-ins off ([Research] PawnEnemies=0) the old rule applies: no controller means pooled.
    if (!g_cfg.pawnEnemies) return !IsLive(Prop(ai, "Controller"));
    auto controller = Prop(ai, "Controller");
    bool hidden = false;
    GetBoolProp(ai, "bHidden", hidden);
    if (!IsLive(controller)) return hidden || !(freakerPawn && IsA(ai, freakerPawn));
    // Pool pawns keep their controller and are flagged; a horde member promoted to a pawn is a hidden
    // actor with an unflagged HordeSwarmerController_C (lab, 2026-12-14), so hidden alone does not park.
    bool pooled = false, inUse = false;
    return GetBoolProp(controller, "bPooledSpawn", pooled) && pooled && GetBoolProp(controller, "bPooledSpawnInUse", inUse) &&
        !inUse;
}

// Story companions (Boozer, Rikki, Sarah...) exist only in the host's running mission, so the host streams
// them to the joining player for display.
bool CompanionAi(UObject* ai) {
    static UObject* buddy = FindClass("BendBuddyController");
    auto controller = Prop(ai, "Controller");
    return buddy && IsLive(controller) && IsA(controller, buddy);
}

// Walks the object array in slices so finding enemies never stalls a frame.
struct EnemyScan {
    int32_t cursor = 0;
    std::vector<UObject*> pawns;
    std::unordered_map<UObject*, std::vector<UObject*>> components;
    std::vector<UObject*> vehicles;
    std::vector<UObject*> crowdComponents, crowdAnimations;
    std::unordered_map<UObject*, uint8_t> kinds; // class -> 0 other, 1 skeletal mesh component, 2 AI pawn, 3 vehicle
    double time = 0;
} g_enemyScan;

struct CrowdState {
    std::string mesh, animation;
    CrowdAssembler assembly;
    CrowdSnapshot snapshot;
    struct Replica { UObject* actor = nullptr; uint64_t revision = 0; bool discard = false; };
    std::unordered_map<uint16_t, Replica> actors;
    UObject* meshAsset = nullptr;
    UObject* animationAsset = nullptr;
    double nextSend = 0, arrived = -1, reportAt = 0, samplePeakMs = 0, updatePeakMs = 0;
    double assetRetry = 0;
    uint32_t sequence = 0;
    uint64_t bytes = 0, frames = 0, revision = 0;
    bool missingReported = false, spawnFailureReported = false;
} g_crowd;

bool CrowdExperiment(double now) {
    return g_cfg.crowdDisplay && (g_peer.extra & kCrowdDisplay) && EnemyReplicationActive(now) &&
           (g_peer.flags & kSyncEnemies) && !PlayersSeparated();
}

// Object scans meet classes that async loading is still building or GC is freeing; a garbage super pointer there
// crashed the host at a mission start, so each link must be a live object before its super is read.
bool ClassIsA(UObject* cls, UObject* base) {
    int depth = 0;
    for (auto c = cls; c && base && ++depth < 64; c = Super(c)) {
        if (c == base) return true;
        if (!IsLive(c)) return false;
    }
    return false;
}

uint8_t EnemyClassKind(UObject* cls) {
    static UObject* aiClass = FindClass("BendAIPawn");
    static UObject* vehicleClass = FindClass("VehiclePawn");
    if (!IsLive(cls)) return 0;
    auto [it, added] = g_enemyScan.kinds.try_emplace(cls, 0);
    if (added)
        it->second = ClassIsA(cls, C.skelMeshComponent) ? 1 : ClassIsA(cls, aiClass) ? 2 : ClassIsA(cls, vehicleClass) ? 3 : 0;
    return it->second;
}

void FinishCrowdAssets(UObject* pawn) {
    if (!CrowdExperiment(Now()) || !IsHost()) return;
    Call where(pawn, "K2_GetActorLocation");
    if (!where.invoke()) return;
    auto me = where.get<FVector>("ReturnValue");
    auto origin = WorldOrigin(pawn);
    UObject* chosen = nullptr;
    float best = kEnemyRadius * kEnemyRadius;
    for (auto component : g_enemyScan.crowdComponents) {
        if (!IsLive(component)) continue;
        Call visible(component, "IsVisible"), location(component, "K2_GetComponentLocation");
        if (!visible.invoke() || !visible.get<bool>("ReturnValue") || !location.invoke()) continue;
        auto at = location.get<FVector>("ReturnValue");
        float dx = at.x - me.x, dy = at.y - me.y, dz = at.z - me.z;
        float distance = dx * dx + dy * dy + dz * dz;
        if (g_peer.flags & kHasPawn) {
            dx = at.x + origin.x - g_peer.pos[0];
            dy = at.y + origin.y - g_peer.pos[1];
            dz = at.z + origin.z - g_peer.pos[2];
            distance = std::min(distance, dx * dx + dy * dy + dz * dz);
        }
        auto mesh = Prop(component, "SkeletalMesh");
        if (distance < kEnemyRadius * kEnemyRadius && IsLive(mesh) && IsFullyLoaded(mesh)) {
            if (!g_crowd.mesh.empty() && AssetPath(mesh) == g_crowd.mesh) {
                chosen = mesh;
                break;
            }
            if (distance >= best) continue;
            chosen = mesh;
            best = distance;
        }
    }
    auto skeleton = Prop(chosen, "Skeleton");
    std::string mesh = AssetPath(chosen), animation;
    int rank = -1;
    for (auto asset : g_enemyScan.crowdAnimations) {
        if (!IsLive(asset) || !IsFullyLoaded(asset) || !IsLive(skeleton) || Prop(asset, "Skeleton") != skeleton)
            continue;
        auto name = Name(asset);
        std::transform(name.begin(), name.end(), name.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        int candidate = name.find("run") != std::string::npos ? 2 : name.find("walk") != std::string::npos ? 1 : 0;
        auto path = AssetPath(asset);
        if (candidate > 0 && path == g_crowd.animation) candidate = 3;
        if (candidate > rank && candidate > 0 && !path.empty() && path.size() < kCrowdPathLength) {
            rank = candidate;
            animation = std::move(path);
        }
    }
    if (mesh != g_crowd.mesh || animation != g_crowd.animation) {
        g_crowd.mesh = std::move(mesh);
        g_crowd.animation = std::move(animation);
        Log("research: crowd display assets mesh=%s animation=%s",
            g_crowd.mesh.empty() ? "unavailable" : g_crowd.mesh.c_str(),
            g_crowd.animation.empty() ? "unavailable" : g_crowd.animation.c_str());
    }
}

// Debug: the materials of each mesh component of the host's companions and of the guest's companion replicas,
// to compare what the host renders with what the replica uses.
void LogComponentMaterials(const char* label, UObject* component) {
    if (!IsLive(component)) return;
    Call count(component, "GetNumMaterials");
    int n = count.invoke() ? count.get<int32_t>("ReturnValue") : -1;
    std::string list;
    for (int i = 0; i < n && i < 16; ++i) {
        Call get(component, "GetMaterial");
        UObject* material = get.set("ElementIndex", i).invoke() ? get.get<UObject*>("ReturnValue") : nullptr;
        list += std::string(i ? ", " : "") + (IsLive(material) ? Name(material->cls) + " " + Name(material) : "null");
        // Runtime instances: their scalar parameters, which the base asset does not carry.
        if (IsLive(material) && Name(material->cls) == "MaterialInstanceDynamic") {
            list += " {";
            for (const auto& s : DynamicScalars(material)) {
                char item[96];
                std::snprintf(item, sizeof item, "%s%s=%.3g", list.back() == '{' ? "" : " ", s.name.c_str(), s.value);
                list += item;
            }
            list += "} parent=" + MaterialAssetPath(material);
        }
    }
    Log("materials: %s %s mesh=%s [%s]", label, Name(component).c_str(), AssetPath(Prop(component, "SkeletalMesh")).c_str(),
        list.c_str());
}

void ProbeCompanionMaterials() {
    int sources = 0, replicas = 0;
    for (const auto& e : g_enemySources) {
        if (!e.friendly || !IsLive(e.pawn)) continue;
        ++sources;
        Call parts(e.pawn, "GetComponentsByClass");
        if (!parts.set("ComponentClass", C.skelMeshComponent).invoke()) continue;
        struct Array { UObject** data; int32_t count, capacity; } list = parts.get<Array>("ReturnValue");
        for (int32_t i = 0; list.data && i < list.count && i < 32; ++i) LogComponentMaterials("host companion", list.data[i]);
    }
    for (const auto& [entity, r] : g_enemyReplicas) {
        if (!r.friendly) continue;
        ++replicas;
        LogComponentMaterials("replica body", r.pose);
        for (auto part : r.parts) LogComponentMaterials("replica part", part);
    }
    Log("materials: %d companion sources, %d companion replicas", sources, replicas);
}

// Debug: every live vehicle with its driver and mesh parts, to see what a companion's bike is made of.
void ProbeVehicles(UObject* pawn) {
    static UObject* vehicleClass = FindClass("VehiclePawn");
    Call self(pawn, "K2_GetActorLocation");
    FVector me = self.invoke() ? self.get<FVector>("ReturnValue") : FVector{};
    Call riding(pawn, "GetVehicle"), mode(C.statics, "GetGameMode");
    bool ridingKnown = riding.invoke();
    UObject* ridden = ridingKnown ? riding.get<UObject*>("ReturnValue") : nullptr;
    bool modeKnown = mode.set("WorldContextObject", pawn).invoke();
    UObject* gameMode = modeKnown ? mode.get<UObject*>("ReturnValue") : nullptr;
    UObject* playerClass = nullptr;
    bool playerClassKnown = IsLive(gameMode) && GetProp(gameMode, "CurrentPlayerVehicle", playerClass);
    Call configured(gameMode, "GetVehicle");
    bool configuredKnown = playerClassKnown && IsLive(playerClass) &&
        configured.set("VehicleClass", playerClass).invoke();
    UObject* playerBike = configuredKnown ? configured.get<UObject*>("ReturnValue") : nullptr;
    auto describe = [](bool known, UObject* object) {
        return !known ? std::string("unknown") : IsLive(object) ? FullName(object) : std::string("none");
    };
    std::string playerClassName = !playerClassKnown ? "unknown" :
        IsLive(playerClass) ? FullName(playerClass) : "none";
    Log("vehicles: local lookup pawn=%s player-class=%s player=%s tracked=%s",
        describe(ridingKnown, ridden).c_str(), playerClassName.c_str(),
        playerClassKnown && !IsLive(playerClass) ? "none" : describe(configuredKnown, playerBike).c_str(),
        IsLive(g_localBike) ? FullName(g_localBike).c_str() : "none");
    std::vector<UObject*> vehicles;
    for (int32_t i = 0, n = ObjectCount(); i < n && vehicleClass; ++i) {
        auto o = ObjectAt(i);
        if (o && IsLive(o) && !IsDefaultOrArchetype(o) && IsA(o, vehicleClass)) vehicles.push_back(o);
    }
    for (auto vehicle : vehicles) {
        Call where(vehicle, "K2_GetActorLocation");
        FVector at = where.invoke() ? where.get<FVector>("ReturnValue") : FVector{};
        float dx = at.x - me.x, dy = at.y - me.y;
        Call driver(Prop(vehicle, "SeatsComponent"), "GetDriverOrIncomingDriver");
        bool driverKnown = driver.invoke();
        UObject* rider = driverKnown ? driver.get<UObject*>("ReturnValue") : nullptr;
        std::string driverName = !driverKnown ? "unknown" : IsLive(rider) ? Name(rider) : "none";
        Log("vehicles: %s (%s) %.0f m, driver %s%s, chassis %s", FullName(vehicle).c_str(), AssetPath(vehicle->cls).c_str(),
            std::sqrt(dx * dx + dy * dy) / 100,
            driverName.c_str(), vehicle == g_localBike ? " (local bike)" : "",
            AssetPath(Prop(Prop(vehicle, "VehicleMesh"), "SkeletalMesh")).c_str());
        Call parts(vehicle, "GetComponentsByClass");
        if (!parts.set("ComponentClass", FindClass("MeshComponent")).invoke()) continue;
        struct Array { UObject** data; int32_t count, capacity; } list = parts.get<Array>("ReturnValue");
        for (int32_t p = 0; list.data && p < list.count && p < 48; ++p) {
            auto c = list.data[p];
            if (!IsLive(c)) continue;
            Call visible(c, "IsVisible");
            FName socket{};
            GetProp(c, "AttachSocketName", socket);
            auto mesh = Prop(c, IsA(c, C.skelMeshComponent) ? "SkeletalMesh" : "StaticMesh");
            Log("vehicles:   %s %s mesh=%s parent=%s socket=%s master=%s visible=%d", Name(c->cls).c_str(), Name(c).c_str(),
                AssetPath(mesh).c_str(), Name(Prop(c, "AttachParent")).c_str(), NameString(socket.index).c_str(),
                Name(WeakProp(c, "MasterPoseComponent")).c_str(), visible.invoke() && visible.get<bool>("ReturnValue"));
        }
    }
    for (const auto& e : g_enemySources) {
        if (!e.friendly || !IsLive(e.pawn)) continue;
        Call riding(e.pawn, "GetVehicle");
        Log("vehicles: companion %s rides %s", Name(e.pawn).c_str(),
            riding.invoke() ? FullName(riding.get<UObject*>("ReturnValue")).c_str() : "(no GetVehicle)");
    }
    Log("vehicles: %d live", static_cast<int>(vehicles.size()));
}

bool DebugEnterBike(std::string& summary) {
    if (!IsLive(g_pawn)) return summary = "vehicle-enter needs a gameplay pawn", false;
    FindLocalBike(g_pawn);
    if (!IsLive(g_localBike)) return summary = "vehicle-enter found no local bike", false;

    Call riding(g_pawn, "IsInVehicle");
    if (!riding.invoke()) return summary = "vehicle-enter could not read native vehicle state", false;
    if (riding.get<bool>("ReturnValue")) {
        Call current(g_pawn, "GetVehicle");
        if (current.invoke() && current.get<UObject*>("ReturnValue") == g_localBike)
            return summary = "already riding the local bike", true;
        return summary = "player is already riding another vehicle", false;
    }

    auto seatsComponent = Prop(g_localBike, "SeatsComponent");
    struct Array { uint8_t* data; int32_t count, capacity; } seats{};
    if (!IsLive(seatsComponent) || !GetProp(seatsComponent, "SeatSetups", seats) ||
        !seats.data || seats.count <= 0 || seats.count > 8 || seats.count > seats.capacity)
        return summary = "vehicle-enter could not read the local bike's seat setups", false;

    FName driverSeat{};
    for (int32_t i = 0; i < seats.count; ++i) {
        auto setup = seats.data + i * 0x20;
        uint8_t driver = 0;
        FName name{};
        if (!ReadStructFields(setup, 0x20, {{"BendSeatSetup", "bIsDriverSeat"}}, &driver, sizeof driver) ||
            !ReadStructFields(setup, 0x20, {{"BendSeatSetup", "SeatName"}}, &name, sizeof name))
            return summary = "vehicle-enter could not read a seat setup", false;
        if ((driver & 1) && name.index) {
            driverSeat = name;
            break;
        }
    }
    if (!driverSeat.index) return summary = "vehicle-enter found no named driver seat", false;

    bool canEnter = false, playerRidable = false, canEnterKnown = false, playerRidableKnown = false;
    bool manualEntry = false, manualEntryKnown = GetProp(g_localBike, "CanPlayerManuallyEnter", manualEntry);
    playerRidableKnown = GetProp(seatsComponent, "bIsPlayerRidable", playerRidable);
    Call available(seatsComponent, "CanSeatBeOccupiedBy");
    canEnterKnown = available.set("Rider", g_pawn).set("SeatName", driverSeat).invoke();
    canEnter = canEnterKnown && available.get<bool>("ReturnValue");
    if (!playerRidableKnown || !playerRidable || !canEnterKnown || !canEnter) {
        summary = "driver seat unavailable: player-ridable=" +
            std::string(playerRidableKnown ? playerRidable ? "yes" : "no" : "unknown") +
            " occupiable=" + (canEnterKnown ? canEnter ? "yes" : "no" : "unknown");
        return false;
    }

    Call enter(g_pawn, "TryEnterVehicle");
    if (!enter.set("VehiclePawn", g_localBike).set("SeatName", driverSeat).setBool("bForce", false)
            .setBool("bQueueRequest", false).set("QueueRequestTime", 0.f).set("MaxDistance", 500.f)
            .setBool("UseAutoNav", false).setBool("UsingOveriddenAnimation", false).invoke())
        return summary = "TryEnterVehicle could not be invoked", false;
    if (!enter.get<bool>("ReturnValue"))
        return summary = "TryEnterVehicle rejected the local bike's driver seat", false;

    summary = "TryEnterVehicle accepted driver seat " + NameString(driverSeat.index) +
        " (manual-entry=" + (manualEntryKnown ? manualEntry ? "yes" : "no" : "unknown") + ")";
    return true;
}

// Debug: spawn any actor class next to the player, to see how a blueprint behaves outside its mission.
bool DebugSpawnActor(UObject* pawn, const std::string& name, std::string& summary) {
    if (name.empty()) return summary = "needs --arg <class path or name>", false;
    static UObject* classClass = FindClass("Class");
    UObject* cls = name.find('/') == std::string::npos ? FindClass(name.c_str()) : FindLoadedObject(name.c_str(), classClass);
    if (!IsLive(cls)) {
        if (name.find('/') != std::string::npos) RequestAssetLoad(name);
        return summary = name + " is not loaded; load requested, repeat the command", false;
    }
    Call where(pawn, "K2_GetActorLocation");
    Call ahead(pawn, "GetActorForwardVector");
    if (!where.invoke() || !ahead.invoke()) return summary = "no player location", false;
    FVector at = where.get<FVector>("ReturnValue"), forward = ahead.get<FVector>("ReturnValue");
    FTransform xf{};
    xf.rotation = {0, 0, 0, 1};
    xf.translation = {at.x + forward.x * 600, at.y + forward.y * 600, at.z};
    xf.scale = {1, 1, 1};
    Call begin(C.statics, "BeginSpawningActorFromClass");
    begin.set("WorldContextObject", pawn).set("ActorClass", cls).set("SpawnTransform", xf).setBool("bNoCollisionFail", true);
    UObject* actor = begin.invoke() ? begin.get<UObject*>("ReturnValue") : nullptr;
    if (!actor) return summary = "BeginSpawningActorFromClass failed for " + FullName(cls), false;
    Call(C.statics, "FinishSpawningActor").set("Actor", actor).set("SpawnTransform", xf).invoke();
    if (!IsLive(actor)) return summary = "the actor did not survive FinishSpawningActor", false;
    if (auto body = Prop(actor, "VehicleMesh")) Call(body, "SetSimulatePhysics").setBool("bSimulate", false).invoke();
    Call parts(actor, "GetComponentsByClass");
    struct Array { UObject** data; int32_t count, capacity; };
    int meshes = parts.set("ComponentClass", FindClass("MeshComponent")).invoke() ? parts.get<Array>("ReturnValue").count : 0;
    summary = "spawned " + FullName(actor) + " with " + std::to_string(meshes) + " mesh components";
    return true;
}

// ---- Other vehicles (companion bikes, mission trucks) ---------------------------------------------------------

struct VehicleSource {
    UObject* vehicle = nullptr;
    uint32_t entity = 0;
    std::string cls;
};
std::vector<VehicleSource> g_vehicleSources;
uint32_t g_nextVehicleEntity = 1;

struct VehicleReplica {
    UObject* actor = nullptr;
    std::string cls;
    VehicleTrack track;
    double lastArrival = -10, lastSpawnAttempt = -10;
    bool missingLogged = false;
};
std::unordered_map<uint32_t, VehicleReplica> g_vehicleReplicas;

// Host: every live vehicle near the host except its own bike, which the partner already shows as the host's bike.
void SelectVehicles(UObject* pawn, const FVector& host) {
    UObject* own = PlayerVehicle(pawn);
    struct Candidate { UObject* vehicle; float distance; };
    std::vector<Candidate> found;
    for (auto v : g_enemyScan.vehicles) {
        if (v == own || !IsLive(v) || !IsLive(Prop(v, "VehicleMesh"))) continue;
        Call where(v, "K2_GetActorLocation");
        if (!where.invoke()) continue;
        auto p = where.get<FVector>("ReturnValue");
        float dx = p.x - host.x, dy = p.y - host.y, dz = p.z - host.z, d = dx * dx + dy * dy + dz * dz;
        if (d <= kVehicleRadius * kVehicleRadius) found.push_back({v, d});
    }
    std::sort(found.begin(), found.end(), [](const Candidate& a, const Candidate& b) { return a.distance < b.distance; });
    if (found.size() > kVehicleMaxStreamed) found.resize(kVehicleMaxStreamed);
    std::vector<VehicleSource> next;
    for (const auto& c : found) {
        auto existing = std::find_if(g_vehicleSources.begin(), g_vehicleSources.end(),
                                     [&](const VehicleSource& s) { return s.vehicle == c.vehicle; });
        if (existing != g_vehicleSources.end()) {
            next.push_back(std::move(*existing));
            continue;
        }
        VehicleSource source{c.vehicle, g_nextVehicleEntity++, AssetPath(c.vehicle->cls)};
        if (!g_nextVehicleEntity) g_nextVehicleEntity = 1;
        if (source.cls.empty()) continue;
        Log("vehicles: streaming %s (%s)", Name(c.vehicle).c_str(), source.cls.c_str());
        next.push_back(std::move(source));
    }
    g_vehicleSources = std::move(next);
}

void SendVehicles(const FVector& origin, uint32_t timeMs) {
    for (const auto& s : g_vehicleSources) {
        if (!IsLive(s.vehicle)) continue;
        Call location(s.vehicle, "K2_GetActorLocation"), rotation(s.vehicle, "K2_GetActorRotation");
        if (!location.invoke() || !rotation.invoke()) continue;
        auto at = location.get<FVector>("ReturnValue");
        auto r = rotation.get<FRotator>("ReturnValue");
        float position[3]{at.x + origin.x, at.y + origin.y, at.z + origin.z}, angles[3]{r.pitch, r.yaw, r.roll};
        Call driver(s.vehicle, "GetDriver");
        uint8_t flags = driver.invoke() && IsLive(driver.get<UObject*>("ReturnValue")) ? kVehicleDriven : 0;
        VehiclePacket packet;
        if (EncodeVehicle(g_session, s.entity, timeMs, position, angles, s.cls, flags, packet)) {
            g_net->SendRaw(&packet, sizeof packet);
            g_enemyStats.bytes += sizeof packet;
        }
    }
}

void ReceiveVehicle(const char* data, int len, double now) {
    VehiclePacket packet;
    if (!DecodeVehicle(data, len, packet) || packet.session != g_peer.session || !g_peer.session) {
        ++g_enemyStats.rejected;
        return;
    }
    if (!AcceptEnemies(now)) return;
    auto it = g_vehicleReplicas.find(packet.entity);
    if (it == g_vehicleReplicas.end()) {
        if (g_vehicleReplicas.size() >= kVehicleMaxStreamed * 2) return;
        it = g_vehicleReplicas.emplace(packet.entity, VehicleReplica{}).first;
    }
    auto& r = it->second;
    if (r.cls != packet.cls) {
        if (IsLive(r.actor)) Call(r.actor, "K2_DestroyActor").invoke();
        r = VehicleReplica{};
        r.cls = packet.cls;
    }
    r.track.Push(packet);
    r.lastArrival = now;
}

void DestroyVehicleReplicas() {
    for (auto& [entity, r] : g_vehicleReplicas)
        if (IsLive(r.actor)) Call(r.actor, "K2_DestroyActor").invoke();
    if (!g_vehicleReplicas.empty()) Log("vehicles: removed %d replicas", static_cast<int>(g_vehicleReplicas.size()));
    g_vehicleReplicas.clear();
}

// A display-only copy of the host's vehicle: the same blueprint, without physics or collision.
UObject* SpawnVehicleReplica(UObject* context, VehicleReplica& r, uint32_t entity, const FTransform& xf) {
    static UObject* classClass = FindClass("Class");
    UObject* cls = FindLoadedObject(r.cls.c_str(), classClass);
    if (!IsLive(cls)) {
        RequestAssetLoad(r.cls);
        if (!r.missingLogged) Log("vehicles: replica %u waits for %s to load", entity, r.cls.c_str());
        r.missingLogged = true;
        return nullptr;
    }
    Call begin(C.statics, "BeginSpawningActorFromClass");
    begin.set("WorldContextObject", context).set("ActorClass", cls).set("SpawnTransform", xf).setBool("bNoCollisionFail", true);
    UObject* actor = begin.invoke() ? begin.get<UObject*>("ReturnValue") : nullptr;
    if (!actor) return nullptr;
    Call(C.statics, "FinishSpawningActor").set("Actor", actor).set("SpawnTransform", xf).invoke();
    if (!IsLive(actor)) return nullptr;
    if (auto body = Prop(actor, "VehicleMesh")) Call(body, "SetSimulatePhysics").setBool("bSimulate", false).invoke();
    Call(actor, "SetActorEnableCollision").setBool("bNewActorEnableCollision", false).invoke();
    Log("vehicles: replica %u is a %s", entity, Name(cls).c_str());
    return actor;
}

void UpdateVehicleReplicas(UObject* pawn, double now) {
    FVector origin = WorldOrigin(pawn);
    double senderMs = g_motion.SenderMs();
    for (auto it = g_vehicleReplicas.begin(); it != g_vehicleReplicas.end();) {
        auto& r = it->second;
        if (now - r.lastArrival > kVehicleTimeout) {
            if (IsLive(r.actor)) {
                Log("vehicles: replica %u expired", it->first);
                Call(r.actor, "K2_DestroyActor").invoke();
            }
            it = g_vehicleReplicas.erase(it);
            continue;
        }
        VehicleTrack::Sample s;
        if (!r.track.At(senderMs, s)) {
            ++it;
            continue;
        }
        FVector at{s.position[0] - origin.x, s.position[1] - origin.y, s.position[2] - origin.z};
        FRotator facing{s.rotation[0], s.rotation[1], s.rotation[2]};
        if (!IsLive(r.actor) && now - r.lastSpawnAttempt >= 1.0) {
            r.lastSpawnAttempt = now;
            FTransform xf{};
            float q[4];
            RotatorToQuat(facing.pitch, facing.yaw, facing.roll, q);
            xf.rotation = {q[0], q[1], q[2], q[3]};
            xf.translation = at;
            xf.scale = {1, 1, 1};
            r.actor = SpawnVehicleReplica(pawn, r, it->first, xf);
        }
        if (IsLive(r.actor))
            Call(r.actor, "K2_SetActorLocationAndRotation").set("NewLocation", at).set("NewRotation", facing)
                .setBool("bSweep", false).setBool("bTeleport", true).invoke();
        ++it;
    }
}

// The host's state reports a bike wherever it rides, also as a passenger on a companion's bike; the partner's
// cloned bike stays away when a vehicle replica already sits there.
bool VehicleReplicaAt(const FVector& at) {
    for (const auto& [entity, r] : g_vehicleReplicas) {
        if (!IsLive(r.actor)) continue;
        Call where(r.actor, "K2_GetActorLocation");
        if (!where.invoke()) continue;
        auto p = where.get<FVector>("ReturnValue");
        float dx = p.x - at.x, dy = p.y - at.y, dz = p.z - at.z;
        if (dx * dx + dy * dy + dz * dz < 250.f * 250.f) return true;
    }
    return false;
}

void FinishEnemyScan(UObject* pawn) {
    Call me(pawn, "K2_GetActorLocation");
    if (!me.invoke()) return;
    FVector origin = WorldOrigin(pawn), at = me.get<FVector>("ReturnValue");
    std::vector<FVector> players{{at.x + origin.x, at.y + origin.y, at.z + origin.z}};
    bool separated = PlayersSeparated();
    // Together, the guest's only enemies are those it kept from its own region; the host owns the rest.
    bool keptOnly = !IsHost() && !separated;
    if ((g_peer.flags & kHasPawn) && !separated) players.push_back({g_peer.pos[0], g_peer.pos[1], g_peer.pos[2]});
    struct Candidate { UObject* pawn; float distance; bool friendly; };
    std::vector<Candidate> found;
    for (auto o : g_enemyScan.pawns) {
        bool kept = g_kept.count(o) != 0;
        if (keptOnly && !kept) continue;
        if (!IsLive(o) || !IsLive(Prop(Prop(o, "Mesh"), "SkeletalMesh"))) continue;
        Call alive(o, "IsAlive");
        bool living = alive.invoke() && alive.get<bool>("ReturnValue");
        if (living && ParkedPawn(o)) {
            // Which rule parks each class, once per class and state, for scan evidence in debug sessions.
            if (g_cfg.debugTools) {
                auto controller = Prop(o, "Controller");
                bool hidden = false, pooled = false, inUse = false;
                GetBoolProp(o, "bHidden", hidden);
                if (IsLive(controller)) {
                    GetBoolProp(controller, "bPooledSpawn", pooled);
                    GetBoolProp(controller, "bPooledSpawnInUse", inUse);
                }
                static std::unordered_set<std::string> seenParked;
                std::string key = Name(o->cls) + (hidden ? " hidden" : " visible") +
                    (IsLive(controller) ? " controller " + Name(controller->cls) : " no controller") +
                    (pooled ? " pooled" : "") + (inUse ? " in-use" : "");
                if (seenParked.insert(key).second) Log("enemies: parked pawn: %s", key.c_str());
            }
            continue;
        }
        bool companion = living && IsHost() && CompanionAi(o);
        if (g_cfg.debugTools && living && !companion) {
            static std::unordered_set<UObject*> seenClasses;
            auto controller = Prop(o, "Controller");
            if (IsLive(controller) && seenClasses.insert(o->cls).second)
                Log("enemies: AI pawn class %s, controller %s", Name(o->cls).c_str(), Name(controller->cls).c_str());
        }
        if (IsPartnerProxy(o) || (living && !companion && !SharedEnemy(o, pawn))) continue;
        Call where(o, "K2_GetActorLocation");
        if (!where.invoke()) continue;
        auto p = where.get<FVector>("ReturnValue");
        FVector world{p.x + origin.x, p.y + origin.y, p.z + origin.z};
        float best = 1e30f;
        for (const auto& player : players) {
            float dx = world.x - player.x, dy = world.y - player.y, dz = world.z - player.z;
            best = std::min(best, dx * dx + dy * dy + dz * dz);
        }
        // Kept enemies are fighting the other player, possibly beyond this player's radius; they sort first.
        if (kept) found.push_back({o, -1.f, false});
        else if (best <= kEnemyRadius * kEnemyRadius) found.push_back({o, best, companion});
    }
    if (IsHost()) SelectVehicles(pawn, at);
    std::sort(found.begin(), found.end(), [](const Candidate& a, const Candidate& b) { return a.distance < b.distance; });
    size_t cap = EnemyStreamCap(PawnEnemiesActive());
    if (found.size() > cap) found.resize(cap);
    std::vector<EnemySource> next;
    for (const auto& candidate : found) {
        auto existing = std::find_if(g_enemySources.begin(), g_enemySources.end(),
            [&](const EnemySource& e) { return e.pawn == candidate.pawn; });
        EnemySource source;
        if (existing != g_enemySources.end()) source = std::move(*existing);
        else {
            source.pawn = candidate.pawn;
            source.entity = g_nextEnemyEntity++;
            if (!g_nextEnemyEntity) g_nextEnemyEntity = 1;
        }
        auto mesh = Prop(candidate.pawn, "Mesh");
        std::vector<std::string> paths{AssetPath(Prop(mesh, "SkeletalMesh"))};
        for (auto part : g_enemyScan.components[candidate.pawn]) {
            if (part == mesh || paths.size() == kEnemyMeshPaths || !IsLive(part) || !IsCharacterPart(part, mesh)) continue;
            auto path = AssetPath(Prop(part, "SkeletalMesh"));
            if (!path.empty() && std::find(paths.begin(), paths.end(), path) == paths.end()) paths.push_back(path);
        }
        if (paths[0].empty()) continue;
        if (paths != source.paths || source.friendly != candidate.friendly) source.lastInfo = -10;
        if (candidate.friendly && !source.friendly) Log("enemies: streaming companion %s", Name(candidate.pawn).c_str());
        source.friendly = candidate.friendly;
        source.paths = std::move(paths);
        source.rank = next.size();
        source.distanceSq = candidate.distance;
        next.push_back(std::move(source));
    }
    if (next.size() != g_enemySources.size())
        Log("enemies: streaming %d local AI pawns", static_cast<int>(next.size()));
    g_enemySources = std::move(next);
}

// Debug (crowd-probe): what a natural swarm or horde is made of, and why the enemy scan takes or rejects each
// AI pawn. Bend draws crowd members as crowd actors and shared-animation meshes, and promotes some of them to
// full pawns driven by a BendCrowdController (an Actor, not an AI controller).
bool CrowdProbe() {
    if (!IsLive(g_pawn)) return DebugError("crowd-probe needs a gameplay pawn");
    Call self(g_pawn, "K2_GetActorLocation");
    if (!self.invoke()) return DebugError("crowd-probe: no player location");
    FVector me = self.get<FVector>("ReturnValue");
    auto actorClass = FindClass("Actor");
    auto sceneClass = FindClass("SceneComponent");
    auto aiClass = FindClass("BendAIPawn");
    struct Tally { int count = 0, nearby = 0, visibleNearby = 0; float nearest = 1e9f; };
    std::map<std::string, Tally> crowd;
    std::map<std::string, int> reasons;
    std::vector<std::string> samples;
    auto distanceTo = [&](UObject* actor) {
        Call where(actor, "K2_GetActorLocation");
        if (!where.invoke()) return 1e9f;
        auto p = where.get<FVector>("ReturnValue");
        float dx = p.x - me.x, dy = p.y - me.y, dz = p.z - me.z;
        return std::sqrt(dx * dx + dy * dy + dz * dz) / 100.f;
    };
    int meshSamples = 0;
    for (int32_t i = 0; i < ObjectCount(); ++i) {
        auto o = ObjectAt(i);
        if (!o || !IsLive(o) || !IsLive(o->cls) || IsDefaultOrArchetype(o)) continue;
        auto cls = Name(o->cls);
        bool isActor = actorClass && IsA(o, actorClass);
        if (cls.find("Crowd") != std::string::npos) {
            auto& t = crowd[cls];
            ++t.count;
            // Crowd members are shared-animation mesh components that all belong to one crowd actor, so a scene
            // component is measured at its own location rather than its owner's.
            bool isScene = !isActor && sceneClass && IsA(o, sceneClass);
            UObject* owner = isActor ? o : (IsLive(o->outer) && actorClass && IsA(o->outer, actorClass) ? o->outer : nullptr);
            float d = 1e9f;
            FVector p{};
            if (isScene) {
                Call where(o, "K2_GetComponentLocation");
                if (where.invoke()) {
                    p = where.get<FVector>("ReturnValue");
                    float dx = p.x - me.x, dy = p.y - me.y, dz = p.z - me.z;
                    d = std::sqrt(dx * dx + dy * dy + dz * dz) / 100.f;
                }
            } else if (owner) {
                d = distanceTo(owner);
            }
            t.nearest = std::min(t.nearest, d);
            if (d < 80) {
                ++t.nearby;
                Call visible(o, "IsVisible");
                bool shown = isScene && visible.invoke() && visible.get<bool>("ReturnValue");
                if (shown) ++t.visibleNearby;
                if (shown && cls.find("SkeletalMesh") != std::string::npos && meshSamples < 12) {
                    ++meshSamples;
                    auto asset = Prop(o, "SkeletalMesh");
                    char line[260];
                    std::snprintf(line, sizeof line, "%s %s of %s offset %.0f %.0f (z %.0f), %.0f m, mesh %s",
                                  cls.c_str(), Name(o).c_str(), owner ? Name(owner).c_str() : "none",
                                  (p.x - me.x) / 100, (p.y - me.y) / 100, (p.z - me.z) / 100, d,
                                  IsLive(asset) ? Name(asset).c_str() : "none");
                    samples.push_back(line);
                }
            }
        }
        // Where hordes and their full pawns are, as move-by offsets (east, north metres).
        bool hordePawn = cls == "HordeSwarmerPawn_C";
        if ((cls == "BendCrowdController" || hordePawn) && samples.size() < 40) {
            Call where(o, "K2_GetActorLocation");
            if (where.invoke()) {
                auto p = where.get<FVector>("ReturnValue");
                bool hidden = false;
                GetBoolProp(o, "bHidden", hidden);
                float health = -1;
                if (hordePawn) GetProp(o, "Health", health);
                char line[220];
                std::snprintf(line, sizeof line, "%s %s offset %.0f %.0f (z %.0f), %.0f m, hidden %d, health %.0f",
                              cls.c_str(), Name(o).c_str(), (p.x - me.x) / 100, (p.y - me.y) / 100, (p.z - me.z) / 100,
                              distanceTo(o), hidden, health);
                samples.push_back(line);
            }
        }
        if (!aiClass || !IsA(o, aiClass) || IsPartnerProxy(o)) continue;
        // The scan's rules, in FinishEnemyScan's order.
        auto controller = Prop(o, "Controller");
        Call alive(o, "IsAlive");
        bool living = alive.invoke() && alive.get<bool>("ReturnValue");
        float d = distanceTo(o);
        const char* reason = !IsLive(Prop(Prop(o, "Mesh"), "SkeletalMesh")) ? "no mesh"
                           : living && ParkedPawn(o)                   ? "parked in a pool"
                           : living && !CompanionAi(o) && !SharedEnemy(o, g_pawn) ? "not a shared enemy"
                           : d > kEnemyRadius / 100.f                    ? "beyond 80 m"
                                                                        : "selected";
        ++reasons[cls + ": " + reason];
        if ((d < 300 || cls == "SwarmerPawn_C") && !hordePawn && samples.size() < 40) {
            Call where(o, "K2_GetActorLocation");
            FVector p = where.invoke() ? where.get<FVector>("ReturnValue") : me;
            char line[260];
            std::snprintf(line, sizeof line, "%s at %.0f m offset %.0f %.0f, %s, controller %s, %s", Name(o).c_str(), d,
                          (p.x - me.x) / 100, (p.y - me.y) / 100, living ? "alive" : "dead",
                          IsLive(controller) ? Name(controller->cls).c_str() : "none", reason);
            samples.push_back(line);
        }
    }
    for (const auto& [cls, t] : crowd)
        Log("crowd-probe: %s x%d, %d within 80 m (%d visible), nearest %.0f m", cls.c_str(), t.count, t.nearby,
            t.visibleNearby, t.nearest);
    for (const auto& [what, n] : reasons) Log("crowd-probe: AI pawn %s x%d", what.c_str(), n);
    for (const auto& s : samples) Log("crowd-probe: near %s", s.c_str());
    Log("crowd-probe: %d crowd classes, %d AI pawn groups; the scan streams %d", static_cast<int>(crowd.size()),
        static_cast<int>(reasons.size()), static_cast<int>(g_enemySources.size()));
    return true;
}

void StepEnemyScan(UObject* pawn) {
    double start = Now();
    int32_t count = ObjectCount();
    // A full pass takes about two seconds at 60 Hz; new enemies appear within that window.
    int32_t end = std::min(count, g_enemyScan.cursor + std::max<int32_t>(2048, count / 120));
    UObject* lastClass = nullptr;
    uint8_t lastKind = 0;
    static UObject* crowdClass = FindClass("CrowdSkeletalMeshComponent");
    for (int32_t i = g_enemyScan.cursor; i < end; ++i) {
        auto o = ObjectAt(i);
        if (!o || !o->cls || !o->outer || IsDefaultOrArchetype(o)) continue;
        if (o->cls != lastClass) {
            lastClass = o->cls;
            lastKind = EnemyClassKind(lastClass);
        }
        uint8_t kind = lastKind;
        if (g_cfg.crowdDisplay && IsHost() && kind == 1 && crowdClass && ClassIsA(o->cls, crowdClass) && IsLive(o))
            g_enemyScan.crowdComponents.push_back(o);
        if (g_cfg.crowdDisplay && IsHost() && o->cls == C.animSequence && IsLive(o))
            g_enemyScan.crowdAnimations.push_back(o);
        if (kind == 1 && o->outer->cls && EnemyClassKind(o->outer->cls) == 2 && IsLive(o))
            g_enemyScan.components[o->outer].push_back(o);
        else if (kind == 2 && IsLive(o))
            g_enemyScan.pawns.push_back(o);
        else if (kind == 3 && IsLive(o))
            g_enemyScan.vehicles.push_back(o);
    }
    g_enemyScan.cursor = end;
    if (end >= count) {
        FinishEnemyScan(pawn);
        FinishCrowdAssets(pawn);
        g_enemyScan.cursor = 0;
        g_enemyScan.pawns.clear();
        g_enemyScan.vehicles.clear();
        g_enemyScan.components.clear();
        g_enemyScan.crowdComponents.clear();
        g_enemyScan.crowdAnimations.clear();
    }
    g_enemyScan.time += Now() - start;
}

void SendEnemy(EnemySource& e, const FVector& origin, uint32_t timeMs, double now) {
    auto mesh = Prop(e.pawn, "Mesh");
    auto asset = Prop(mesh, "SkeletalMesh");
    if (!IsLive(e.pawn) || !IsLive(mesh) || !IsLive(asset)) return;
    if (mesh != e.mesh || asset != e.asset || !e.table.Valid()) {
        e.table = BoneTable{};
        e.reader = PoseReader{};
        e.tracker.Reset();
        if (!ReadBoneTable(mesh, e.table)) return;
        e.mesh = mesh;
        e.asset = asset;
        std::vector<std::string> names;
        for (auto name : e.table.names) names.push_back(NameString(name.index));
        e.subset = EnemyBoneSubset(names, e.table.parents);
        e.names.clear();
        for (int i : e.subset) e.names.push_back(e.table.hashes[i]);
        e.lastInfo = -10;
        Log("enemies: %s streams %d of %d bones", Name(asset).c_str(), static_cast<int>(e.subset.size()),
            static_cast<int>(names.size()));
    }
    if (e.subset.empty()) return;
    bool standIn = PawnEnemiesActive() && !e.friendly;
    bool acknowledged = standIn && e.wasAlive && now - e.standInAck < kStandInAckTimeout;
    // An enemy's head and parts get their materials at spawn, so its meshes alone render with the engine's
    // default material. Enemies repeat less often than companions: each mesh is one 1.4 kB packet. A replica
    // rebuilt on the other machine has lost its list; at 15 s one head stayed grey (two PCs, 2026-12-14).
    // An acknowledged stand-in dresses itself from its look, but picks its own random shirt and colours, so
    // it gets the lists too, less often once it has had three.
    double materialInterval = e.friendly || e.materialSends < 3 ? 2.0 : acknowledged ? 15.0 : 5.0;
    if (now - e.lastMaterials >= materialInterval) {
        e.lastMaterials = now;
        ++e.materialSends;
        SendCompanionMaterials(e);
    }
    if (now - e.lastInfo >= (acknowledged ? kStandInInfoInterval : kEnemyInfoInterval)) {
        EnemyInfoPacket info;
        if (EncodeEnemyInfo(g_session, e.entity, e.paths, info, e.friendly ? kEnemyInfoFriendly : 0)) {
            g_net->SendRaw(&info, sizeof info);
            ++g_enemyStats.infos;
            g_enemyStats.bytes += sizeof info;
        }
        e.lastInfo = now;
    }
    // A living enemy the peer shows as a stand-in needs no bone poses; its corpse does. Beyond the nearest
    // kEnemyMaxStreamed, enemies get motion only; distant ones a third of the updates.
    if (standIn && e.wasAlive && (acknowledged || !PoseFallbackAllowed(e.rank))) {
        if (++e.updates % static_cast<uint32_t>(StandInSendEvery(e.distanceSq)) == 0) SendStandIn(e, origin, timeMs, now);
        return;
    }
    // A corpse the peer took over from a stand-in settles within a few seconds; after that it needs only an
    // occasional pose (one corpse at full rate cost about 12 kB/s in the two-PC run). A corpse beyond the
    // nearest kEnemyMaxStreamed gets that rate from its death on, so it does not vanish on the receiver.
    bool settled = !e.wasAlive && e.diedAt >= 0 && now - e.diedAt > kCorpseSettle;
    if (standIn && (settled || !PoseFallbackAllowed(e.rank))) {
        if (now - e.lastCorpsePose < kCorpsePoseInterval) return;
        e.lastCorpsePose = now;
    }
    double start = Now();
    bool read = e.reader.Read(mesh, e.table, static_cast<size_t>(e.subset.back()) + 1, e.all);
    g_enemyStats.readTime += Now() - start;
    ++g_enemyStats.reads;
    Call location(mesh, "K2_GetComponentLocation"), rotation(mesh, "K2_GetComponentRotation");
    if (!read || !location.invoke() || !rotation.invoke()) return;
    e.bones.clear();
    for (int i : e.subset) e.bones.push_back(e.all[i]);
    auto at = location.get<FVector>("ReturnValue");
    auto r = rotation.get<FRotator>("ReturnValue");
    BonePose root;
    RotatorToQuat(r.pitch, r.yaw, r.roll, root.q);
    e.names.push_back(kRootBoneHash);
    e.bones.push_back(root);
    PoseHeader header{};
    header.kind = kPoseEnemy;
    header.session = g_session;
    header.timeMs = timeMs;
    header.entity = e.entity;
    header.root[0] = at.x + origin.x;
    header.root[1] = at.y + origin.y;
    header.root[2] = at.z + origin.z;
    header.yaw = r.yaw;
    float health = 0;
    GetProp(e.pawn, "Health", health);
    header.health = std::isfinite(health) ? std::clamp(health, 0.f, 100000.f) : 0.f;
    Call alive(e.pawn, "IsAlive");
    if (alive.invoke() && alive.get<bool>("ReturnValue")) header.flags |= kPoseAlive;
    EncodePose(header, e.names, e.bones, [](const char* packet, size_t size) {
        g_net->SendRaw(packet, static_cast<int>(size));
        ++g_enemyStats.sent;
        g_enemyStats.bytes += size;
    }, &e.tracker);
    e.names.pop_back();
    if (PawnEnemiesActive() && !e.friendly) SendStandIn(e, origin, timeMs, now);
}

void SendEnemies(UObject* pawn, double now) {
    bool peerEnabled = (g_peer.flags & kSyncEnemies) != 0;
    if (!pawn || !EnemyReplicationActive(now) ||
        !EnemyStreamSendAllowed(IsHost(), peerEnabled, PlayersSeparated(), !g_kept.empty())) {
        if (!g_enemySources.empty()) Log("enemies: stopped streaming");
        g_enemySources.clear();
        g_vehicleSources.clear();
        g_enemyScan.cursor = 0;
        g_enemyScan.pawns.clear();
        g_enemyScan.vehicles.clear();
        g_enemyScan.components.clear();
        g_enemyScan.crowdComponents.clear();
        g_enemyScan.crowdAnimations.clear();
        if (!pawn) g_enemyScan.kinds.clear();
        return;
    }
    StepEnemyScan(pawn);
    if (now < g_nextEnemySend) return;
    g_nextEnemySend += kEnemySendInterval;
    if (g_nextEnemySend <= now) g_nextEnemySend = now + kEnemySendInterval;
    FVector origin = WorldOrigin(pawn);
    auto timeMs = static_cast<uint32_t>(static_cast<uint64_t>(now * 1000.0));
    for (auto& e : g_enemySources) SendEnemy(e, origin, timeMs, now);
    SendVehicles(origin, timeMs);
}

bool ClearCrowdActors() {
    for (auto it = g_crowd.actors.begin(); it != g_crowd.actors.end();) {
        if (IsLive(it->second.actor) && !Call(it->second.actor, "K2_DestroyActor").invoke()) {
            Log("research: crowd display could not destroy replica %u", it->first);
            ++it;
        } else {
            it = g_crowd.actors.erase(it);
        }
    }
    return g_crowd.actors.empty();
}

void DestroyCrowdReplicas() {
    ClearCrowdActors();
    auto pending = std::move(g_crowd.actors);
    g_crowd = {};
    g_crowd.actors = std::move(pending);
}

void SendCrowd(UObject* pawn, double now) {
    if (!IsLive(pawn) || !IsHost() || !CrowdExperiment(now) || now < g_crowd.nextSend) return;
    g_crowd.nextSend = now + 0.5;
    double start = Now();
    auto library = FindDefaultObject("BendCrowdFunctionLibrary");
    Call player(pawn, "K2_GetActorLocation");
    if (!IsLive(library) || !player.invoke()) {
        if (!g_crowd.missingReported) Log("research: crowd display cannot read the crowd library or player position");
        g_crowd.missingReported = true;
        return;
    }
    FVector origin = WorldOrigin(pawn), local = player.get<FVector>("ReturnValue");
    float anchor[3]{local.x + origin.x, local.y + origin.y, local.z + origin.z};
    std::vector<CrowdMember> members;
    std::unordered_set<uint16_t> seen;
    for (int body = 0; body < static_cast<int>(kCrowdMaxMembers); ++body) {
        uint16_t handle = kInvalidCrowdHandle;
        if (!CrowdMemberHandle(library, body, handle)) {
            Log("research: crowd display could not read body index %d; snapshot discarded", body);
            return;
        }
        if (handle == kInvalidCrowdHandle || !seen.insert(handle).second) continue;
        Call alive(library, "IsCrowdMemberAlive");
        if (!alive.set("Handle", handle).invoke()) {
            Log("research: crowd display could not read handle %u; snapshot discarded", handle);
            return;
        }
        if (!alive.get<bool>("ReturnValue")) continue;
        Call transform(library, "GetCrowdMemberTransform");
        if (!transform.set("Handle", handle).invoke()) {
            Log("research: crowd display could not read transform for %u; snapshot discarded", handle);
            return;
        }
        auto value = transform.get<FTransform>("ReturnValue");
        float q[4]{value.rotation.x, value.rotation.y, value.rotation.z, value.rotation.w};
        bool finite = true;
        for (float f : {value.translation.x, value.translation.y, value.translation.z, q[0], q[1], q[2], q[3]})
            finite = finite && std::isfinite(f);
        float length = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
        if (!finite || !std::isfinite(length) || length < 1e-6f) {
            Log("research: crowd display got an invalid transform for %u; snapshot discarded", handle);
            return;
        }
        float x = value.translation.x + origin.x, y = value.translation.y + origin.y, z = value.translation.z + origin.z;
        auto distanceSq = [x, y, z](float px, float py, float pz) {
            float dx = x - px, dy = y - py, dz = z - pz;
            return dx * dx + dy * dy + dz * dz;
        };
        if (distanceSq(anchor[0], anchor[1], anchor[2]) > kEnemyRadius * kEnemyRadius &&
            (!(g_peer.flags & kHasPawn) ||
             distanceSq(g_peer.pos[0], g_peer.pos[1], g_peer.pos[2]) > kEnemyRadius * kEnemyRadius))
            continue;
        NormalizeQuat(q);
        float pitch = 0, yaw = 0, roll = 0;
        QuatToRotator(q, pitch, yaw, roll);
        members.push_back({handle, {x, y, z}, yaw});
    }
    if (!members.empty() && (g_crowd.mesh.empty() || g_crowd.animation.empty())) {
        if (!g_crowd.missingReported)
            Log("research: crowd display has %d members but no compatible loaded mesh and looping animation",
                static_cast<int>(members.size()));
        g_crowd.missingReported = true;
        return;
    }
    g_crowd.missingReported = false;
    std::vector<std::vector<char>> packets;
    uint32_t sequence = ++g_crowd.sequence;
    if (!EncodeCrowd(g_session, sequence, anchor, members.empty() ? "" : g_crowd.mesh,
                     members.empty() ? "" : g_crowd.animation, members, packets)) {
        Log("research: crowd display could not encode %d members; snapshot discarded", static_cast<int>(members.size()));
        return;
    }
    for (const auto& packet : packets) {
        g_net->SendRaw(packet.data(), static_cast<int>(packet.size()));
        g_crowd.bytes += packet.size();
    }
    ++g_crowd.frames;
    if (sequence % 5 == 0)
        for (const auto& member : members)
            Log("horde-display: source sequence=%u handle=%u pos=%.0f %.0f %.0f", sequence, member.handle,
                member.position[0], member.position[1], member.position[2]);
    g_crowd.samplePeakMs = std::max(g_crowd.samplePeakMs, (Now() - start) * 1000);
    if (now >= g_crowd.reportAt) {
        g_crowd.reportAt = now + 10;
        Log("research: crowd display sent %d members, %llu bytes in %llu snapshots, sampling peak %.2f ms",
            static_cast<int>(members.size()), static_cast<unsigned long long>(g_crowd.bytes),
            static_cast<unsigned long long>(g_crowd.frames), g_crowd.samplePeakMs);
    }
}

void ReceiveCrowd(const char* data, int len, double now) {
    if (!IsGuest() || !IsLive(g_pawn) || !CrowdExperiment(now)) return;
    CrowdSnapshot received;
    if (!g_crowd.assembly.Push(data, len, g_peer.session, received)) return;
    if (received.mesh != g_crowd.snapshot.mesh || received.animation != g_crowd.snapshot.animation) {
        if (!ClearCrowdActors()) return;
        g_crowd.meshAsset = g_crowd.animationAsset = nullptr;
        g_crowd.assetRetry = 0;
        g_crowd.missingReported = false;
    }
    g_crowd.snapshot = std::move(received);
    g_crowd.arrived = now;
    ++g_crowd.revision;
}

void UpdateCrowd(UObject* pawn, double now) {
    if (!IsGuest()) {
        if (!g_crowd.actors.empty()) DestroyCrowdReplicas();
        return;
    }
    if (!IsLive(pawn) || !CrowdExperiment(now)) {
        DestroyCrowdReplicas();
        return;
    }
    if (g_crowd.arrived < 0 || now - g_crowd.arrived > 1.5) {
        if (!g_crowd.actors.empty()) Log("research: crowd display expired after missing snapshots");
        ClearCrowdActors();
        return;
    }
    double start = Now();
    auto& snapshot = g_crowd.snapshot;
    std::unordered_set<uint16_t> active;
    for (const auto& member : snapshot.members) active.insert(member.handle);
    for (auto it = g_crowd.actors.begin(); it != g_crowd.actors.end();) {
        if (active.contains(it->first)) { ++it; continue; }
        if (IsLive(it->second.actor) && !Call(it->second.actor, "K2_DestroyActor").invoke()) {
            Log("research: crowd display could not destroy replica %u", it->first);
            ++it;
        } else {
            it = g_crowd.actors.erase(it);
        }
    }
    if (snapshot.members.empty()) return;
    if ((!IsFullyLoaded(g_crowd.meshAsset) || !IsFullyLoaded(g_crowd.animationAsset)) && now >= g_crowd.assetRetry) {
        g_crowd.assetRetry = now + 1;
        g_crowd.meshAsset = FindLoadedObject(snapshot.mesh.c_str(), FindClass("SkeletalMesh"));
        g_crowd.animationAsset = FindLoadedObject(snapshot.animation.c_str(), C.animSequence);
        if (!g_crowd.meshAsset) RequestAssetLoad(snapshot.mesh);
        if (!g_crowd.animationAsset) RequestAssetLoad(snapshot.animation);
    }
    if (!IsFullyLoaded(g_crowd.meshAsset) || !IsFullyLoaded(g_crowd.animationAsset)) {
        if (!g_crowd.missingReported) Log("research: crowd display waits for its mesh and animation assets");
        g_crowd.missingReported = true;
        return;
    }
    auto skeleton = Prop(g_crowd.meshAsset, "Skeleton");
    if (!IsLive(skeleton) || skeleton != Prop(g_crowd.animationAsset, "Skeleton")) {
        if (!g_crowd.missingReported) Log("research: crowd display mesh and animation skeletons do not match");
        g_crowd.missingReported = true;
        return;
    }
    g_crowd.missingReported = false;
    FVector origin = WorldOrigin(pawn);
    int spawned = 0, moved = 0;
    for (const auto& member : snapshot.members) {
        auto found = g_crowd.actors.find(member.handle);
        if (found == g_crowd.actors.end()) {
            if (spawned >= 4) continue;
            FVector at{member.position[0] - origin.x, member.position[1] - origin.y, member.position[2] - origin.z};
            auto actor = SpawnMeshActor(pawn, at);
            auto component = Prop(actor, "SkeletalMeshComponent");
            bool ready = IsLive(actor) && IsLive(component) &&
                Call(actor, "SetActorEnableCollision").setBool("bNewActorEnableCollision", false).invoke() &&
                Call(component, "SetSkeletalMesh").set("NewMesh", g_crowd.meshAsset).invoke() &&
                Call(component, "PlayAnimation").set("NewAnimToPlay", g_crowd.animationAsset)
                    .setBool("bLooping", true).invoke();
            if (!ready) {
                if (IsLive(actor) && !Call(actor, "K2_DestroyActor").invoke()) {
                    Log("research: crowd display could not destroy failed replica %u", member.handle);
                    g_crowd.actors.emplace(member.handle, CrowdState::Replica{actor, 0, true});
                }
                if (!g_crowd.spawnFailureReported) Log("research: crowd display could not spawn animated replica");
                g_crowd.spawnFailureReported = true;
                break;
            }
            g_crowd.spawnFailureReported = false;
            found = g_crowd.actors.emplace(member.handle, CrowdState::Replica{actor, 0, false}).first;
            ++spawned;
        }
        if (!IsLive(found->second.actor)) {
            g_crowd.actors.erase(found);
            continue;
        }
        if (found->second.discard) {
            if (Call(found->second.actor, "K2_DestroyActor").invoke())
                g_crowd.actors.erase(found);
            else
                Log("research: crowd display could not destroy failed replica %u", member.handle);
            continue;
        }
        if (found->second.revision == g_crowd.revision || moved >= 32) continue;
        FVector at{member.position[0] - origin.x, member.position[1] - origin.y, member.position[2] - origin.z};
        ++moved;
        Call move(found->second.actor, "K2_SetActorLocationAndRotation");
        if (!move.set("NewLocation", at).set("NewRotation", FRotator{0, member.yaw, 0})
                 .setBool("bSweep", false).setBool("bTeleport", true).invoke() || !move.get<bool>("ReturnValue")) {
            Log("research: crowd display could not move replica %u", member.handle);
            continue;
        }
        found->second.revision = g_crowd.revision;
        if (snapshot.sequence % 5 == 0) {
            Call where(found->second.actor, "K2_GetActorLocation");
            if (where.invoke()) {
                auto actual = where.get<FVector>("ReturnValue");
                Log("horde-display: replica sequence=%u handle=%u pos=%.0f %.0f %.0f", snapshot.sequence, member.handle,
                    actual.x + origin.x, actual.y + origin.y, actual.z + origin.z);
            }
        }
    }
    g_crowd.updatePeakMs = std::max(g_crowd.updatePeakMs, (Now() - start) * 1000);
    if (now >= g_crowd.reportAt) {
        g_crowd.reportAt = now + 10;
        Log("research: crowd display has %d of %d replicas, update peak %.2f ms",
            static_cast<int>(g_crowd.actors.size()), static_cast<int>(snapshot.members.size()), g_crowd.updatePeakMs);
    }
}

void DestroyReplica(EnemyReplica& r) {
    standin::Destroy(r.standIn);
    if (IsLive(r.actor)) Call(r.actor, "K2_DestroyActor").invoke();
    r.actor = r.pose = nullptr;
    r.parts.clear();
    r.writer.Reset();
}

void DestroyEnemyReplicas() {
    DestroyCrowdReplicas();
    DestroyVehicleReplicas();
    for (auto& [entity, replica] : g_enemyReplicas) DestroyReplica(replica);
    if (!g_enemyReplicas.empty()) Log("enemies: removed %d replicas", static_cast<int>(g_enemyReplicas.size()));
    g_enemyReplicas.clear();
}

bool AcceptEnemies(double now) {
    return g_pawn && EnemyReplicationActive(now) &&
        EnemyStreamReceiveAllowed(IsHost(), (g_peer.flags & kSyncEnemies) != 0);
}

EnemyReplica* ReplicaFor(uint32_t entity) {
    auto it = g_enemyReplicas.find(entity);
    if (it != g_enemyReplicas.end()) return &it->second;
    if (g_enemyReplicas.size() >= kEnemyMaxReplicas) return nullptr;
    return &g_enemyReplicas[entity];
}

void ReceiveEnemyInfo(const char* data, int len, double now) {
    EnemyInfoPacket info;
    if (!DecodeEnemyInfo(data, len, info) || info.session != g_peer.session || !g_peer.session) {
        ++g_enemyStats.rejected;
        return;
    }
    if (!AcceptEnemies(now)) return;
    auto replica = ReplicaFor(info.entity);
    if (!replica) return;
    std::vector<std::string> paths;
    for (int i = 0; i < info.paths; ++i) paths.emplace_back(info.path[i]);
    if (paths != replica->paths) {
        DestroyReplica(*replica);
        replica->paths = std::move(paths);
        replica->missingLogged = replica->loadingLogged = false;
        replica->lastSpawnAttempt = -10;
    }
    replica->friendly = (info.flags & kEnemyInfoFriendly) != 0;
    replica->lastInfo = now;
}

void ReceiveEnemyPose(const PosePacket& packet, double now) {
    if (!AcceptEnemies(now)) return;
    if (auto replica = ReplicaFor(packet.header.entity)) replica->poses.Push(packet, now);
}

// Asks the game's streaming manager to load an asset by object path, once per path. Meshes of the host's
// story companions are not loaded on the joining player, whose game does not run the mission.
// Nothing holds a loaded asset until a replica uses it, so garbage collection can drop it again; asking again
// after a while covers that.
void RequestAssetLoad(const std::string& path) {
    static std::unordered_map<std::string, double> requested;
    if (path.empty()) return;
    double now = Now();
    if (auto found = requested.find(path); found != requested.end() && now - found->second < 10) return;
    requested[path] = now;
    static UObject* manager = nullptr;
    if (!IsLive(manager)) {
        if (auto statics = FindDefaultObject("BendStreamingManager")) {
            Call get(statics, "Get");
            if (get.invoke()) manager = get.get<UObject*>("ReturnValue");
        }
    }
    if (!IsLive(manager)) {
        Log("assets: no streaming manager; cannot load %s", path.c_str());
        return;
    }
    std::wstring wide(path.begin(), path.end());
    struct StringRaw { const wchar_t* data; int32_t num, max; };
    struct AssetPtr { uint64_t weak = 0; int32_t tag = 0, pad = 0; StringRaw name; } target{};
    target.name = {wide.c_str(), static_cast<int32_t>(wide.size() + 1), static_cast<int32_t>(wide.size() + 1)};
    static_assert(sizeof(AssetPtr) == 32, "TAssetPtr layout (UE 4.10)");
    struct ScriptDelegate { uint64_t object = 0; FName function{}; } none{};
    Call load(manager, "RequestAsyncLoadBPCallback");
    bool ok = load.set("Target", target).set("DelegateToCall", none).invoke();
    Log("assets: requested %s (%s)", path.c_str(), ok && load.get<bool>("ReturnValue") ? "loading" : "not started");
}

// Owner: each streamed mesh of a companion or enemy with the asset material of every slot.
void SendCompanionMaterials(const EnemySource& e) {
    Call parts(e.pawn, "GetComponentsByClass");
    if (!IsLive(e.pawn) || !parts.set("ComponentClass", C.skelMeshComponent).invoke()) return;
    struct Array { UObject** data; int32_t count, capacity; } list = parts.get<Array>("ReturnValue");
    for (int32_t i = 0; list.data && i < list.count && i < 32; ++i) {
        auto component = list.data[i];
        if (!IsLive(component)) continue;
        auto mesh = AssetPath(Prop(component, "SkeletalMesh"));
        if (mesh.empty() || std::find(e.paths.begin(), e.paths.end(), mesh) == e.paths.end()) continue;
        Call count(component, "GetNumMaterials");
        int n = count.invoke() ? std::min<int>(count.get<int32_t>("ReturnValue"), kEnemyMaterialSlots) : 0;
        std::vector<std::string> materials;
        std::vector<std::vector<EnemyMaterialScalar>> scalars;
        for (int slot = 0; slot < n; ++slot) {
            Call get(component, "GetMaterial");
            UObject* material = get.set("ElementIndex", slot).invoke() ? get.get<UObject*>("ReturnValue") : nullptr;
            materials.push_back(MaterialAssetPath(material));
            scalars.push_back(DynamicScalars(material));
        }
        EnemyMaterialsPacket packet;
        if (EncodeEnemyMaterials(g_session, e.entity, mesh, materials, packet, scalars))
            g_net->SendRaw(&packet, sizeof packet);
        // Sets the list above cannot carry (long names, more than two entries) go out whole, one packet per
        // distinct set.
        auto same = [](const std::vector<EnemyMaterialScalar>& a, const std::vector<EnemyMaterialScalar>& b) {
            return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const auto& x, const auto& y) {
                return x.name == y.name && x.value == y.value;
            });
        };
        uint8_t sent = 0;
        for (size_t slot = 0; slot < scalars.size(); ++slot) {
            const auto& set = scalars[slot];
            bool carried = set.size() <= kEnemyMaterialScalars && std::all_of(set.begin(), set.end(), [](const auto& x) {
                return ValidScalarName(x.name.c_str(), x.name.size());
            });
            if ((sent & (1u << slot)) || materials[slot].empty() || set.empty() || carried) continue;
            uint8_t mask = 0;
            for (size_t other = slot; other < scalars.size(); ++other)
                if (!materials[other].empty() && same(set, scalars[other])) mask |= static_cast<uint8_t>(1u << other);
            sent |= mask;
            EnemyScalarsPacket full;
            if (size_t size = EncodeEnemyScalars(g_session, e.entity, mesh, mask, set, full))
                g_net->SendRaw(&full, static_cast<int>(size));
        }
    }
}

void ReceiveEnemyMaterials(const char* data, int len, double now) {
    EnemyMaterialsPacket packet;
    if (!DecodeEnemyMaterials(data, len, packet) || packet.session != g_peer.session || !g_peer.session) {
        ++g_enemyStats.rejected;
        return;
    }
    if (!AcceptEnemies(now)) return;
    auto it = g_enemyReplicas.find(packet.entity);
    if (it == g_enemyReplicas.end()) return;
    std::vector<EnemyReplica::Slot> materials(packet.slots);
    for (int i = 0; i < packet.slots; ++i) {
        materials[i].path = ExpandObjectPath(packet.material[i]);
        for (size_t k = 0; k < kEnemyMaterialScalars && packet.scalarName[i][k][0]; ++k)
            materials[i].scalars.push_back({packet.scalarName[i][k], packet.scalarValue[i][k]});
    }
    auto& current = it->second.materials[packet.mesh];
    if (current != materials) {
        current = std::move(materials);
        it->second.materialsPending = true;
    }
}

void ReceiveEnemyScalars(const char* data, int len, double now) {
    EnemyScalarsPacket packet;
    if (!DecodeEnemyScalars(data, len, packet) || packet.session != g_peer.session || !g_peer.session) {
        ++g_enemyStats.rejected;
        return;
    }
    if (!AcceptEnemies(now)) return;
    auto it = g_enemyReplicas.find(packet.entity);
    if (it == g_enemyReplicas.end()) return;
    std::vector<EnemyMaterialScalar> set;
    for (size_t i = 0; i < packet.count; ++i) set.push_back({packet.entry[i].name, packet.entry[i].value});
    auto& slots = it->second.scalarSets[packet.mesh];
    for (size_t slot = 0; slot < kEnemyMaterialSlots; ++slot) {
        if (!(packet.slotMask & (1u << slot))) continue;
        auto& current = slots[slot];
        bool same = current.size() == set.size();
        for (size_t i = 0; same && i < set.size(); ++i)
            same = current[i].name == set[i].name && current[i].value == set[i].value;
        if (same) continue;
        current = set;
        it->second.materialsPending = true;
    }
}

// Guest: sets the host's slot materials on a companion replica, loading missing ones; retried until all are set.
void ApplyReplicaMaterials(EnemyReplica& r) {
    static UObject* materialClass = FindClass("MaterialInterface");
    bool pending = false;
    std::vector<UObject*> components{r.pose};
    components.insert(components.end(), r.parts.begin(), r.parts.end());
    if (IsLive(r.standIn.pawn)) {
        // A stand-in is a real pawn: its own mesh components (body and look parts) take the lists.
        components.clear();
        Call parts(r.standIn.pawn, "GetComponentsByClass");
        if (parts.set("ComponentClass", C.skelMeshComponent).invoke()) {
            struct Array { UObject** data; int32_t count, capacity; } list = parts.get<Array>("ReturnValue");
            for (int32_t i = 0; list.data && i < list.count && i < 32; ++i) components.push_back(list.data[i]);
        }
    }
    for (auto component : components) {
        if (!IsLive(component)) continue;
        auto found = r.materials.find(AssetPath(Prop(component, "SkeletalMesh")));
        if (found == r.materials.end()) continue;
        auto sets = r.scalarSets.find(found->first);
        for (size_t slot = 0; slot < found->second.size(); ++slot) {
            const auto& path = found->second[slot].path;
            bool full = sets != r.scalarSets.end() && slot < kEnemyMaterialSlots && !sets->second[slot].empty();
            const auto& scalars = full ? sets->second[slot] : found->second[slot].scalars;
            if (path.empty()) continue;
            auto material = FindLoadedObject(path.c_str(), materialClass);
            if (!material) {
                RequestAssetLoad(path);
                pending = true;
                continue;
            }
            auto index = static_cast<int32_t>(slot);
            Call get(component, "GetMaterial");
            UObject* current = get.set("ElementIndex", index).invoke() ? get.get<UObject*>("ReturnValue") : nullptr;
            if (scalars.empty()) {
                if (current != material)
                    Call(component, "SetMaterial").set("ElementIndex", index).set("Material", material).invoke();
                continue;
            }
            // The host's overrides (such as HC_ON) go on a dynamic instance of the asset, made once per slot.
            UObject* instance = current;
            if (!IsLive(current) || Name(current->cls) != "MaterialInstanceDynamic" || Prop(current, "Parent") != material) {
                Call create(component, "CreateDynamicMaterialInstance");
                instance = create.set("ElementIndex", index).set("SourceMaterial", material).invoke()
                               ? create.get<UObject*>("ReturnValue") : nullptr;
            }
            if (!IsLive(instance)) continue;
            for (const auto& s : scalars) {
                int32_t name = FindNameIndex(s.name.c_str());
                if (name >= 0)
                    Call(instance, "SetScalarParameterValue").set("ParameterName", FName{name, 0}).set("Value", s.value).invoke();
            }
        }
    }
    if (r.materialsPending && !pending) {
        Log("enemies: %s %s materials applied (%d meshes)", r.friendly ? "companion" : "enemy",
            IsLive(r.standIn.pawn) ? "stand-in" : "replica", static_cast<int>(r.materials.size()));
        // "Applied" only means nothing is still loading. A mesh with no list from the owner, or a slot the owner
        // could not name, keeps the engine's grey default; say which, once per list.
        for (auto component : components) {
            if (!IsLive(component)) continue;
            auto mesh = AssetPath(Prop(component, "SkeletalMesh"));
            auto found = r.materials.find(mesh);
            int unnamed = 0;
            if (found != r.materials.end())
                for (const auto& slot : found->second) unnamed += slot.path.empty();
            if (found == r.materials.end() || unnamed)
                Log("enemies: replica mesh %s keeps default materials (%s, %d unnamed slots)", mesh.c_str(),
                    found == r.materials.end() ? "no list from the owner" : "listed", unnamed);
        }
    }
    r.materialsPending = pending;
}

std::string CompanionObjectChain(UObject* object) {
    if (!object) return "null";
    std::string chain;
    UObject* current = object;
    int depth = 0;
    for (; current && depth < 16; ++depth) {
        if (!IsLive(current)) {
            char entry[48];
            std::snprintf(entry, sizeof entry, "%snot-live@%p", chain.empty() ? "" : ">",
                          static_cast<void*>(current));
            chain += entry;
            break;
        }
        char entry[192];
        std::string cls = IsLive(current->cls) ? Name(current->cls) : "?";
        std::string name = Name(current);
        std::snprintf(entry, sizeof entry, "%s%s:%s#%d@%p[flags=0x%x]",
                      chain.empty() ? "" : ">", cls.c_str(), name.c_str(), current->internalIndex,
                      static_cast<void*>(current), static_cast<unsigned int>(current->flags));
        chain += entry;
        current = current->outer;
    }
    if (current && depth == 16) chain += ">truncated";
    return chain;
}

const char* CompanionGlobalAsyncLoadState() {
    static UObject* statics = FindDefaultObject("BendGameplayStatics");
    if (!IsLive(statics)) return "unavailable";
    Call active(statics, "IsAsyncLoadingActive");
    if (!active.invoke()) return "unavailable";
    return active.get<bool>("ReturnValue") ? "active" : "idle";
}

std::string CompanionExecutableRva(uintptr_t target) {
    if (target <= ue::g.imageBase || target - ue::g.imageBase >= kExpectedImageSize) return "outside-exe";
    char rva[24];
    std::snprintf(rva, sizeof rva, "0x%llx",
                  static_cast<unsigned long long>(target - ue::g.imageBase));
    return rva;
}

std::string CompanionSetMeshVirtualRva(UObject* component) {
    constexpr size_t kSetMeshVirtualOffset = 0x928; // SetSkeletalMesh native thunk call site, build 19221447.
    if (!IsLive(component) || !component->vtable ||
        !ReadableMemory(component->vtable, kSetMeshVirtualOffset + sizeof(void*)))
        return "unavailable";
    return CompanionExecutableRva(
        reinterpret_cast<uintptr_t>(component->vtable[kSetMeshVirtualOffset / sizeof(void*)]));
}

void TraceCompanionResource(uint32_t entity, size_t meshIndex, const char* stage, const std::string& path,
                            UObject* asset, UObject* component) {
    UObject* assigned = IsLive(component) ? Prop(component, "SkeletalMesh") : nullptr;
    auto assetOwner = CompanionObjectChain(asset);
    auto componentOwner = CompanionObjectChain(component);
    auto setMeshVirtualRva = CompanionSetMeshVirtualRva(component);
    auto vtableRva = IsLive(component) && component->vtable
        ? CompanionExecutableRva(reinterpret_cast<uintptr_t>(component->vtable)) : "unavailable";
    Log("research: companion-resource entity=%u mesh=%llu stage=%s path=%s asset-live=%d asset-loaded=%s "
        "asset-owner=%s component-live=%d component-owner=%s assigned-asset=%s component-vtable-rva=%s "
        "set-mesh-virtual-rva=%s async-global=%s gpu-ready=unknown",
        entity, static_cast<unsigned long long>(meshIndex), stage, path.c_str(), IsLive(asset),
        !IsLive(asset) ? "unavailable" : IsFullyLoaded(asset) ? "yes" : "no", assetOwner.c_str(),
        IsLive(component), componentOwner.c_str(), assigned == asset && IsLive(asset) ? "yes" : "no", vtableRva.c_str(),
        setMeshVirtualRva.c_str(), CompanionGlobalAsyncLoadState());
}

bool SpawnReplica(UObject* context, EnemyReplica& r, uint32_t entity, const FVector& at) {
    static UObject* meshClass = FindClass("SkeletalMesh");
    std::vector<UObject*> assets;
    std::vector<size_t> assetPathIndices;
    for (size_t meshIndex = 0; meshIndex < r.paths.size(); ++meshIndex) {
        const auto& path = r.paths[meshIndex];
        auto asset = FindObject(path.c_str(), meshClass);
        // A mesh still in the async loader has no vertex-buffer RHI yet; the GPU skin cache faults on it.
        if (asset && !IsFullyLoaded(asset)) {
            if (r.friendly && g_cfg.companionResourceTrace)
                TraceCompanionResource(entity, meshIndex, "loading", path, asset, nullptr);
            if (!r.loadingLogged) Log("enemies: replica %u waits for %s to finish loading", entity, path.c_str());
            r.loadingLogged = true;
            if (assets.empty()) return false;
            continue;
        }
        if (!asset) {
            if (r.friendly && g_cfg.companionResourceTrace)
                TraceCompanionResource(entity, meshIndex, "resolve", path, nullptr, nullptr);
            RequestAssetLoad(path);
            if (!r.missingLogged) Log("enemies: replica %u skipped; %s is not loaded on this machine", entity, path.c_str());
            r.missingLogged = true;
            if (assets.empty()) return false;
            continue;
        }
        assets.push_back(asset);
        assetPathIndices.push_back(meshIndex);
        if (r.friendly && g_cfg.companionResourceTrace)
            TraceCompanionResource(entity, meshIndex, "resolve", path, asset, nullptr);
    }
    r.actor = SpawnMeshActor(context, at);
    if (!r.actor) return false;
    r.pose = CreatePoseableComponent(r.actor);
    bool meshSet = r.pose && Call(r.pose, "SetSkeletalMesh").set("NewMesh", assets[0]).invoke();
    if (r.friendly && g_cfg.companionResourceTrace)
        TraceCompanionResource(entity, assetPathIndices[0], "component", r.paths[assetPathIndices[0]], assets[0],
                               r.pose);
    bool ok = meshSet && r.writer.Attach(r.pose);
    if (!ok) {
        Log("enemies: replica %u could not create a poseable %s", entity, Name(assets[0]).c_str());
        DestroyReplica(r);
        return false;
    }
    for (size_t i = 1; i < assets.size(); ++i) {
        auto part = CreatePoseableComponent(r.actor);
        bool partMeshSet = part && Call(part, "SetSkeletalMesh").set("NewMesh", assets[i]).invoke();
        if (r.friendly && g_cfg.companionResourceTrace)
            TraceCompanionResource(entity, assetPathIndices[i], "component", r.paths[assetPathIndices[i]],
                                   assets[i], part);
        if (partMeshSet && Call(part, "SetMasterPoseComponent").set("NewMasterBoneComponent", r.pose).invoke())
            r.parts.push_back(part);
    }
    r.incomplete = assets.size() < r.paths.size();
    Log("enemies: replica %u %s with %d bones and %d parts%s", entity, Name(assets[0]).c_str(),
        static_cast<int>(r.writer.Table().names.size()), static_cast<int>(r.parts.size()),
        r.incomplete ? "; rebuilt once the rest has loaded" : "");
    return true;
}

void UpdateEnemyReplicas(UObject* pawn, double now) {
    if (!AcceptEnemies(now) || !pawn) {
        DestroyEnemyReplicas();
        return;
    }
    UpdateVehicleReplicas(pawn, now);
    FVector origin = WorldOrigin(pawn);
    double senderMs = g_motion.SenderMs(), standInMs = 0;
    for (auto it = g_enemyReplicas.begin(); it != g_enemyReplicas.end();) {
        auto& r = it->second;
        if (now - std::max({r.poses.LastArrival(), r.lastInfo, r.motions.LastArrival()}) > kEnemyTimeout) {
            if (IsLive(r.actor) || IsLive(r.standIn.pawn)) Log("enemies: replica %u expired", it->first);
            PeakTimer timer{g_standInStats.destroyPeakMs};
            DestroyReplica(r);
            it = g_enemyReplicas.erase(it);
            continue;
        }
        double standInStart = Now();
        bool standIn = UpdateStandIn(pawn, it->first, r, origin, senderMs, now);
        standInMs += (Now() - standInStart) * 1000;
        if (standIn) {
            // The stand-in replaces the poseable mesh.
            if (IsLive(r.actor)) {
                Call(r.actor, "K2_DestroyActor").invoke();
                r.actor = r.pose = nullptr;
                r.parts.clear();
                r.writer.Reset();
            }
            ++it;
            continue;
        }
        PoseFrame frame;
        if (r.paths.empty() || !r.poses.Sample(senderMs, frame)) {
            ++it;
            continue;
        }
        FVector at{frame.root[0] - origin.x, frame.root[1] - origin.y, frame.root[2] - origin.z};
        if (IsLive(r.actor) && r.incomplete && now - r.lastSpawnAttempt >= 1.0) {
            static UObject* meshClass = FindClass("SkeletalMesh");
            r.lastSpawnAttempt = now;
            bool loaded = std::all_of(r.paths.begin(), r.paths.end(),
                                      [](const std::string& path) { return FindLoadedObject(path.c_str(), meshClass) != nullptr; });
            if (loaded) {
                DestroyReplica(r);
                r.lastSpawnAttempt = now - 1; // rebuild now, before the loaded parts can be collected
            }
        }
        if (!IsLive(r.actor) && now - r.lastSpawnAttempt >= 1.0) {
            r.lastSpawnAttempt = now;
            if (SpawnReplica(pawn, r, it->first, at)) r.materialsPending = !r.materials.empty();
        }
        if (IsLive(r.actor) && r.materialsPending && now - r.lastSpawnAttempt >= 0.5) ApplyReplicaMaterials(r);
        if (IsLive(r.actor) && r.friendly && g_cfg.debugTools) {
            static double nextReport = 0;
            if (now >= nextReport) {
                nextReport = now + 10;
                Call self(pawn, "K2_GetActorLocation");
                FVector me = self.invoke() ? self.get<FVector>("ReturnValue") : FVector{};
                float dx = at.x - me.x, dy = at.y - me.y;
                Log("enemies: companion replica %u at (%.0f %.0f %.0f), %.0f m from the local player", it->first, at.x, at.y,
                    at.z, std::sqrt(dx * dx + dy * dy) / 100);
            }
        }
        if (IsLive(r.actor)) {
            FRotator facing{0, frame.yaw, 0};
            if (auto root = FindBone(frame, kRootBoneHash)) QuatToRotator(root->q, facing.pitch, facing.yaw, facing.roll);
            Call move(r.actor, "K2_SetActorLocationAndRotation");
            move.set("NewLocation", at).set("NewRotation", facing).setBool("bSweep", false).setBool("bTeleport", true).invoke();
            if (r.writer.Apply(frame)) ++g_enemyStats.applied;
            r.at = at;
            r.alive = (frame.flags & kPoseAlive) && frame.health > 0;
        }
        ++it;
    }
    g_standInStats.framePeakMs = std::max(g_standInStats.framePeakMs, standInMs);
}

// Shared combat: hits on replicas become real damage on the owner's pawns, in both directions.
struct EnemyHitState {
    uint32_t sequence = 0;
    struct Resend { EnemyHitPacket packet; double at; };
    std::vector<Resend> resend;
    EnemyHitDedupe dedupe;
    uint64_t sent = 0, applied = 0, ignored = 0;
} g_enemyHits;

bool HasEnemyReplicas() { return !g_enemyReplicas.empty(); }

void QueueEnemyHit(bool melee, UObject* weapon) {
    double now = Now();
    if (!g_pawn || g_passenger.pawn || g_enemyReplicas.empty() ||
        !IsLive(weapon) || !AcceptEnemies(now) || !Alive(g_pawn)) return;
    uint32_t best = 0;
    float bestDistance = 1e30f;
    FVector start{}, aim{};
    if (melee) {
        Call at(Prop(g_pawn, "Mesh"), "K2_GetComponentLocation"), facing(Prop(g_pawn, "Mesh"), "K2_GetComponentRotation");
        if (!at.invoke() || !facing.invoke()) return;
        start = at.get<FVector>("ReturnValue");
        start.z += 90;
        float yaw = (facing.get<FRotator>("ReturnValue").yaw + 90) * 3.14159265f / 180.f;
        for (const auto& [entity, r] : g_enemyReplicas) {
            if (!r.alive || r.friendly || !IsLive(r.actor)) continue;
            FVector center{r.at.x, r.at.y, r.at.z + 90};
            float dx = center.x - start.x, dy = center.y - start.y, dz = center.z - start.z;
            float distance = std::sqrt(dx * dx + dy * dy);
            if (distance > kEnemyMeleeRange || std::fabs(dz) > 160 ||
                dx * std::cos(yaw) + dy * std::sin(yaw) < distance * 0.35f || distance >= bestDistance) continue;
            best = entity;
            bestDistance = distance;
            aim = center;
        }
    } else {
        auto camera = Prop(g_controller, "PlayerCameraManager");
        Call where(camera, "GetCameraLocation"), rotation(camera, "GetCameraRotation");
        if (!where.invoke() || !rotation.invoke()) return;
        start = where.get<FVector>("ReturnValue");
        auto r = rotation.get<FRotator>("ReturnValue");
        float yaw = r.yaw * 3.14159265f / 180.f, pitch = r.pitch * 3.14159265f / 180.f;
        float s0[3]{start.x, start.y, start.z};
        float d[3]{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)};
        for (const auto& [entity, replica] : g_enemyReplicas) {
            if (!replica.alive || replica.friendly || (!IsLive(replica.actor) && !IsLive(replica.standIn.pawn))) continue;
            float feet[3]{replica.at.x, replica.at.y, replica.at.z};
            float t = AimDistanceToBody(s0, d, feet);
            if (t < 0 || t >= bestDistance) continue;
            best = entity;
            bestDistance = t;
            aim = {start.x + d[0] * t, start.y + d[1] * t, start.z + d[2] * t};
        }
    }
    if (!best) {
        if (g_cfg.discovery) Log("enemies: %s hit no replica", melee ? "melee" : "shot");
        return;
    }
    if (TraceWorld(start, aim) != 0) {
        if (g_cfg.discovery) Log("enemies: world geometry blocked the hit on %u", best);
        return;
    }
    float amount = 0;
    if (!WeaponDamage(melee, weapon, amount)) return;
    if (!++g_enemyHits.sequence) ++g_enemyHits.sequence;
    auto packet = EncodeEnemyHit(g_session, best, g_enemyHits.sequence, melee, amount);
    g_net->SendRaw(&packet, sizeof packet);
    g_enemyHits.resend.push_back({packet, now + 0.1});
    ++g_enemyHits.sent;
    Log("enemies: %s hit replica %u at %.0f cm for %.1f", melee ? "melee" : "shot", best, bestDistance, amount);
}

// Sends a 25-point gunshot hit on the nearest live replica, bypassing aim; tests the network and owner path.
bool DebugHitEnemy() {
    if (!g_pawn || !AcceptEnemies(Now())) return false;
    uint32_t best = 0;
    float bestDistance = 1e30f;
    Call me(g_pawn, "K2_GetActorLocation");
    if (!me.invoke()) return false;
    auto at = me.get<FVector>("ReturnValue");
    for (const auto& [entity, r] : g_enemyReplicas) {
        if (!r.alive || (!IsLive(r.actor) && !IsLive(r.standIn.pawn))) continue;
        float dx = r.at.x - at.x, dy = r.at.y - at.y, d = dx * dx + dy * dy;
        if (d < bestDistance) { best = entity; bestDistance = d; }
    }
    if (!best) return false;
    if (!++g_enemyHits.sequence) ++g_enemyHits.sequence;
    auto packet = EncodeEnemyHit(g_session, best, g_enemyHits.sequence, false, 25.f);
    g_net->SendRaw(&packet, sizeof packet);
    g_enemyHits.resend.push_back({packet, Now() + 0.1});
    Log("debug: hit-enemy sent 25 to replica %u at %.0f cm", best, std::sqrt(bestDistance));
    return true;
}

void ResendEnemyHits(double now) {
    for (auto it = g_enemyHits.resend.begin(); it != g_enemyHits.resend.end();) {
        if (now < it->at) { ++it; continue; }
        g_net->SendRaw(&it->packet, sizeof it->packet);
        it = g_enemyHits.resend.erase(it);
    }
}

void ReceiveEnemyHit(const char* data, int len, double now) {
    EnemyHitPacket hit;
    if (!DecodeEnemyHit(data, len, hit) || hit.session != g_peer.session || !g_peer.session) {
        ++g_enemyStats.rejected;
        return;
    }
    if (!g_pawn || !EnemyReplicationActive(now) || !g_enemyHits.dedupe.Accept(hit.session, hit.sequence)) return;
    auto source = std::find_if(g_enemySources.begin(), g_enemySources.end(),
        [&](const EnemySource& e) { return e.entity == hit.entity; });
    if (source == g_enemySources.end() || source->friendly || !IsLive(source->pawn) || !Alive(source->pawn)) {
        ++g_enemyHits.ignored;
        Log("enemies: partner hit on %u ignored; that enemy is gone", hit.entity);
        return;
    }
    Call where(source->pawn, "K2_GetActorLocation");
    if (!where.invoke()) return;
    FVector origin = WorldOrigin(g_pawn), at = where.get<FVector>("ReturnValue");
    float dx = at.x + origin.x - g_peer.pos[0], dy = at.y + origin.y - g_peer.pos[1], dz = at.z + origin.z - g_peer.pos[2];
    float range = hit.kind == 1 ? kEnemyMeleeRange + 400 : kEnemyShotRange;
    if (dx * dx + dy * dy + dz * dz > range * range) {
        ++g_enemyHits.ignored;
        Log("enemies: partner hit on %u ignored; out of range", hit.entity);
        return;
    }
    float before = 0, after = 0;
    GetProp(source->pawn, "Health", before);
    Call damage(C.statics, "ApplyDamage");
    if (!damage.set("DamagedActor", source->pawn).set("BaseDamage", hit.damage).set("EventInstigator", g_controller)
            .set("DamageCauser", g_pawn).set("DamageTypeClass", FindClass("DamageType")).invoke()) {
        Log("enemies: ApplyDamage failed for partner hit on %u", hit.entity);
        return;
    }
    GetProp(source->pawn, "Health", after);
    ++g_enemyHits.applied;
    Log("enemies: partner %s hit %s (%u) for %.1f: health %.1f -> %.1f", hit.kind == 1 ? "melee" : "shot",
        Name(source->pawn).c_str(), hit.entity, hit.damage, before, after);
}

// AI only fights pawns. A hidden stand-in with the local player's faction follows the partner avatar so local
// enemies can target them. Their melee swings (OnEnemySwing) and damage are forwarded to the partner owner.
struct PartnerProxy {
    UObject* pawn = nullptr;
    UObject* controller = nullptr;
    float health = 0, maxHealth = 0;
    double nextUnstreamedDamageLog = 0;
    uint32_t sequence = 0;
    double nextSpawn = 0, nextReport = 0, settleAt = 0, nextAggro = 0;
    struct Resend { PartnerStrikePacket packet; double at; };
    std::vector<Resend> resend;
    EnemyHitDedupe dedupe; // peer side
    bool failedLogged = false;
    uint32_t stealthSkipped = 0; // awareness updates withheld in stealth missions since the last report
    UObject* passedBy = nullptr; // the local pawn whose movement ignores the stand-in
} g_proxy;
constexpr float kProxyMaxStrike = 400.f; // larger drops are engine resets, not hits

// Both machines show enemies as pawn stand-ins (the default). The owner sends poses only until the receiver
// acknowledges its stand-in, for a receiver that cannot load the pawn class.
bool PawnEnemiesActive() { return g_cfg.pawnEnemies && (g_peer.flags & kPawnEnemies); }

uint32_t g_standInSequence = 0;
EnemyHitDedupe g_standInDedupe;

// Events travel twice over UDP, like hits; the receiver applies each sequence number once.
void SendEnemyEvent(uint32_t entity, EnemyEventKind kind, const std::string& path, bool atReceiver) {
    EnemyEventPacket packet;
    if (!EncodeEnemyEvent(g_session, entity, ++g_standInSequence, kind, path, atReceiver, packet)) return;
    g_net->SendRaw(&packet, sizeof packet);
    g_net->SendRaw(&packet, sizeof packet);
    ++g_standInStats.events;
}

void SendStandIn(EnemySource& e, const FVector& origin, uint32_t timeMs, double now) {
    EnemyMotionPacket m{};
    UObject* oneShot = nullptr;
    if (!standin::Read(e.standIn, e.pawn, m, oneShot)) return;
    Call where(e.pawn, "K2_GetActorLocation"), facing(e.pawn, "K2_GetActorRotation");
    if (!where.invoke() || !facing.invoke()) return;
    auto at = where.get<FVector>("ReturnValue");
    m.magic = kEnemyMotionMagic;
    m.version = kEnemyMotionVersion;
    m.session = g_session;
    m.entity = e.entity;
    m.timeMs = timeMs;
    m.pos[0] = at.x + origin.x;
    m.pos[1] = at.y + origin.y;
    m.pos[2] = at.z + origin.z;
    m.yaw = facing.get<FRotator>("ReturnValue").yaw;
    float health = 0;
    GetProp(e.pawn, "Health", health);
    m.health = std::isfinite(health) ? std::clamp(health, 0.f, 100000.f) : 0.f;
    Call alive(e.pawn, "IsAlive");
    bool living = alive.invoke() && alive.get<bool>("ReturnValue");
    if (living) m.flags |= kMotionAlive;
    EnemyMotionPacket check;
    if (!DecodeEnemyMotion(reinterpret_cast<const char*>(&m), sizeof m, check)) return;
    g_net->SendRaw(&m, sizeof m);
    ++g_standInStats.motions;
    g_enemyStats.bytes += sizeof m;
    if (now - e.lastInfo < 0.01) { // with each EnemyInfo, about once a second
        // The look goes first: the receiver spawns once it has the class.
        auto look = AssetPath(Prop(Prop(e.pawn, "Mesh"), "Look"));
        if (!look.empty() && look.size() < kEnemyPathLength) SendEnemyEvent(e.entity, kEnemyEventLook, look, false);
        auto path = AssetPath(e.pawn->cls);
        if (!path.empty()) SendEnemyEvent(e.entity, kEnemyEventClass, path, false);
    }
    if (oneShot) {
        auto path = AssetPath(oneShot);
        // The counter prompt belongs to the player the attack is aimed at.
        bool atPartner = IsLive(g_proxy.pawn) && standin::CurrentTarget(e.pawn) == g_proxy.pawn;
        if (!path.empty()) SendEnemyEvent(e.entity, kEnemyEventOneShot, path, atPartner);
        ++g_standInStats.oneShots;
    }
    if (e.wasAlive && !living) {
        SendEnemyEvent(e.entity, kEnemyEventDied, "", false);
        e.diedAt = now;
    }
    e.wasAlive = living;
}

void ReceiveEnemyMotion(const char* data, int len, double now) {
    EnemyMotionPacket m;
    if (!DecodeEnemyMotion(data, len, m) || m.session != g_peer.session || !g_peer.session) {
        ++g_enemyStats.rejected;
        return;
    }
    if (!AcceptEnemies(now) || !PawnEnemiesActive()) return;
    if (auto replica = ReplicaFor(m.entity)) replica->motions.Push(m, now);
}

void ReceiveEnemyEvent(const char* data, int len, double now) {
    EnemyEventPacket event;
    if (!DecodeEnemyEvent(data, len, event) || event.session != g_peer.session || !g_peer.session) {
        ++g_enemyStats.rejected;
        return;
    }
    if (!AcceptEnemies(now) || !PawnEnemiesActive() || !g_standInDedupe.Accept(event.session, event.sequence)) return;
    if (event.kind == kEnemyEventStandIn) {
        for (auto& e : g_enemySources)
            if (e.entity == event.entity) {
                if (now - e.standInAck >= kStandInAckTimeout) Log("enemies: peer shows %u as a stand-in; poses paused", e.entity);
                e.standInAck = now;
            }
        return;
    }
    auto found = g_enemyReplicas.find(event.entity);
    if (event.kind == kEnemyEventClass) {
        if (auto replica = ReplicaFor(event.entity); replica && replica->pawnClass != event.path) {
            replica->pawnClass = event.path;
            replica->standInLogged = false;
        }
        return;
    }
    if (event.kind == kEnemyEventLook) {
        if (auto replica = ReplicaFor(event.entity); replica && replica->look != event.path) {
            // The owner may pick the look after the pawn first streams, so a later one replaces it.
            replica->look = event.path;
            replica->lookLogged = false;
            replica->standIn.lookSet = false;
        }
        return;
    }
    if (found == g_enemyReplicas.end() || !IsLive(found->second.standIn.pawn)) return;
    auto& s = found->second.standIn;
    if (event.kind == kEnemyEventDied) {
        // Killing the stand-in would run the game's kill reward for the local player (a "+1 SWARMER EAR" in
        // the lab); the poseable replica shows the owner's corpse instead.
        standin::Destroy(s);
        found->second.standInDone = true;
        Log("enemies: stand-in %u died; showing the owner's corpse", event.entity);
        return;
    }
    static UObject* sequenceClass = FindClass("AnimSequence");
    auto sequence = FindLoadedObject(event.path, sequenceClass);
    if (!sequence) {
        RequestAssetLoad(event.path);
        ++g_standInStats.missing;
        return;
    }
    if (standin::PlayOneShot(s, sequence, (event.flags & kEnemyEventAtReceiver) != 0)) ++g_standInStats.played;
}

// Guest side: spawns and feeds the stand-in. False while there is none, so the poseable replica is used.
bool UpdateStandIn(UObject* pawn, uint32_t entity, EnemyReplica& r, const FVector& origin, double senderMs, double now) {
    if (!PawnEnemiesActive() || r.friendly || r.pawnClass.empty() || r.paths.empty() || r.standInDone) {
        PeakTimer timer{g_standInStats.destroyPeakMs};
        if (IsLive(r.standIn.pawn)) standin::Destroy(r.standIn);
        return false;
    }
    EnemyMotionPacket m;
    if (!r.motions.Sample(senderMs, m)) return false;
    if (!(m.flags & kMotionAlive)) { // a lost died event
        PeakTimer timer{g_standInStats.destroyPeakMs};
        standin::Destroy(r.standIn);
        r.standInDone = true;
        return false;
    }
    FVector at{m.pos[0] - origin.x, m.pos[1] - origin.y, m.pos[2] - origin.z};
    if (!IsLive(r.standIn.pawn)) {
        if (now - r.lastStandInAttempt < 1.0) return false;
        r.lastStandInAttempt = now;
        static UObject* meshClass = FindClass("SkeletalMesh");
        UObject *cls = nullptr, *body = nullptr;
        {
            PeakTimer timer{g_standInStats.lookupPeakMs};
            cls = FindLoadedObject(r.pawnClass.c_str());
            body = FindLoadedObject(r.paths[0].c_str(), meshClass);
        }
        if (!cls || !body) {
            RequestAssetLoad(cls ? r.paths[0] : r.pawnClass);
            if (!r.standInLogged) Log("enemies: stand-in %u waits for %s", entity, cls ? r.paths[0].c_str() : r.pawnClass.c_str());
            r.standInLogged = true;
            return false;
        }
        std::string error;
        bool spawned = false;
        {
            PeakTimer timer{g_standInStats.spawnPeakMs};
            spawned = standin::Spawn(pawn, cls, body, at, m.yaw, r.standIn, error);
        }
        if (!spawned) {
            ++g_standInStats.failed;
            if (!r.standInLogged) Log("enemies: stand-in %u (%s) failed: %s", entity, Name(cls).c_str(), error.c_str());
            r.standInLogged = true;
            return false;
        }
        ++g_standInStats.spawned;
        Log("enemies: stand-in %u is a %s", entity, Name(cls).c_str());
        r.materialsPending = !r.materials.empty();
    }
    // A pawn spawned from its class alone has only its main mesh (a Swarmer's head); the look adds the rest.
    if (!r.standIn.lookSet && !r.look.empty()) {
        auto look = FindLoadedObject(r.look.c_str());
        if (!look) RequestAssetLoad(r.look);
        bool set = look && IsFullyLoaded(look) && standin::SetLook(r.standIn, look);
        if (!r.lookLogged && (set || look))
            Log("enemies: stand-in %u look %s %s", entity, r.look.c_str(), set ? "set" : "could not be set");
        if (set || look) r.lookLogged = true;
        if (set) r.materialsPending = !r.materials.empty(); // the look made new parts with their own materials
    }
    if (r.materialsPending && (r.standIn.lookSet || r.look.empty()) && now - r.lastMaterialApply >= 0.5) {
        r.lastMaterialApply = now;
        ApplyReplicaMaterials(r);
    }
    {
        PeakTimer timer{g_standInStats.feedPeakMs};
        // DebugTools checks the direct weapon lookup against a full scan for the first few stand-ins.
        static int weaponChecks = 0;
        bool verify = g_cfg.debugTools && weaponChecks < 3 && !r.standIn.weaponsOff;
        standin::Feed(r.standIn, m, at, now, verify);
        if (verify && r.standIn.weaponsOff) {
            ++weaponChecks;
            Log("enemies: stand-in %u weapons: %d from its lists, %d by object scan", entity, r.standIn.weaponsDirect,
                r.standIn.weaponsScanned);
        }
    }
    if (now - r.lastStandInAck >= kStandInAckInterval) {
        r.lastStandInAck = now;
        SendEnemyEvent(entity, kEnemyEventStandIn, "", false);
    }
    r.at = at;
    r.alive = (m.flags & kMotionAlive) && m.health > 0;
    return true;
}

bool WriteFloatProp(UObject* o, const char* name, float value) {
    auto property = IsLive(o) ? FindChild(o->cls, name) : nullptr;
    if (!property) return false;
    std::memcpy(reinterpret_cast<uint8_t*>(o) + PropertyOffset(property), &value, sizeof value);
    return true;
}

// The partner on the minimap and the world map: a MapLocationActor, the game's own minimap/map icon holder,
// kept on the partner's avatar. Its component is configured before FinishSpawningActor, where it registers.
struct PartnerMarker {
    UObject* actor = nullptr;
    UObject* component = nullptr;
    double nextSpawn = 0;
    bool unavailableLogged = false, visible = false;
} g_marker;

// The marker is hidden, never destroyed: destroying it while the host travelled into a mission crashed the
// game, apparently because the map manager kept its MapLocation. It goes with the world.
void ShowPartnerMarker(bool visible) {
    if (!IsLive(g_marker.component) || g_marker.visible == visible) return;
    g_marker.visible = visible;
    Call(g_marker.component, "SetVisibility").setBool("VisibleOnMiniMap", visible).setBool("VisibleOnMap", visible).invoke();
    Log("map marker: partner marker %s", visible ? "shown" : "hidden");
}

UObject* PartnerMarkerIcon() {
    static UObject* icon = nullptr;
    if (IsLive(icon)) return icon;
    for (auto path : {"/Game/Libraries/UI/Textures/RADAR_player_on_foot.RADAR_player_on_foot",
                      "/Game/Libraries/UI/Textures/RADAR_player.RADAR_player",
                      "/Game/Libraries/UI/Textures/MAP_player.MAP_player",
                      "/Game/Libraries/UI/Textures/MAP_player_marker.MAP_player_marker"})
        if (auto found = FindObject(path); IsLive(found)) return icon = found;
    return nullptr;
}

bool SpawnPartnerMarker(const FVector& at, double now) {
    g_marker.nextSpawn = now + 10;
    static UObject* actorClass = FindClass("MapLocationActor");
    auto icon = PartnerMarkerIcon();
    if (!actorClass || !icon) {
        if (!g_marker.unavailableLogged) Log("map marker: unavailable (actor class %d, icon %d)", actorClass != nullptr, icon != nullptr);
        g_marker.unavailableLogged = true;
        return false;
    }
    FTransform xf{};
    xf.rotation = {0, 0, 0, 1};
    xf.translation = at;
    xf.scale = {1, 1, 1};
    Call begin(C.statics, "BeginSpawningActorFromClass");
    begin.set("WorldContextObject", g_pawn).set("ActorClass", actorClass).set("SpawnTransform", xf).setBool("bNoCollisionFail", true);
    if (!begin.invoke()) return false;
    auto actor = begin.get<UObject*>("ReturnValue");
    UObject* component = IsLive(actor) ? Prop(actor, "MiniMapLocationComponent") : nullptr;
    if (IsLive(component)) {
        struct LinearColor { float r, g, b, a; } color{1.0f, 0.1f, 0.9f, 1.0f};
        for (auto name : {"MinimapColor", "MarkerColor"})
            if (auto property = FindChild(component->cls, name))
                std::memcpy(reinterpret_cast<uint8_t*>(component) + PropertyOffset(property), &color, sizeof color);
        std::memcpy(reinterpret_cast<uint8_t*>(component) + PropertyOffset(FindChild(component->cls, "MapIcon")), &icon,
                    sizeof icon);
        WriteFloatProp(component, "IconScale", 1.6f);
        SetBoolProp(component, "bGetPositionFromOwner", false); // the actor has no root; Position is written each tick
        SetBoolProp(component, "bHidden", false);
        SetBoolProp(component, "bNoDirectionalIndicator", false);
        // Location type and display rule as on the player's bike, which the minimap and map draw.
        for (auto [name, value] : {std::pair{"LocationType", 1}, std::pair{"DisplayRule", 0}, std::pair{"EdgeDisplay", 1}})
            if (auto property = FindChild(component->cls, name))
                *(reinterpret_cast<uint8_t*>(component) + PropertyOffset(property)) = static_cast<uint8_t>(value);
    }
    Call finish(C.statics, "FinishSpawningActor");
    finish.set("Actor", actor).set("SpawnTransform", xf);
    if (!IsLive(actor) || !IsLive(component) || !finish.invoke()) {
        if (IsLive(actor)) Call(actor, "K2_DestroyActor").invoke();
        if (!g_marker.unavailableLogged) Log("map marker: could not spawn the partner marker");
        g_marker.unavailableLogged = true;
        return false;
    }
    Call(component, "SetVisibility").setBool("VisibleOnMiniMap", true).setBool("VisibleOnMap", true).invoke();
    g_marker.actor = actor;
    g_marker.component = component;
    g_marker.visible = true;
    Log("map marker: partner marker %s with icon %s", Name(actor).c_str(), Name(icon).c_str());
    return true;
}

void UpdatePartnerMarker(double now) {
    bool wanted = g_cfg.partnerMarker && IsLive(g_pawn) && IsLive(g_avatar.actor) && !g_avatar.hidden &&
                  now - g_lastRecv < kPeerTimeout;
    if (!wanted) {
        ShowPartnerMarker(false);
        return;
    }
    Call where(g_avatar.actor, "K2_GetActorLocation"), facing(g_avatar.actor, "K2_GetActorRotation");
    if (!where.invoke()) return;
    FVector at = where.get<FVector>("ReturnValue");
    if (!IsLive(g_marker.actor) || !IsLive(g_marker.component)) {
        g_marker.actor = g_marker.component = nullptr;
        if (now >= g_marker.nextSpawn) SpawnPartnerMarker(at, now);
        return;
    }
    ShowPartnerMarker(true);
    FRotator yaw{0, facing.invoke() ? facing.get<FRotator>("ReturnValue").yaw : 0.f, 0};
    Call(g_marker.actor, "K2_SetActorLocationAndRotation").set("NewLocation", at).set("NewRotation", yaw)
        .setBool("bSweep", false).setBool("bTeleport", true).invoke();
    // The minimap and map read the component's Position, which is not refreshed from this actor.
    if (auto property = IsLive(g_marker.component) ? FindChild(g_marker.component->cls, "Position") : nullptr)
        std::memcpy(reinterpret_cast<uint8_t*>(g_marker.component) + PropertyOffset(property), &at, sizeof at);
}

bool ProxyWanted(double now) {
    bool peerReady = g_pawn && EnemyReplicationActive(now) && (g_peer.flags & kSyncEnemies) &&
        (g_peer.flags & kHasPawn) && (g_peer.flags & kAlive) && IsLive(g_avatar.actor) && !g_avatar.hidden;
    return PartnerProxyWanted(IsHost(), peerReady, Options().freeRoam, PlayersSeparated(), !g_kept.empty());
}

void DestroyProxy(const char* why) {
    if (IsLive(g_proxy.controller)) Call(g_proxy.controller, "K2_DestroyActor").invoke();
    if (IsLive(g_proxy.pawn)) Call(g_proxy.pawn, "K2_DestroyActor").invoke();
    if (g_proxy.pawn) Log("enemies: partner stand-in removed (%s)", why);
    g_proxy.pawn = g_proxy.controller = nullptr;
}

bool SpawnProxy(const FVector& at, double now) {
    g_proxy.nextSpawn = now + 5;
    static UObject* pawnClass = FindClass("SwarmerPawn_C");
    auto library = FindDefaultObject("AIBlueprintHelperLibrary");
    Call faction(g_pawn, "GetFactionType");
    if (!pawnClass || !library || !faction.invoke()) {
        if (!g_proxy.failedLogged) Log("enemies: partner stand-in unavailable (class, spawn library or faction missing)");
        g_proxy.failedLogged = true;
        return false;
    }
    Call spawn(library, "SpawnAIFromClass");
    if (!spawn.set("WorldContextObject", g_pawn).set("PawnClass", pawnClass)
            .set("BehaviorTree", static_cast<UObject*>(nullptr)).set("Location", at)
            .set("Rotation", FRotator{}).setBool("bNoCollisionFail", true).invoke()) return false;
    auto pawn = spawn.get<UObject*>("ReturnValue");
    if (!IsLive(pawn)) return false;
    g_proxy.pawn = pawn;
    g_proxy.passedBy = nullptr;
    g_proxy.controller = Prop(pawn, "Controller");
    // No look is assigned, so the body renders nothing; stopping the brain keeps it from acting.
    static const wchar_t reason[] = L"TheysGone stand-in";
    struct { const wchar_t* data; int32_t num, max; } text{reason, static_cast<int32_t>(std::size(reason)),
        static_cast<int32_t>(std::size(reason))};
    bool stopped = Call(Prop(g_proxy.controller, "BrainComponent"), "StopLogic").set("Reason", text).invoke();
    uint8_t playerFaction = faction.get<uint8_t>("ReturnValue");
    bool factioned = Call(pawn, "SetFactionType").set("newFaction", playerFaction).invoke();
    // It is placed on the partner every tick; with gravity it fell where the ground had not loaded around a far
    // partner, and that fall damage was forwarded to the partner as an enemy hit.
    bool pinned = Call(Prop(pawn, "CharacterMovement"), "DisableMovement").invoke();
    // The engine initialises health over the next frames; the baseline is taken once it settles.
    g_proxy.health = -1;
    g_proxy.settleAt = now + 1.5;
    Call proxyFaction(pawn, "GetFactionType");
    UObject* attackManager = Prop(pawn, "m_pBendAttackManager");
    Log("enemies: partner stand-in %s player faction=%u set=%d now=%d brain stopped=%d pinned=%d attack manager %s",
        Name(pawn).c_str(), playerFaction, factioned,
        proxyFaction.invoke() ? proxyFaction.get<uint8_t>("ReturnValue") : 255, stopped, pinned,
        IsLive(attackManager) ? Name(attackManager->cls).c_str() : "none");
    return true;
}

bool IsPartnerProxy(UObject* pawn) { return pawn && pawn == g_proxy.pawn; }

void SendPartnerStrike(float damage, double now) {
    if (!++g_proxy.sequence) ++g_proxy.sequence;
    auto packet = EncodePartnerStrike(g_session, g_proxy.sequence, std::min(damage, kEnemyHitMaxDamage));
    g_net->SendRaw(&packet, sizeof packet);
    g_proxy.resend.push_back({packet, now + 0.1});
}

bool StreamedEnemyTargetsProxy(UObject* attacker, double now, bool notFreaker = false) {
    static UObject* freakerPawn = FindClass("BendFreakerPawn");
    if (!IsLive(g_proxy.pawn)) return false;
    for (const auto& source : g_enemySources) {
        if (notFreaker && IsLive(source.pawn) && freakerPawn && IsA(source.pawn, freakerPawn)) continue;
        // Info goes out less often once the peer shows a stand-in, so freshness allows for that interval.
        if ((attacker && source.pawn != attacker) || source.friendly ||
            now - source.lastInfo > kStandInInfoInterval + 2.0 ||
            !IsLive(source.pawn) || !Alive(source.pawn)) continue;
        Call target(Prop(source.pawn, "Controller"), "GetCurrentTargetPawn");
        if (target.invoke() && target.get<UObject*>("ReturnValue") == g_proxy.pawn) return true;
    }
    return false;
}

// Who hit the partner stand-in: the engine records the instigating controller on the pawn. Cleared after
// each read so one hit is never counted for the next.
std::string ProxyAttacker() {
    auto property = FindChild(g_proxy.pawn->cls, "LastHitBy");
    auto controller = Prop(g_proxy.pawn, "LastHitBy");
    if (!property || !IsLive(controller)) return "attacker not recorded";
    UObject* none = nullptr;
    std::memcpy(reinterpret_cast<uint8_t*>(g_proxy.pawn) + PropertyOffset(property), &none, sizeof none);
    auto attacker = Prop(controller, "Pawn");
    for (const auto& source : g_enemySources)
        if (source.pawn == attacker && IsLive(source.pawn))
            return "from streamed enemy " + std::to_string(source.entity);
    return "from UNSTREAMED " + (IsLive(attacker) ? Name(attacker->cls) : Name(controller->cls));
}

void UpdatePartnerProxy(double now) {
    for (auto it = g_proxy.resend.begin(); it != g_proxy.resend.end();) {
        if (now < it->at) { ++it; continue; }
        g_net->SendRaw(&it->packet, sizeof it->packet);
        it = g_proxy.resend.erase(it);
    }
    if (!ProxyWanted(now)) {
        if (g_proxy.pawn) DestroyProxy("partner unavailable");
        return;
    }
    Call where(g_avatar.actor, "K2_GetActorLocation");
    if (!where.invoke()) return;
    FVector at = where.get<FVector>("ReturnValue");
    at.z += 95; // the avatar stands on its feet; the pawn is placed by its capsule centre
    if (!IsLive(g_proxy.pawn)) {
        g_proxy.pawn = g_proxy.controller = nullptr;
        if (now >= g_proxy.nextSpawn) SpawnProxy(at, now);
        return;
    }
    if (!Alive(g_proxy.pawn)) {
        DestroyProxy("it died");
        return;
    }
    if (g_proxy.passedBy != g_pawn) {
        // The stand-in is teleported onto the partner's spot; its capsule then pushed the local player out of the
        // overlap, lifting the host 4 m until its pawn was lost while a teleporting guest was held on it.
        bool ignored = Call(Prop(g_pawn, "CapsuleComponent"), "IgnoreActorWhenMoving").set("Actor", g_proxy.pawn)
                           .setBool("bShouldIgnore", true).invoke();
        ignored = Call(Prop(g_proxy.pawn, "CapsuleComponent"), "IgnoreActorWhenMoving").set("Actor", g_pawn)
                      .setBool("bShouldIgnore", true).invoke() && ignored;
        g_proxy.passedBy = g_pawn;
        Log("enemies: the player and the partner stand-in pass through each other (%d)", ignored);
    }
    Call move(g_proxy.pawn, "K2_SetActorLocation");
    move.set("NewLocation", at).setBool("bSweep", false).invoke();
    float health = 0, maxHealth = 0;
    if (now >= g_proxy.settleAt && GetProp(g_proxy.pawn, "Health", health) && std::isfinite(health)) {
        GetProp(g_proxy.pawn, "MaxHealth", maxHealth);
        if (g_proxy.health <= 0) {
            g_proxy.health = health;
            g_proxy.maxHealth = maxHealth;
            Log("enemies: partner stand-in health settled at %.1f of %.1f", health, maxHealth);
        } else if (maxHealth != g_proxy.maxHealth) {
            // AI health scales with light and weather after spawning (200 -> 160 in daylight, 1.5–23 s after the
            // spawn); that drop reached the partner as a 40-point hit while no enemy was near.
            Log("enemies: partner stand-in rescaled to %.1f of %.1f; not a hit", health, maxHealth);
            g_proxy.health = health;
            g_proxy.maxHealth = maxHealth;
        } else if (health < g_proxy.health - 0.01f) {
            float damage = g_proxy.health - health;
            if (damage <= kProxyMaxStrike) {
                auto attacker = ProxyAttacker();
                // Freaker melee reaches the partner through OnEnemySwing. Health lost here with no recorded
                // attacker came from horde crowd members the partner cannot see (lab, 2026-12-14: 24 such
                // hits killed the guest in a second once five horde pawns were streamed), so it counts only
                // when the attacker is a streamed enemy or a streamed non-freaker is fighting the stand-in.
                bool named = attacker.rfind("from streamed enemy", 0) == 0;
                bool unnamed = attacker == "attacker not recorded";
                if (named || (unnamed && StreamedEnemyTargetsProxy(nullptr, now, true))) {
                    SendPartnerStrike(damage, now);
                    Log("enemies: partner stand-in took %.1f %s; forwarded to the owner", damage, attacker.c_str());
                } else if (now >= g_proxy.nextUnstreamedDamageLog) {
                    g_proxy.nextUnstreamedDamageLog = now + 1.0;
                    Log("enemies: partner stand-in took %.1f %s; not forwarded (no streamed enemy targeting it)",
                        damage, attacker.c_str());
                }
            } else Log("enemies: partner stand-in health jumped by %.1f; not forwarded", damage);
            WriteFloatProp(g_proxy.pawn, "Health", g_proxy.health);
        }
    }
    if (now >= g_proxy.nextAggro) {
        // Enemies only notice the stand-in on their own when they see it; nearer ones are told about it.
        g_proxy.nextAggro = now + 0.5;
        auto Distance = [](FVector a, FVector b) {
            return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
        };
        FVector localAt{};
        Call self(g_pawn, "K2_GetActorLocation");
        if (self.invoke()) localAt = self.get<FVector>("ReturnValue");
        for (const auto& e : g_enemySources) {
            if (e.friendly || !IsLive(e.pawn) || !Alive(e.pawn)) continue;
            Call loc(e.pawn, "K2_GetActorLocation");
            if (!loc.invoke()) continue;
            FVector p = loc.get<FVector>("ReturnValue");
            if (Distance(p, at) >= Distance(p, localAt) || Distance(p, at) > 4000) continue;
            auto controller = Prop(e.pawn, "Controller");
            Call current(controller, "GetCurrentTargetPawn");
            if (current.invoke() && current.get<UObject*>("ReturnValue") == g_proxy.pawn) continue;
            if (g_mission.flags & kMissionStealth) {
                Call target(controller, "GetCurrentTargetPawn");
                bool fighting = target.invoke() && target.get<UObject*>("ReturnValue") != nullptr;
                if (!ProxyAwarenessAllowed(g_mission.flags, fighting)) {
                    ++g_proxy.stealthSkipped;
                    continue;
                }
            }
            Call aware(controller, "SetAwarenessOfPawn"), faction(controller, "SetFactionValueOfPawn");
            aware.set("awarePawn", g_proxy.pawn).set("AwarenessLevel", 1.f).invoke();
            faction.set("targetPawn", g_proxy.pawn).set("Value", 1.f).invoke();
        }
    }
    if (now >= g_proxy.nextReport) {
        g_proxy.nextReport = now + 15;
        int onProxy = 0, onHost = 0, total = 0, dead = 0;
        float nearest = -1;
        int awareness = -1;
        FVector proxyAt{};
        Call proxyWhere(g_proxy.pawn, "K2_GetActorLocation");
        bool proxyKnown = IsLive(g_proxy.pawn) && proxyWhere.invoke();
        if (proxyKnown) proxyAt = proxyWhere.get<FVector>("ReturnValue");
        for (const auto& e : g_enemySources) {
            if (e.friendly) continue;
            if (!IsLive(e.pawn) || !Alive(e.pawn)) {
                ++dead;
                continue;
            }
            auto controller = Prop(e.pawn, "Controller");
            Call target(controller, "GetCurrentTargetPawn");
            if (!target.invoke()) continue;
            ++total;
            auto t = target.get<UObject*>("ReturnValue");
            onProxy += t && t == g_proxy.pawn;
            onHost += t && t == g_pawn;
            Call loc(e.pawn, "K2_GetActorLocation");
            if (t && t == g_proxy.pawn && proxyKnown && loc.invoke()) {
                FVector p = loc.get<FVector>("ReturnValue");
                float d = std::sqrt((p.x - proxyAt.x) * (p.x - proxyAt.x) + (p.y - proxyAt.y) * (p.y - proxyAt.y) +
                                    (p.z - proxyAt.z) * (p.z - proxyAt.z));
                if (nearest < 0 || d < nearest) {
                    nearest = d;
                    Call aware(controller, "GetAwarenessOfPawn");
                    awareness = aware.set("PawnInQuestion", g_proxy.pawn).invoke() ? aware.get<uint8_t>("ReturnValue") : 255;
                }
            }
        }
        if (total || dead)
            Log("enemies: %d living streamed enemies target the partner %d (nearest %.0f cm, awareness %d), the local "
                "player %d (%d dead)", total, onProxy, nearest, awareness, onHost, dead);
        if (g_proxy.stealthSkipped) {
            Log("enemies: stealth mission '%s': %u awareness updates for the partner withheld from enemies "
                "that are not fighting", g_mission.code.c_str(), g_proxy.stealthSkipped);
            g_proxy.stealthSkipped = 0;
        }
    }
}

// Freaker swings at the stand-in play in full but their hit test only damages the player, so the swing
// itself (the MeleeArmed anim notify) is what gets forwarded when it comes from an enemy within reach.
constexpr float kProxySwingReach = 260.f;
float SwingDamage(UObject* pawn) {
    std::string cls = Name(pawn->cls);
    if (cls.find("Swarmer") != std::string::npos || cls.find("Newt") != std::string::npos) return 12.f;
    if (cls.find("Breaker") != std::string::npos || cls.find("Reacher") != std::string::npos) return 35.f;
    if (cls.find("Wolf") != std::string::npos || cls.find("Rager") != std::string::npos) return 20.f;
    return 15.f;
}

// [Research] AttackTrace=1: the first three of each attack-like event per class, to learn which events an
// enemy kind raises when it shoots or swings at the partner stand-in.
void TraceAttackEvent(UObject* obj, UObject* fn) {
    static const char* const kNames[] = {"OnFired", "OnWeaponFired", "StartFire", "StartMeleeAttack", "OnAttackStart",
                                         "OnSuccessfulAttack", "AnimNotify_MeleeAttack_Start", "ReceiveAnyDamage",
                                         "ReceivePointDamage", "Received_NotifyBegin"};
    static std::vector<int> indices;
    static std::map<std::pair<int, UObject*>, int> seen;
    if (indices.empty()) for (auto name : kNames) indices.push_back(FindNameIndex(name));
    if (!IsLive(obj) || std::find(indices.begin(), indices.end(), fn->name.index) == indices.end()) return;
    std::string cls = Name(obj->cls);
    if (fn->name.index == indices.back() && cls.find("Melee") == std::string::npos &&
        cls.find("Shoot") == std::string::npos && cls.find("Fire") == std::string::npos) return;
    if (obj == g_pawn || ++seen[{fn->name.index, obj->cls}] > 3) return;
    Log("attack-trace: %s on %s", Name(fn).c_str(), FullName(obj).substr(0, 150).c_str());
}

void OnEnemySwing(UObject* notify, UObject* fn, void* parms) {
    static int begin = FindNameIndex("Received_NotifyBegin");
    static UObject* armedClass = nullptr;
    if (!parms || fn->name.index != begin || !IsLive(notify)) return;
    if (notify->cls != armedClass) {
        if (armedClass || Name(notify->cls) != "AnimNotify_MeleeArmed_C") return;
        armedClass = notify->cls;
    }
    auto mesh = *static_cast<UObject**>(parms);
    Call owner(mesh, "GetOwner");
    if (!IsLive(mesh) || !owner.invoke()) return;
    auto pawn = owner.get<UObject*>("ReturnValue");
    if (!IsLive(pawn) || pawn == g_proxy.pawn || pawn == g_pawn) return;
    Call target(Prop(pawn, "Controller"), "GetCurrentTargetPawn");
    if (!target.invoke()) {
        // Horde members promoted to pawns have no AI controller, so their target cannot be read here.
        static double nextLog = 0;
        if (g_cfg.debugTools && IsLive(g_proxy.pawn) && Now() >= nextLog) {
            nextLog = Now() + 2;
            Call a(pawn, "K2_GetActorLocation"), b(g_proxy.pawn, "K2_GetActorLocation");
            if (a.invoke() && b.invoke()) {
                FVector p = a.get<FVector>("ReturnValue"), q = b.get<FVector>("ReturnValue");
                Log("enemies: %s swung without a controller %.0f cm from the partner; not forwarded",
                    Name(pawn).c_str(), std::sqrt((p.x - q.x) * (p.x - q.x) + (p.y - q.y) * (p.y - q.y) +
                                                  (p.z - q.z) * (p.z - q.z)));
            }
        }
        return;
    }
    auto victim = target.get<UObject*>("ReturnValue");
    if (victim != g_proxy.pawn || !IsLive(g_proxy.pawn)) return;
    double now = Now();
    if (!StreamedEnemyTargetsProxy(pawn, now)) {
        static double nextLog = 0;
        if (now >= nextLog) {
            nextLog = now + 2;
            Log("enemies: %s swung at the partner; not forwarded (not in the enemy stream)", Name(pawn).c_str());
        }
        return;
    }
    Call a(pawn, "K2_GetActorLocation"), b(g_proxy.pawn, "K2_GetActorLocation");
    if (!a.invoke() || !b.invoke()) return;
    FVector p = a.get<FVector>("ReturnValue"), q = b.get<FVector>("ReturnValue");
    float dx = p.x - q.x, dy = p.y - q.y, dz = p.z - q.z;
    float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (distance > kProxySwingReach) {
        static double nextLog = 0;
        if (Now() >= nextLog) {
            nextLog = Now() + 5;
            Log("enemies: %s swung at the partner from %.0f cm; out of reach", Name(pawn).c_str(), distance);
        }
        return;
    }
    float damage = SwingDamage(pawn);
    SendPartnerStrike(damage, now);
    uint32_t entity = 0;
    for (const auto& source : g_enemySources)
        if (source.pawn == pawn) entity = source.entity;
    Log("enemies: %s (enemy %u) swung at the partner from %.0f cm; forwarded %.0f", Name(pawn).c_str(), entity,
        distance, damage);
}

void ReceivePartnerStrike(const char* data, int len) {
    PartnerStrikePacket strike;
    if (!DecodePartnerStrike(data, len, strike) || strike.session != g_peer.session || !g_peer.session) {
        ++g_enemyStats.rejected;
        return;
    }
    if (!g_pawn || !Alive(g_pawn) || !g_proxy.dedupe.Accept(strike.session, strike.sequence)) return;
    float before = 0, after = 0;
    GetProp(g_pawn, "Health", before);
    Call damage(C.statics, "ApplyDamage");
    if (!damage.set("DamagedActor", g_pawn).set("BaseDamage", strike.damage)
            .set("EventInstigator", static_cast<UObject*>(nullptr)).set("DamageCauser", static_cast<UObject*>(nullptr))
            .set("DamageTypeClass", FindClass("DamageType")).invoke()) {
        Log("enemies: ApplyDamage failed for a partner enemy strike");
        return;
    }
    GetProp(g_pawn, "Health", after);
    Log("enemies: partner enemy hit you for %.1f: health %.1f -> %.1f", strike.damage, before, after);
}

UObject* TargetOf(UObject* pawn) {
    Call target(Prop(pawn, "Controller"), "GetCurrentTargetPawn");
    return target.invoke() ? target.get<UObject*>("ReturnValue") : nullptr;
}

// Runs before SendEnemies so the sources from the previous ownership are still known at a change.
void UpdateHandoff(double now) {
    bool active = g_pawn && EnemyReplicationActive(now) && (g_peer.flags & kSyncEnemies);
    if (!active) {
        if (!g_kept.empty()) Log("enemies: dropped %d kept enemies; enemy sync stopped", static_cast<int>(g_kept.size()));
        g_kept.clear();
        g_wasSeparated = false;
        return;
    }
    // The host tracks its proxy for the guest; the guest tracks itself and its proxy for the host.
    UObject* player = IsHost() ? g_proxy.pawn : g_pawn;
    bool playerHere = IsLive(player);
    bool sample = now >= g_nextHandoffCheck;
    if (sample) {
        g_nextHandoffCheck = now + 0.5;
        // Engagement is sampled continuously so a change is judged on the recent fight, not one instant.
        if (playerHere) {
            g_guestPresentAt = now;
            for (auto& e : g_enemySources) {
                if (e.friendly || !IsLive(e.pawn) || !Alive(e.pawn)) continue;
                auto target = TargetOf(e.pawn);
                if (target == player || (!IsHost() && IsLive(g_proxy.pawn) && target == g_proxy.pawn))
                    e.onGuest = now;
            }
        }
    }
    bool separated = PlayersSeparated();
    if (separated != g_wasSeparated) {
        g_wasSeparated = separated;
        g_kept.clear();
        // The side giving up the region keeps what was fighting the guest shortly before.
        int dead = 0, others = 0;
        if (IsHost() == separated) {
            for (const auto& e : g_enemySources) {
                if (e.friendly) continue;
                if (!IsLive(e.pawn) || !Alive(e.pawn)) ++dead;
                else if (!FightingAtHandoff(e.onGuest, now, playerHere, g_guestPresentAt)) ++others;
                else g_kept[e.pawn] = {now, now};
            }
        }
        Log("enemies: %s; keeping %d enemies that are fighting the guest (of %d sources: %d dead, %d not)",
            separated ? "regions split" : "regions merged", static_cast<int>(g_kept.size()),
            static_cast<int>(g_enemySources.size()), dead, others);
    }
    if (g_kept.empty() || !sample) return;
    for (auto it = g_kept.begin(); it != g_kept.end();) {
        bool alive = IsLive(it->first) && Alive(it->first);
        // Interest can't be judged while the stand-in is absent, so the calm clock waits for it.
        auto target = alive ? TargetOf(it->first) : nullptr;
        if (alive && (!playerHere || target == player ||
                (!IsHost() && IsLive(g_proxy.pawn) && target == g_proxy.pawn)))
            it->second.engaged = now;
        if (KeepHandedEnemy(alive, it->second.engaged, it->second.since, now)) { ++it; continue; }
        Log("enemies: released kept %s (%s)", IsLive(it->first) ? Name(it->first).c_str() : "enemy",
            !alive ? "dead or gone" : now - it->second.since >= kHandoffMax ? "time limit" : "lost interest");
        it = g_kept.erase(it);
        if (g_kept.empty()) Log("enemies: ownership handoff complete");
    }
}

// While the host streams enemies, the guest's own hostile AI is removed and its spawners are paused, so
// the only enemies the guest sees are the host's. Enemies the guest kept at a reunion are left alone until
// released, and clearing the paused spawners waits for them. Spawners resume when the session ends.
struct LocalAISuppression {
    int32_t cursor = 0;
    bool active = false, masksLogged = false, cleared = false;
    // class -> 0 other, 1 AI pawn, 2 spawn area, 3 crowd generator, 4 ambient generator
    std::unordered_map<UObject*, uint8_t> kinds;
    std::vector<UObject*> areas, generators, ambient;
    std::unordered_map<UObject*, double> despawned; // controller -> last attempt
    uint64_t removed = 0;
    double time = 0;
} g_suppress;

bool SuppressionWanted(double now) {
    return Options().hostSave && !IsHost() && g_pawn && AcceptEnemies(now) && (g_peer.flags & kSyncEnemies) &&
        !(g_peer.flags & kSeparated);
}

void ReleaseLocalAI() {
    if (!g_suppress.active) return;
    for (auto a : g_suppress.areas)
        if (IsLive(a)) Call(a, "SetAreaActive").setBool("activeArea", true).invoke();
    for (auto g : g_suppress.generators)
        if (IsLive(g)) Call(g, "SetPaused").setBool("bPaused", false).invoke();
    for (auto g : g_suppress.ambient)
        if (IsLive(g)) Call(g, "ResetGlobalSpawnLimit").invoke();
    Log("enemies: local AI resumed (%d spawn areas, %d crowd generators, %d ambient generators)",
        static_cast<int>(g_suppress.areas.size()), static_cast<int>(g_suppress.generators.size()),
        static_cast<int>(g_suppress.ambient.size()));
    g_suppress = LocalAISuppression{};
}

template <typename T> bool Remember(std::vector<T>& list, T item) {
    if (std::find(list.begin(), list.end(), item) != list.end()) return false;
    list.push_back(item);
    return true;
}

void ClearAmbientGenerator(UObject* generator) {
    bool cleared = Call(generator, "ForceDespawnAll").setBool("resetSpawnedCount", false)
        .setBool("resetToKilled", false).setBool("Delay", false).invoke();
    Log("enemies: ambient generator %s despawn all=%d", Name(generator).c_str(), cleared);
}

// Returns a live AI pawn to its spawner the way the game does when the player rides away.
void DespawnLocalAI(UObject* pawn, double now) {
    auto controller = Prop(pawn, "Controller");
    if (!IsLive(controller) || !Alive(pawn)) return;
    bool pooled = false, inUse = true;
    uint8_t pooledMask = 0, inUseMask = 0;
    bool read = GetBoolProp(controller, "bPooledSpawn", pooled, &pooledMask) &&
        GetBoolProp(controller, "bPooledSpawnInUse", inUse, &inUseMask);
    if (!g_suppress.masksLogged) {
        g_suppress.masksLogged = true;
        Log("enemies: pool flags read=%d masks 0x%02x/0x%02x", read, pooledMask, inUseMask);
    }
    if (read && pooled && !inUse) return; // parked in the pool, not in the world
    if (IsPartnerProxy(pawn) || g_kept.count(pawn) || !SharedEnemy(pawn, g_pawn)) return;
    auto [last, first] = g_suppress.despawned.try_emplace(controller, -100.0);
    if (now - last->second < 5) return;
    last->second = now;
    bool ok = false;
    for (auto generator : g_suppress.ambient) {
        if (!IsLive(generator)) continue;
        ok = Call(generator, "DespawnUnit").set("Controller", controller).setBool("notifyDespawn", true)
            .setBool("runFullDespawn", true).invoke();
        if (ok) break;
    }
    if (!ok) ok = Call(controller, "Despawn").setBool("notifyDespawn", true).invoke();
    ++g_suppress.removed;
    if (first) Log("enemies: despawned local %s%s%s", Name(pawn).c_str(), pooled ? " (pooled)" : "", ok ? "" : " FAILED");
}

void SuppressLocalAI(double now) {
    if (!SuppressionWanted(now)) {
        ReleaseLocalAI();
        return;
    }
    static UObject* aiClass = FindClass("BendAIPawn");
    static UObject* areaClass = FindClass("BendAmbientSpawnArea");
    static UObject* crowdClass = FindClass("BendCrowdGenerator");
    static UObject* ambientClass = FindClass("BendAmbientGenerator");
    if (!g_suppress.active) {
        g_suppress.active = true;
        Log("enemies: the host owns enemies; despawning local hostile AI");
    }
    double start = Now();
    int32_t count = ObjectCount();
    int32_t end = std::min(count, g_suppress.cursor + std::max<int32_t>(2048, count / 60));
    for (int32_t i = g_suppress.cursor; i < end; ++i) {
        auto o = ObjectAt(i);
        if (!o || !o->cls || !o->outer || IsDefaultOrArchetype(o) || !IsLive(o->cls)) continue;
        auto [kind, added] = g_suppress.kinds.try_emplace(o->cls, 0);
        if (added) {
            kind->second = ClassIsA(o->cls, aiClass) ? 1 : ClassIsA(o->cls, areaClass) ? 2 :
                ClassIsA(o->cls, crowdClass) ? 3 : ClassIsA(o->cls, ambientClass) ? 4 : 0;
        }
        if (!kind->second || !IsLive(o)) continue;
        switch (kind->second) {
        case 1: DespawnLocalAI(o, now); break;
        case 2:
            if (Remember(g_suppress.areas, o)) Call(o, "SetAreaActive").setBool("activeArea", false).invoke();
            break;
        case 3:
            if (Remember(g_suppress.generators, o)) {
                Call(o, "SetPaused").setBool("bPaused", true).invoke();
                if (g_suppress.cleared) Call(o, "DestroyGeneratedCrowdMembers").invoke();
            }
            break;
        case 4:
            if (Remember(g_suppress.ambient, o)) {
                bool limited = Call(o, "OverrideGlobalSpawnLimitNEW").set("newLimit", 0).invoke();
                Log("enemies: ambient generator %s spawn limit 0=%d", Name(o).c_str(), limited);
                if (g_suppress.cleared) ClearAmbientGenerator(o);
            }
            break;
        }
    }
    g_suppress.cursor = end >= count ? 0 : end;
    // Generated members may include enemies the guest kept, so spawners are cleared once those are released.
    if (!g_suppress.cleared && g_kept.empty()) {
        g_suppress.cleared = true;
        for (auto g : g_suppress.generators)
            if (IsLive(g)) Call(g, "DestroyGeneratedCrowdMembers").invoke();
        for (auto g : g_suppress.ambient)
            if (IsLive(g)) ClearAmbientGenerator(g);
    }
    g_suppress.time += Now() - start;
}

bool OwnWindowFocused() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

void TeleportToPartner(UObject* pawn, double now) {
    if (g_debug.pawn) {
        DebugError("End the debug test session before teleporting to a partner");
        return;
    }
    if (!pawn || g_motion.Empty() || now - g_lastRecv > kPeerTimeout || !EndPassenger(false)) return;
    const auto& s = g_motion.Latest();
    if (!(s.flags & kHasPawn)) return;
    Call riding(pawn, "IsInVehicle");
    if (riding.invoke() && riding.get<bool>("ReturnValue")) {
        g_settingsError = "Dismount before teleporting";
        return;
    }
    FVector origin = WorldOrigin(pawn);
    FVector partner{s.pos.x - origin.x, s.pos.y - origin.y, s.pos.z - origin.z};
    // Far away the ground at the partner is not loaded yet; the player is held there until it is, as with move-by.
    Call me(pawn, "K2_GetActorLocation");
    if (me.invoke()) {
        auto at = me.get<FVector>("ReturnValue");
        float dx = partner.x - at.x, dy = partner.y - at.y;
        if (dx * dx + dy * dy > kFarTeleport * kFarTeleport) {
            g_move = {true, {s.pos.x, s.pos.y, s.pos.z}, now, true};
            Log("teleported to partner %s; holding %.0f m away until the ground there loads", g_remoteName.c_str(),
                std::sqrt(dx * dx + dy * dy) / 100);
            return;
        }
    }
    FVector dest{};
    const char* placed = SpotBeside(partner, s.yaw, dest) ? "beside" : "on";
    Call(Prop(pawn, "CharacterMovement"), "StopMovementImmediately").invoke();
    if (!Call(pawn, "K2_SetActorLocation").set("NewLocation", dest).setBool("bSweep", false)
            .setBool("bTeleport", true).invoke()) {
        g_settingsError = "Teleport failed; check the plugin log";
        return;
    }
    Log("teleported %s partner %s", placed, g_remoteName.c_str());
}

// MapLocationFastTravel: the spots the game itself puts the player and the bike at a fast-travel destination.
struct FastTravelLocation {
    bool available;
    uint8_t pad[15];
    FTransform player, bike;
};
static_assert(sizeof(FastTravelLocation) == 112 && offsetof(FastTravelLocation, bike) == 64, "MapLocationFastTravel");

struct TravelSpot {
    UObject* actor = nullptr;
    FastTravelLocation where{};
    FVector local{}; // the player spot relative to the current world origin
    float distance = 0;
};

float QuatYaw(const FQuat& q) {
    float values[4] = {q.x, q.y, q.z, q.w}, pitch = 0, yaw = 0, roll = 0;
    QuatToRotator(values, pitch, yaw, roll);
    return yaw;
}

// Fast-travel locations, nearest to `at` (relative to the world origin) first. Their spots may be stored relative to
// the origin or absolute; whichever lies nearer the location's own volume is taken.
std::vector<TravelSpot> TravelSpots(const FVector& at, const FVector& origin) {
    static UObject* locationClass = FindClass("MapLocationFastTravelActor");
    std::vector<TravelSpot> spots;
    if (!locationClass) return spots;
    for (int32_t i = 0, count = ObjectCount(); i < count; ++i) {
        auto o = ObjectAt(i);
        if (!o || !o->cls || !o->outer || IsDefaultOrArchetype(o) || !ClassIsA(o->cls, locationClass) || !IsLive(o))
            continue;
        TravelSpot spot{o};
        Call where(o, "K2_GetActorLocation");
        if (!GetProp(o, "FastTravelLocation", spot.where) || !where.invoke()) continue;
        auto volume = where.get<FVector>("ReturnValue");
        auto t = spot.where.player.translation;
        FVector shifted{t.x - origin.x, t.y - origin.y, t.z - origin.z};
        spot.local = std::hypot(shifted.x - volume.x, shifted.y - volume.y) < std::hypot(t.x - volume.x, t.y - volume.y)
                         ? shifted : t;
        spot.distance = std::hypot(spot.local.x - at.x, spot.local.y - at.y);
        spots.push_back(spot);
    }
    std::sort(spots.begin(), spots.end(), [](const auto& a, const auto& b) { return a.distance < b.distance; });
    return spots;
}

// The game's own fast travel (fade, loading, bike and clock), without the map menu's checks and fuel cost.
bool RequestFastTravel(const TravelSpot& spot) {
    Call mode(C.statics, "GetGameMode");
    if (!IsLive(g_pawn) || !mode.set("WorldContextObject", g_pawn).invoke()) return false;
    return Call(mode.get<UObject*>("ReturnValue"), "RequestFastTravel")
        .set("PlayerTransform", spot.where.player).set("BikeTransform", spot.where.bike)
        .set("TravelDestination", FName{}).invoke();
}

bool DebugFastTravel(const std::string& arg) {
    if (!IsLive(g_pawn)) return DebugError("fast-travel needs a gameplay pawn");
    Call me(g_pawn, "K2_GetActorLocation");
    if (!me.invoke()) return DebugError("fast-travel cannot read the player position");
    FVector origin = WorldOrigin(g_pawn);
    auto spots = TravelSpots(me.get<FVector>("ReturnValue"), origin);
    Log("fast-travel: %d locations; world origin (%.0f %.0f %.0f)", static_cast<int>(spots.size()), origin.x, origin.y, origin.z);
    for (const auto& spot : spots) {
        auto t = spot.where.player.translation;
        Log("fast-travel: %s available=%d %.0f m spot (%.0f %.0f %.0f) yaw %.0f bike (%.0f %.0f %.0f)",
            Name(spot.actor).c_str(), spot.where.available, spot.distance / 100, t.x, t.y, t.z,
            QuatYaw(spot.where.player.rotation), spot.where.bike.translation.x, spot.where.bike.translation.y,
            spot.where.bike.translation.z);
    }
    if (arg.empty()) return true;
    for (const auto& spot : spots) {
        if (Name(spot.actor).find(arg) == std::string::npos) continue;
        if (!RequestFastTravel(spot)) return DebugError("RequestFastTravel failed");
        Log("fast-travel: travelling to %s, %.0f m away", Name(spot.actor).c_str(), spot.distance / 100);
        return true;
    }
    return DebugError("No fast-travel location matches the argument");
}

// The nearest interactable (bedroll, door, pickup) whose name contains `arg`: a far one is approached first, a
// near one is used as if its hold prompt had completed.
bool DebugInteract(const std::string& arg) {
    static UObject* interactClass = FindClass("BendBasicInteract");
    Call me(g_pawn, "K2_GetActorLocation");
    if (!interactClass || !IsLive(g_pawn) || !me.invoke()) return DebugError("interact needs a gameplay pawn");
    FVector at = me.get<FVector>("ReturnValue"), where{};
    UObject* best = nullptr;
    float bestDistance = 1e30f;
    for (int32_t i = 0, count = ObjectCount(); i < count; ++i) {
        auto o = ObjectAt(i);
        if (!o || !o->cls || !o->outer || IsDefaultOrArchetype(o) || !ClassIsA(o->cls, interactClass) || !IsLive(o) ||
            Name(o).find(arg) == std::string::npos) continue;
        Call loc(o, "K2_GetActorLocation");
        if (!loc.invoke()) continue;
        auto p = loc.get<FVector>("ReturnValue");
        float d = std::sqrt((p.x - at.x) * (p.x - at.x) + (p.y - at.y) * (p.y - at.y) + (p.z - at.z) * (p.z - at.z));
        if (d < bestDistance) best = o, bestDistance = d, where = p;
    }
    if (!best) return DebugError("No interactable matches the argument");
    uint8_t inside = 0, enabled = 0, interacting = 0;
    GetProp(best, "InsideInteractRange", inside);
    GetProp(best, "InteractCurrentlyEnabled", enabled);
    GetProp(best, "Interacting", interacting);
    Log("interact: %s %.1f m away at (%.0f %.0f %.0f) in range=%d enabled=%d interacting=%d", Name(best).c_str(),
        bestDistance / 100, where.x, where.y, where.z, inside, enabled, interacting);
    if (bestDistance > 250) {
        FVector spot{where.x, where.y, where.z + 100};
        if (!SpotBeside(where, 0, spot, 120)) Log("interact: no free spot beside it; standing on it");
        Call(Prop(g_pawn, "CharacterMovement"), "StopMovementImmediately").invoke();
        Call(g_pawn, "K2_SetActorLocation").set("NewLocation", spot).setBool("bSweep", false).setBool("bTeleport", true)
            .invoke();
        Log("interact: moved beside it; run interact again to use it");
        return true;
    }
    bool used = Call(best, "OnInputSucceeded").invoke();
    Log("interact: used %s (%d)", Name(best).c_str(), used);
    return used || DebugError("OnInputSucceeded failed");
}

// Guest: travel along when the host fast travels away from them.
struct RegroupState {
    bool travelling = false;
    bool atSpot = false;
    double started = 0;
    TravelSpot spot;
    int follows = 0;
} g_regroupState;

void PlaceBeside(UObject* actor, const FVector& center, float yaw, float distance, const char* what) {
    FVector dest{};
    if (!IsLive(actor) || !SpotBeside(center, yaw, dest, distance, actor)) {
        Log("regroup: no free spot beside the host for the %s", what);
        return;
    }
    if (UObject* movement = Prop(actor, "CharacterMovement")) Call(movement, "StopMovementImmediately").invoke();
    Call(actor, "K2_SetActorLocation").set("NewLocation", dest).setBool("bSweep", false).setBool("bTeleport", true).invoke();
    Log("regroup: placed the %s beside the host", what);
}

void UpdateRegroup(double now) {
    auto& r = g_regroupState;
    if (r.travelling) {
        Call me(g_pawn, "K2_GetActorLocation");
        if (!IsLive(g_pawn) || !me.invoke()) return;
        auto at = me.get<FVector>("ReturnValue");
        bool there = std::hypot(at.x - r.spot.local.x, at.y - r.spot.local.y) < 3000;
        bool black = BlackScreenActive();
        bool arrived = there && !black;
        // Encampments stream many sublevels; a second game on the same PC kept the black screen up for 2 min.
        if (!arrived && now - r.started > 240) {
            r.travelling = false;
            Log("regroup: fast travel did not arrive within 240 s (at the spot=%d black screen=%d)", there, black);
        }
        if (there && black && !r.atSpot) {
            r.atSpot = true;
            Log("regroup: at the spot after %.1f s; waiting for the black screen to end", now - r.started);
        }
        if (!arrived || now - r.started < 3 || g_motion.Empty()) return;
        r.travelling = false;
        // Both travelled to the same spot; step aside so the two players and bikes do not overlap.
        FVector origin = WorldOrigin(g_pawn);
        const auto& host = g_motion.Latest();
        PlaceBeside(g_pawn, {host.pos.x - origin.x, host.pos.y - origin.y, host.pos.z - origin.z}, host.yaw, 150, "player");
        UObject* bike = PlayerVehicle(g_pawn);
        Call bikeAt(bike, "K2_GetActorLocation");
        if (bike && bikeAt.invoke())
            PlaceBeside(bike, bikeAt.get<FVector>("ReturnValue"), QuatYaw(r.spot.where.bike.rotation), 300, "bike");
        Log("regroup: arrived %.0f m from the host after %.1f s", std::hypot(host.pos.x - origin.x - at.x,
            host.pos.y - origin.y - at.y) / 100, now - r.started);
        return;
    }
    if (!g_cfg.followTravel || !IsGuest() || !g_regroup.Pending() || !IsLive(g_pawn) || now < g_localSettledAt ||
        g_menuPause.localMenu || !Alive(g_pawn) || g_debug.pawn || now - g_lastRecv > kPeerTimeout)
        return;
    Call me(g_pawn, "K2_GetActorLocation");
    if (!me.invoke()) return;
    FVector origin = WorldOrigin(g_pawn), at = me.get<FVector>("ReturnValue");
    using Step = regroup::Tracker::Step;
    Step step = g_regroup.Poll({at.x + origin.x, at.y + origin.y, at.z + origin.z}, now);
    auto target = g_regroup.Target();
    if (step == Step::wait || step == Step::none) return;
    if (step != Step::follow) {
        Log("regroup: host moved %.0f m; not following (%s)", regroup::Horizontal(g_regroup.From(), target) / 100,
            step == Step::together ? "already together" : step == Step::apart ? "we were apart" : "expired");
        return;
    }
    ++r.follows;
    FVector local{target.x - origin.x, target.y - origin.y, target.z - origin.z};
    auto spots = TravelSpots(local, origin);
    if (!spots.empty() && spots.front().distance < 8000 && EndPassenger(false) && RequestFastTravel(spots.front())) {
        r = {true, false, now, spots.front(), r.follows};
        Log("regroup: host fast travelled %.0f m to %s; following", regroup::Horizontal(g_regroup.From(), target) / 100,
            Name(spots.front().actor).c_str());
        ui::Notify("Theys Gone", "Travelling with " + g_remoteName);
        return;
    }
    // Checkpoint reloads, mission transitions and test moves also jump; the player decides whether to follow those.
    Log("regroup: host moved %.0f m, not to a fast-travel spot; leaving it to the player",
        regroup::Horizontal(g_regroup.From(), target) / 100);
    ui::Notify("Theys Gone", g_remoteName + " is far away now; " +
                                 std::string(g_cfg.teleportKey == 0x76 ? "press F7" : "use the teleport key") + " to join them");
}

void HandleTeleport(UObject* pawn, double now) {
    bool down = OwnWindowFocused() && (GetAsyncKeyState(g_cfg.teleportKey) & 0x8000);
    bool pressed = down && !g_teleportHeld;
    g_teleportHeld = down;
    if (pressed) TeleportToPartner(pawn, now);
}

bool InGameplay(UObject* pawn) {
    if (!pawn) return false;
    Call mode(C.statics, "GetGameMode");
    if (!mode.set("WorldContextObject", pawn).invoke()) return false;
    auto gameMode = mode.get<UObject*>("ReturnValue");
    uint8_t menu = 0;
    Call loading(gameMode, "GetIsShowingLoadingScreenFromSaveGameLoad");
    if (!IsLive(gameMode) || !GetProp(gameMode, "bIsMainMenuActive", menu) || menu > 1 || !loading.invoke()) {
        static bool reported = false;
        if (!reported) {
            reported = true;
            Log("gameplay: could not verify game/menu/loading state; gameplay features blocked");
        }
        g_settingsError = "Game state unavailable; gameplay features are blocked";
        return false;
    }
    return !menu && !loading.get<bool>("ReturnValue");
}

double g_lastHudTick = -1;

bool PartnerConnected(double now) {
    return now - g_lastRecv < kPeerTimeout;
}

void UpdateMenuPause(double now) {
    if (g_menuPause.controller != g_controller) {
        g_menuPause = {};
        g_menuPause.controller = g_controller;
    }
    if (!IsLive(g_controller) || g_menuPause.failed) return;
    bool connected = PartnerConnected(now);
    if (!g_menuPause.ready) {
        if (!connected) return;
        if (!IsLive(C.statics) ||
            !g_menuPause.status.Bind(g_controller->cls, "GetPausedStatus", {"IsGamePaused", "CameraTickEnabled"}) ||
            !g_menuPause.set.Bind(C.statics->cls, "SetGamePaused", {"WorldContextObject", "bPaused", "ReturnValue"})) {
            g_menuPause.failed = true;
            Log("menu pause: native pause APIs unavailable; pause unchanged");
            return;
        }
        g_menuPause.ready = true;
    }
    bool menu = false;
    if (!ReadPauseMenu(menu) || !g_menuPause.status.Invoke(g_controller)) {
        g_menuPause.failed = true;
        g_menuPause.localMenu = false;
        Log("menu pause: could not read menu/pause state; timing control disabled");
        return;
    }
    g_menuPause.localMenu = IsLive(g_pawn) && menu;
    auto target = MenuPauseTarget(connected, g_menuPause.localMenu, (g_peer.flags & kMenuPause) != 0,
                                 g_menuPause.managed);
    bool tutorialOpen = (g_tutorialSync.localOpen && TutorialBlocksPause(g_tutorialSync.localKind)) ||
        (connected && g_tutorialSync.peerOpen && TutorialBlocksPause(g_tutorialSync.peerKind) &&
         now - g_tutorialSync.peerReceivedAt <= 1.5);
    if (tutorialOpen || g_tutorialSync.pauseManaged)
        target = tutorialOpen || (target && *target);
    if (!target) return;
    if (*target != g_menuPause.status.Get<bool>(0)) {
        g_menuPause.set.Set(0, g_controller);
        g_menuPause.set.Set(1, *target);
        // This build returns false after a successful unpause; verify the resulting state instead.
        if (!g_menuPause.set.Invoke(C.statics) || !g_menuPause.status.Invoke(g_controller) ||
            g_menuPause.status.Get<bool>(0) != *target) {
            g_menuPause.failed = true;
            g_menuPause.localMenu = false;
            Log("menu pause: could not %s game; timing control disabled", *target ? "pause" : "resume");
            return;
        }
        Log("menu pause: %s local=%d peer=%d tutorial=%d connected=%d", *target ? "paused" : "running",
            g_menuPause.localMenu, (g_peer.flags & kMenuPause) != 0, tutorialOpen, connected);
    }
    g_tutorialSync.pauseManaged = tutorialOpen && *target;
    if (!tutorialOpen && g_tutorialSync.pauseManaged) g_tutorialSync.pauseManaged = false;
    g_menuPause.managed = connected && g_menuPause.localMenu;
}

void UpdateWeaponWheelTime(double now) {
    if (g_wheelTime.controller != g_controller) {
        g_wheelTime = {};
        g_wheelTime.controller = g_controller;
    }
    if (!IsLive(g_controller) || g_wheelTime.failed) return;
    if (!g_wheelTime.ready) {
        if (!PartnerConnected(now)) return;
        auto property = FindChild(g_controller->cls, "WeaponWheel_DID");
        g_wheelTime.statics = FindDefaultObject("BendGameplayStatics");
        if (!property || Name(property->cls) != "IntProperty" ||
            !IsLive(g_wheelTime.statics) ||
            !g_wheelTime.reset.Bind(g_wheelTime.statics->cls, "ResetBendTimeDilation", {"DilationID"}) ||
            !g_wheelTime.set.Bind(g_wheelTime.statics->cls, "SetBendTimeDilation", {"TimeDilation", "DilationID"})) {
            g_wheelTime.failed = true;
            Log("menu time: weapon-wheel timing APIs unavailable; slowdown unchanged");
            return;
        }
        g_wheelTime.requestOffset = PropertyOffset(property);
        if (g_wheelTime.requestOffset < 0) {
            g_wheelTime.failed = true;
            Log("menu time: invalid weapon-wheel request property; slowdown unchanged");
            return;
        }
        g_wheelTime.ready = true;
    }
    bool open = false;
    if (!GetBoolProp(g_controller, "WeaponWheelActive", open)) {
        g_wheelTime.failed = true;
        Log("menu time: weapon-wheel state unavailable; slowdown unchanged");
        return;
    }
    auto request = reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(g_controller) + g_wheelTime.requestOffset);
    auto action = g_wheelTime.policy.Evaluate(PartnerConnected(now), open, *request);
    if (action == WheelTimeAction::none) return;
    if (action == WheelTimeAction::suppress) {
        float scale = 0;
        auto settingsClass = FindDefaultObject("GameUserSettings");
        Call settings(settingsClass, "GetGameUserSettings");
        if (!GetProp(g_controller, "WeaponWheelTimeDilation", scale) || !settings.invoke()) {
            g_wheelTime.failed = true;
            Log("menu time: weapon-wheel scale unavailable; slowdown unchanged");
            return;
        }
        Call speed(settings.get<UObject*>("ReturnValue"), "GetGameSpeedFloat");
        if (!speed.invoke()) {
            g_wheelTime.failed = true;
            Log("menu time: game-speed multiplier unavailable; slowdown unchanged");
            return;
        }
        g_wheelTime.dilation = scale * speed.get<float>("ReturnValue");
        // Native scale 1 creates no request, leaving a stale ID that may belong to another effect.
        if (!std::isfinite(g_wheelTime.dilation) || g_wheelTime.dilation <= 0 || g_wheelTime.dilation == 1) {
            g_wheelTime.failed = true;
            Log("menu time: unsupported weapon-wheel dilation %.4f; timing control disabled", g_wheelTime.dilation);
            return;
        }
        g_wheelTime.reset.Set(0, *request);
        if (!g_wheelTime.reset.Invoke(g_wheelTime.statics)) {
            g_wheelTime.failed = true;
            Log("menu time: could not remove weapon-wheel slowdown");
            return;
        }
        // Remove only the wheel's request; resetting global time would also erase focus and combat effects.
        g_wheelTime.policy.Suppressed(*request);
        Log("menu time: removed weapon-wheel slowdown request=%d scale=%.4f", *request, g_wheelTime.dilation);
    } else {
        g_wheelTime.set.Set(0, g_wheelTime.dilation);
        g_wheelTime.set.Set(1, int32_t{-1});
        if (!g_wheelTime.set.Invoke(g_wheelTime.statics)) {
            g_wheelTime.failed = true;
            Log("menu time: could not restore single-player weapon-wheel slowdown");
            return;
        }
        auto restored = g_wheelTime.set.Get<int32_t>(1);
        if (restored == -1) {
            g_wheelTime.failed = true;
            Log("menu time: single-player weapon-wheel slowdown returned no request ID");
            return;
        }
        *request = restored;
        g_wheelTime.policy.Clear();
        Log("menu time: restored single-player weapon-wheel slowdown request=%d", *request);
    }
}

std::string PartnerName() {
    std::string steamName = g_kind == session::Kind::Steam ? g_steam.PartnerName() : std::string();
    return !steamName.empty() ? steamName : g_remoteName.empty() ? "Your partner" : g_remoteName;
}

// Forgets the current partner and everything replicated from them.
void ResetPartner() {
    if (g_passenger.pawn) EndPassenger(true);
    DestroyAvatar();
    DestroyBike();
    DestroyEnemyReplicas();
    g_motion.Clear();
    g_bodyPoses.Clear();
    g_bikePoses.Clear();
    g_lastRecv = -100;
    g_peer = {};
    g_remoteName.clear();
    if (!++g_consent) ++g_consent;
}

// Tells a connected partner that this player is ending or leaving the session (protocol v14 kLeaving).
void SendGoodbye() {
    if (!PartnerConnected(g_tickNow)) return;
    StatePacket p{};
    p.magic = kMagic;
    p.version = kProtocolVersion;
    p.extra = kLeaving;
    p.session = g_session;
    p.targetSession = g_peer.session;
    p.consent = g_consent;
    std::snprintf(p.name, sizeof p.name, "%s", session::TruncateUtf8(LocalName(), sizeof p.name - 1).c_str());
    for (int i = 0; i < 3; ++i) {
        p.seq = ++g_seq;
        g_net->Send(p);
    }
    Log("network: sent goodbye to the partner");
}

void LeaveSession() {
    if (g_kind == session::Kind::None && !g_steam.InLobby()) return;
    SendGoodbye();
    std::string partner = std::move(g_announcedPartner);
    g_announcedPartner.clear();
    if (g_steam.InLobby()) g_steam.Leave();
    if (!partner.empty()) g_events.Add(partner + " disconnected");
    g_udp.SetIdle();
    g_kind = session::Kind::None;
    g_net = &g_udp;
    ResetPartner();
}

void HostSteamSession() {
    if (!g_steam.Available() || g_steam.Busy()) return;
    LeaveSession();
    g_steam.Host(g_steam.Visibility());
    g_kind = session::Kind::Steam;
    g_net = &g_steam;
}

void JoinSteamSession(uint64_t lobby) {
    if (!g_steam.Available() || g_steam.Busy() || !lobby) return;
    g_sandboxJoinWarning = g_saveTransferJoinWarning = false;
    LeaveSession();
    g_steam.Join(lobby);
    g_kind = session::Kind::Steam;
    g_net = &g_steam;
}

void HostLanSession() {
    if (!g_udpOpen) {
        g_events.Add("LAN unavailable: UDP port " + std::to_string(g_cfg.port) + " is in use");
        return;
    }
    LeaveSession();
    g_udp.Listen();
    g_kind = session::Kind::LanHost;
    g_net = &g_udp;
    Log("network: hosting a LAN game on UDP %u", g_udp.Port());
}

void JoinLanSession(const session::LanHost& host) {
    if (!g_udpOpen) return;
    g_sandboxJoinWarning = g_saveTransferJoinWarning = false;
    LeaveSession();
    g_udp.Connect(host.address, host.port);
    g_kind = session::Kind::LanJoin;
    g_net = &g_udp;
    Log("network: joining LAN host %s", host.name.c_str());
}

// Follows Steam when it enters or loses a lobby on its own (overlay invites, +connect_lobby, kicks).
void SyncSessionKind() {
    bool steamActive = g_steam.InLobby() || g_steam.Joining();
    if (steamActive && g_kind != session::Kind::Steam) {
        Log("network: switching to the Steam lobby");
        g_sandboxJoinWarning = g_saveTransferJoinWarning = false;
        if (g_kind != session::Kind::None) ResetPartner();
        g_udp.SetIdle();
        g_kind = session::Kind::Steam;
        g_net = &g_steam;
    } else if (g_kind == session::Kind::Steam && !steamActive && !g_steam.Busy()) {
        g_kind = session::Kind::None;
        g_net = &g_udp;
        ResetPartner();
    }
}

std::string g_guestHost;       // the host's name, kept for the message when the session ends

// Ends this guest's session with one message saying what happened and what comes next. On a borrowed
// (sandboxed) host save nothing the guest does is kept, so gameplay returns to the main menu shortly after.
void EndGuestSession(session::GuestEnd end, double now) {
    bool sandboxed = SaveGuardActive(), inGame = IsLive(g_pawn);
    bool keep = session::KeepGuestSession(end, g_cfg.autoLan, sandboxed);
    g_announcedPartner.clear(); // this message replaces "X disconnected"
    if (!keep) LeaveSession();
    static const char* const kNames[] = {"none", "left", "host ended", "host gone", "host unreachable", "save failed"};
    Log("session: guest session ended (%s, host %s, sandbox %d, in game %d)", kNames[static_cast<int>(end)],
        g_guestHost.empty() ? "?" : g_guestHost.c_str(), sandboxed, inGame);
    g_events.Add(session::GuestEndText(end, g_guestHost, sandboxed, inGame));
    g_returnToTitleAt = sandboxed && inGame ? now + session::kReturnToTitleSeconds : -1;
}

void UpdateGuestLink(double now) {
    static bool wasGuest = false, everConnected = false;
    static double joinedAt = 0;
    bool ended = g_steam.TakeHostEnded();
    ended = std::exchange(g_hostSaidBye, false) || ended;
    bool guest = IsGuest();
    if (guest && !wasGuest) {
        joinedAt = now;
        everConnected = false;
        g_guestHost.clear();
    }
    if (guest && PartnerConnected(now)) {
        everConnected = true;
        g_guestHost = PartnerName();
    }
    // A Steam lobby that lost its host has already been left, so the previous tick's role counts.
    auto end = session::CheckGuestLink({guest || (wasGuest && ended), everConnected, now - joinedAt, now - g_lastRecv,
                                        ended, g_cfg.autoLan});
    wasGuest = guest;
    if (end == session::GuestEnd::None) return;
    wasGuest = false;
    EndGuestSession(end, now);
}

// Leaves gameplay on a borrowed host save through the engine's own return to the main menu (the game's
// default map). Cancelled when the player reconnects, joins someone else or already left gameplay.
void UpdateReturnToTitle(double now) {
    if (g_returnToTitleAt < 0) return;
    if (PartnerConnected(now) || (!g_cfg.autoLan && IsGuest()) || !IsLive(g_pawn) || !IsLive(g_controller)) {
        g_returnToTitleAt = -1;
        Log("session: return to the main menu cancelled");
        return;
    }
    if (now < g_returnToTitleAt) return;
    g_returnToTitleAt = -1;
    // The pause menu's QUIT TO MAIN MENU ends in this game-mode event. PlayerController.ClientReturnToMainMenu
    // travels to "?closed" instead, which hung the game thread on build 19221447.
    Call back(FindLive("BendGameMode"), "GoToMainMenu");
    if (!back.ok()) {
        Log("session: BendGameMode.GoToMainMenu is unavailable; the guest stays in the world");
        ui::Notify("CO-OP", "Cannot return safely to the main menu. Quit to desktop before trying again.");
        return;
    }
    if (SaveGuardActive()) {
        std::string recoveryError;
        if (!SaveGuardRecover(recoveryError)) {
            Log("session: cannot prepare the guest's saves for the main menu: %s", recoveryError.c_str());
            g_events.Add("Cannot prepare your saves for the main menu; quit to desktop");
            ui::Notify("CO-OP", "Cannot prepare your saves for the main menu. Quit to desktop before trying again.");
            return;
        }
        // A LAN reconnect must request a new host save after the old one was quarantined.
        SaveTransferGuestReset();
    }
    if (back.invoke()) {
        Log("session: returning to the main menu (BendGameMode.GoToMainMenu)");
        return;
    }
    Log("session: BendGameMode.GoToMainMenu is unavailable; the guest stays in the world");
    ui::Notify("CO-OP", "Cannot return safely to the main menu. Quit to desktop before trying again.");
}

// Drop-in hosting: once in gameplay, a player outside any session opens their own Steam lobby, and its
// visibility decides who can join. Failures are logged and retried quietly.
void AutoHost(double now) {
    static double nextAttempt = 0;
    bool idle = g_kind == session::Kind::None && !g_steam.InLobby() && !g_steam.Joining() && !g_steam.Busy();
    if (!session::ShouldAutoHost({g_steam.Available(), g_cfg.autoLan, IsLive(g_pawn), idle, SaveGuardActive()}) ||
        now < nextAttempt)
        return;
    nextAttempt = now + 30;
    Log("network: opening this player's %s Steam lobby", session::VisibilityName(g_steam.Visibility()));
    HostSteamSession();
}

// A guest who joined on the title menu continues onto the host's save as soon as it is installed, as
// START GAME would. Once per installed save, so returning to the title later never starts the game again.
void AutoStartGuest(double now) {
    static bool done = false;
    static int attempts = 0;
    static double nextAttempt = 0;
    if (!SaveGuardPinned()) {
        done = false;
        attempts = 0;
        return;
    }
    if (done || !IsGuest() || IsLive(g_pawn) || g_saveLoading || now < nextAttempt) return;
    nextAttempt = now + 2;
    if (ui::StartFromTitle()) {
        done = true;
        Log("save transfer: host save installed; continuing onto it from the title menu");
    } else if (ui::TitleMenuShown() && ++attempts >= 10) {  // the game may still be loading its title menu
        done = true;
        Log("save transfer: could not continue from the title menu automatically; START GAME loads the host save");
    }
}

void SendBeacon(double now) {
    static double next = 0;
    if (g_kind != session::Kind::LanHost || now < next) return;
    next = now + 1;
    session::Beacon beacon;
    beacon.port = g_udp.Port();
    beacon.session = g_session;
    beacon.open = PartnerConnected(now) ? 0 : 1;
    std::snprintf(beacon.name, sizeof beacon.name, "%s", session::TruncateUtf8(LocalName(), sizeof beacon.name - 1).c_str());
    g_udp.Broadcast(&beacon, sizeof beacon,
                    {static_cast<uint16_t>(g_cfg.port), static_cast<uint16_t>(g_cfg.peerPort), static_cast<uint16_t>(27777)});
}

std::string LanHostLabel(const session::LanHost& host) {
    in_addr address{};
    address.s_addr = host.address;
    char ip[INET_ADDRSTRLEN] = "?";
    inet_ntop(AF_INET, &address, ip, sizeof ip);
    return host.name + " (" + ip + ")";
}

session::View SessionView(double now) {
    session::View view;
    view.inGame = g_pawn != nullptr;
    view.steamAvailable = g_steam.Available();
    view.kind = g_kind;
    view.host = IsHost() && !g_steam.Joining();
    view.busy = g_steam.Busy();
    view.searching = g_steam.Searching();
    view.canHost = !SaveGuardActive();
    view.startReady = !IsGuest() || (HostOptionsKnown() && (!Options().hostSave || SaveGuardPinned()));
    view.visibility = g_steam.Visibility();
    view.connected = PartnerConnected(now);
    view.partner = PartnerName();
    for (const auto& lobby : g_steam.Friends()) view.friends.push_back(lobby.name);
    for (const auto& lobby : g_steam.PublicLobbies()) view.publicLobbies.push_back(lobby.name);
    for (const auto& host : g_lan.Hosts()) view.lanHosts.push_back(LanHostLabel(host));
    view.settings = {g_settings.jacket, g_settings.trousers, g_settings.capColor, g_settings.cap,
                     g_settings.passengers, g_settings.friendlyFire, g_friendlyFireArmed};
    std::vector<std::string> notes;
    if (g_settings.friendlyFire)
        notes.push_back(g_peer.flags & kFriendlyFire ? "Friendly fire ACTIVE" : "Partner has not enabled friendly fire");
    if (auto transfer = SaveTransferStatus(TransferContext(now)); !transfer.empty()) notes.push_back(transfer);
    if (!g_settingsError.empty()) notes.push_back(g_settingsError);
    for (const auto& note : notes) view.notice += (view.notice.empty() ? "" : " / ") + note;
    if (g_sandboxJoinWarning)
        view.titleWarning = "CO-OP JOIN BLOCKED\nSave sandbox failed. Join cancelled to protect your saves.\n"
                            "See TheysGone.log for details.";
    else if (g_saveTransferJoinWarning)
        view.titleWarning = "CO-OP JOIN BLOCKED\nHost save failed. Join cancelled to protect your saves.\n"
                            "See TheysGone.log for details.";
    return view;
}

void ChangeSettings() {
    if (!++g_consent) ++g_consent;
    SaveSettings();
}

void RunMenuCommand(const ui::Command& command) {
    using session::Action;
    if (command.action != Action::ToggleFriendlyFire) g_friendlyFireArmed = false;
    auto cycle = [](int& palette) {
        palette = (palette + 1) % kPaletteCount;
        ChangeSettings();
    };
    switch (command.action) {
    case Action::Teleport: g_teleportRequested = true; break;
    case Action::CycleJacket: cycle(g_settings.jacket); break;
    case Action::CycleTrousers: cycle(g_settings.trousers); break;
    case Action::CycleCapColor: cycle(g_settings.capColor); break;
    case Action::ToggleCap:
        g_settings.cap = !g_settings.cap;
        ChangeSettings();
        break;
    case Action::TogglePassengers:
        g_settings.passengers = !g_settings.passengers;
        ChangeSettings();
        break;
    case Action::ToggleFriendlyFire:
        if (!g_settings.friendlyFire && !g_friendlyFireArmed) {
            g_friendlyFireArmed = true;
            break;
        }
        g_settings.friendlyFire = !g_settings.friendlyFire;
        g_friendlyFireArmed = false;
        ChangeSettings();
        break;
    case Action::HostLan: HostLanSession(); break;
    case Action::BrowseJoin:
        g_lan.Clear();
        if (g_kind == session::Kind::None) g_udp.Browse();
        break;
    case Action::BrowsePublic: g_steam.RequestPublic(); break;
    case Action::JoinFriend:
        if (command.index < g_steam.Friends().size()) JoinSteamSession(g_steam.Friends()[command.index].lobby);
        break;
    case Action::JoinPublic:
        if (command.index < g_steam.PublicLobbies().size()) JoinSteamSession(g_steam.PublicLobbies()[command.index].lobby);
        break;
    case Action::JoinLan:
        if (command.index < g_lan.Hosts().size()) JoinLanSession(g_lan.Hosts()[command.index]);
        break;
    case Action::Invite: g_steam.Invite(); break;
    case Action::CycleVisibility: {
        auto next = session::NextVisibility(g_steam.Visibility());
        g_steam.SetVisibility(next);
        static const wchar_t* const kIniNames[] = {L"private", L"friends", L"public"};
        if (!WritePrivateProfileStringW(L"Coop", L"Visibility", kIniNames[static_cast<int>(g_steam.Visibility())],
                                       (g_basePath + L".ini").c_str()))
            g_events.Add("Could not save lobby visibility to the INI");
        break;
    }
    case Action::Leave:
        if (IsGuest()) EndGuestSession(session::GuestEnd::Left, g_tickNow);
        else LeaveSession();
        break;
    case Action::Refresh:
        if (ui::CurrentPage() == session::Page::Public) g_steam.RequestPublic();
        break;
    default: break;
    }
}

uint64_t g_logged = 0;

// A guest whose save sandbox cannot start leaves the session: staying would write the shared session's
// progress into its real saves. Once active, the sandbox lasts until the player is back on the title menu.
bool UpdateGuestSaveProtection(bool hostSave) {
    static bool wasGuest = false;
    bool guest = IsGuest();
    bool inGame = IsLive(g_pawn);
    g_sandboxJoinWarning = session::NextJoinWarning(g_sandboxJoinWarning, guest && !wasGuest, inGame, false);
    g_saveTransferJoinWarning = session::NextJoinWarning(g_saveTransferJoinWarning, guest && !wasGuest, inGame, false);
    if (guest && hostSave && !SaveGuardActive() && !g_cfg.debugFailSaveGuard) SaveGuardEnable();
    if (savepolicy::GuestMustLeaveUnprotected(hostSave, guest, SaveGuardActive())) {
        Log("save guard: sandbox unavailable; leaving the session so your real saves are not written");
        g_sandboxJoinWarning = session::NextJoinWarning(g_sandboxJoinWarning, false, inGame, true);
        LeaveSession();
        g_events.Add("Join blocked: save sandbox failed");
        if (inGame)
            ui::Notify("Theys Gone", "Join blocked: the save sandbox failed, so your saves would not be protected. "
                                     "See TheysGone.log, or ask the host to set HostSave=0 for separate saves.");
        wasGuest = false;
        return false;
    }
    // EndGuestSession tells the player; this only records it.
    if (wasGuest && !guest && SaveGuardActive())
        Log("save guard: left the session; the sandbox stays active until the title menu");
    wasGuest = guest;
    return true;
}

// Releases the sandbox after a former guest has spent a few seconds on the title menu outside a session.
void UpdateSaveGuardRelease(double now) {
    static double titleSince = -1;
    bool idle = SaveGuardActive() && g_kind == session::Kind::None && !g_steam.InLobby() && !g_steam.Joining() &&
                !IsLive(g_pawn) && !g_saveLoading && !g_loadVerificationPending && g_returnToTitleAt < 0 &&
                ui::TitleMenuShown();
    // CONTINUE or LOAD GAME before the release would load the former guest's own save into the sandbox.
    ui::HoldTitleMenu(idle);
    if (!idle) {
        titleSince = -1;
        return;
    }
    if (titleSince < 0) titleSince = now;
    if (now - titleSince < savepolicy::kSandboxReleaseSeconds) return;
    titleSince = -1;
    ui::HoldTitleMenu(false);
    SaveGuardRelease();
    SaveTransferGuestReset();
    ui::TitleSavesChanged();
    g_events.Add("Your own saves are available again");
}

void UpdateSession(double now) {
    for (auto& text : g_steam.TakeEvents()) g_events.Add(std::move(text));
    UpdateGuestLink(now);
    UpdateReturnToTitle(now);
    UpdateSaveGuardRelease(now);
    SyncSessionKind();
    g_lan.Prune(now);
    SendBeacon(now);
    auto page = ui::CurrentPage();
    if (page == session::Page::Join) g_steam.RefreshFriends(now);
    if (g_kind == session::Kind::None && g_udp.GetMode() == UdpPeer::Mode::Browse && page != session::Page::Join)
        g_udp.SetIdle();
    AutoHost(now);
    AutoStartGuest(now);
    ui::Update(now, SessionView(now), g_events);
    for (const auto& command : ui::TakeCommands()) RunMenuCommand(command);
    // Session events also appear as native HUD notifications during gameplay.
    if (now < g_notifyRetryAt) return;
    for (const auto& entry : g_events.Since(g_notified)) {
        if (entry.serial > g_logged) {
            g_logged = entry.serial;
            Log("session event: %s", entry.text.c_str());
        }
        if (g_pawn && !ui::MenuOpen() && !ui::Notify("CO-OP", entry.text)) {
            g_notifyRetryAt = now + 1;
            break;
        }
        g_notified = entry.serial;
    }
}

std::string Lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return value;
}

bool IsMissionDiscoveryName(const std::string& value) {
    static const std::vector<std::string> tokens = [] {
        std::vector<std::string> list{"mission", "objective", "checkpoint", "savegame", "loadgame", "playerprofile"};
        std::stringstream extra(Lowercase(g_cfg.missionDiscoveryTokens));
        for (std::string token; std::getline(extra, token, ',');)
            if (!token.empty()) list.push_back(token);
        return list;
    }();
    std::string lower = Lowercase(value);
    for (const auto& token : tokens)
        if (lower.find(token) != std::string::npos) return true;
    return false;
}

void TraceMissionEvent(UObject* obj, UObject* fn) {
    if (!g_cfg.missionDiscovery || !IsLive(obj) || !IsLive(obj->cls) || !IsLive(fn)) return;
    auto relevantName = [](int32_t index) {
        static std::unordered_map<int32_t, bool> relevantNames;
        auto found = relevantNames.find(index);
        if (found != relevantNames.end()) return found->second;
        bool relevant = IsMissionDiscoveryName(NameString(index));
        relevantNames.emplace(index, relevant);
        return relevant;
    };
    if (!relevantName(obj->cls->name.index) && !relevantName(fn->name.index)) return;
    std::string className = Name(obj->cls), functionName = Name(fn);

    std::string key = className + "." + functionName;
    static std::unordered_set<std::string> emitted;
    static bool limitReported = false;
    if (emitted.contains(key)) return;
    if (emitted.size() >= 512) {
        if (!limitReported) {
            Log("mission discovery: stopped after 512 unique signatures");
            limitReported = true;
        }
        return;
    }
    emitted.insert(key);

    auto function = reinterpret_cast<const uint8_t*>(fn);
    uint16_t paramsSize = *reinterpret_cast<const uint16_t*>(function + off::FunctionParmsSize);
    std::string signature = className + "." + functionName + " parms=" + std::to_string(paramsSize);
    auto parameter = *reinterpret_cast<UObject* const*>(function + off::StructChildren);
    size_t parameterCount = 0;
    for (; parameter;) {
        if (++parameterCount > 64) {
            signature += " [parameter list truncated]";
            break;
        }
        if (!IsLive(parameter) || !IsLive(parameter->cls)) {
            signature += " [invalid parameter metadata]";
            break;
        }
        std::string propertyType = Name(parameter->cls);
        int offset = -1, size = 0;
        if (propertyType.ends_with("Property")) {
            offset = PropertyOffset(parameter);
            size = *reinterpret_cast<const int32_t*>(
                reinterpret_cast<const uint8_t*>(parameter) + off::PropertyElementSize);
        }
        signature += " [" + Name(parameter) + ":" + propertyType + "@" +
                     std::to_string(offset) + "+" + std::to_string(size) + "]";
        parameter = *reinterpret_cast<UObject* const*>(
            reinterpret_cast<const uint8_t*>(parameter) + off::FieldNext);
    }
    Log("mission discovery: %s", signature.c_str());
}

bool g_teleportAfterLoad = false;

// A guest in gameplay switches to the host's save as soon as it is installed: the newest save in the
// sandbox is the host's, so an in-place reload loads it. Retried while the pins say it has not loaded.
void LoadAdoptedSave(double now) {
    static double nextAttempt = 0;
    if (!SaveGuardPinned() || !IsLive(g_pawn) || g_saveLoading || g_loadVerificationPending || now < nextAttempt)
        return;
    if (auto manager = FindWorldManager()) {
        Call cinematic(manager, "GetIsCinematicActive");
        if (cinematic.invoke() && cinematic.get<bool>("ReturnValue")) return;
    }
    nextAttempt = now + 30;
    if (!AdoptedReloadAllowed(g_adoptedReloads)) {
        if (g_adoptedReloads++ == kAdoptedReloadAttempts) {
            Log("save transfer: %d in-place reloads did not load the host's progress; stopped retrying", kAdoptedReloadAttempts);
            ui::Notify("Theys Gone", "Couldn't load the host's save here; return to the main menu and Continue");
        }
        return;
    }
    ++g_adoptedReloads;
    ui::Notify("Theys Gone", "Loading the host's save");
    if (!ReloadNewestSave()) Log("save transfer: cannot reload in place; quit to the main menu and Continue");
}

// Reloading the host's mission-start save in place sets the mission as active but never starts its script,
// and the mission's start fade then stays black. The mission does not run here, so show the world again.
bool LiftStuckMissionFade() {
    auto mission = FindLive("BendGameMission");
    UObject *script = nullptr, *data = nullptr;
    if (!mission || (GetProp(mission, "ActiveMissionScript", script) && IsLive(script))) return false;
    if (!GetProp(mission, "ActiveMissionData", data) || !IsLive(data)) return false;
    Call black(mission, "GetIsBlackScreenActive");
    if (!black.invoke() || !black.get<bool>("ReturnValue")) return false;
    Call fade(mission, "CallFadeOutOfBlack");
    fade.setBool("UnhideHudAtEnd", true);
    bool lifted = fade.invoke() && fade.get<bool>("ReturnValue");
    Log("save transfer: host's mission did not start here; lifting its black screen (%s)", lifted ? "ok" : "failed");
    return lifted;
}

// The mission's start fade can turn black after the post-load check, so it is watched: black for 5 s with a
// mission marked active but no mission script running.
void WatchStuckMissionFade(double now) {
    static double blackSince = -1;
    auto mission = FindLive("BendGameMission");
    UObject *script = nullptr, *data = nullptr;
    Call black(mission, "GetIsBlackScreenActive");
    uint8_t id = 0;
    // Only the follower: the mission marked active here is the one the partner runs.
    bool stuck = mission && g_peerMission.id && GetProp(mission, "ActiveMissionData", data) && IsLive(data) &&
                 GetProp(data, "MissionID", id) && id == g_peerMission.id &&
                 !(GetProp(mission, "ActiveMissionScript", script) && IsLive(script)) && black.invoke() &&
                 black.get<bool>("ReturnValue");
    if (!stuck) {
        blackSince = -1;
        return;
    }
    if (blackSince < 0) blackSince = now;
    if (now - blackSince >= 5 && LiftStuckMissionFade()) blackSince = -1;
}

// Set from the moment a story mission starts, including its mission-start save; the mission's script may
// start later.
bool InStoryMission() {
    UObject* data = nullptr;
    auto mission = FindLive("BendGameMission");
    return mission && GetProp(mission, "ActiveMissionData", data) && IsLive(data);
}

bool BlackScreenActive() {
    Call black(FindLive("BendGameMission"), "GetIsBlackScreenActive");
    return black.invoke() && black.get<bool>("ReturnValue");
}

bool CinematicActive() {
    auto manager = FindWorldManager();
    if (!manager) return false;
    Call cinematic(manager, "GetIsCinematicActive");
    return cinematic.invoke() && cinematic.get<bool>("ReturnValue");
}

// A guest on the host's save follows the host's story missions. A mission trigger it walks or rides into
// would start that mission here alone (BP_MissionTrigger_C overlap, fade to black,
// BP_MissionManager_C.BeginMission) and fork its story from the host's. True swallows the event.
double g_missionStartBlockedAt = -1;
bool g_missionStartNoticePending = false, g_missionStartFadePending = false;

bool BlockGuestMissionStart(UObject* obj, UObject* fn, void* parms) {
    enum Kind : uint8_t { kOther, kTriggerEnter, kBegin };
    static std::unordered_map<int32_t, Kind> kinds;
    auto found = kinds.find(fn->name.index);
    if (found == kinds.end()) {
        std::string name = Name(fn);
        Kind kind = name == "BeginMission" ? kBegin :
                    name.find("BeginOverlap") != std::string::npos ? kTriggerEnter : kOther;
        found = kinds.emplace(fn->name.index, kind).first;
    }
    if (found->second == kOther || !SaveGuardAdopted() || !IsLive(obj) || !IsLive(obj->cls)) return false;
    static std::unordered_map<int32_t, Kind> missionClasses;
    auto cls = missionClasses.find(obj->cls->name.index);
    if (cls == missionClasses.end()) {
        std::string name = Name(obj->cls);
        Kind kind = name.starts_with("BP_MissionManager") ? kBegin :
                    name.starts_with("BP_MissionTrigger") ? kTriggerEnter : kOther;
        cls = missionClasses.emplace(obj->cls->name.index, kind).first;
    }
    if (cls->second != found->second) return false;
    std::string what = "a mission trigger";
    if (found->second == kBegin) {
        if (g_saveLoading || !IsLive(g_pawn)) return false;
        uint8_t id = 0;
        ReadEventParam(fn, parms, "MissionID", id);
        what = "mission " + std::to_string(id);
        g_missionStartFadePending = true;
    }
    double now = Now();
    if (now - g_missionStartBlockedAt > 10) {
        Log("mission: not starting %s here; the host starts story missions", what.c_str());
        g_missionStartNoticePending = true;
    }
    g_missionStartBlockedAt = now;
    return true;
}

// Shows the notice for a blocked mission start, and lifts the start fade a blocked BeginMission left black.
void UpdateBlockedMissionStart(double now) {
    if (g_missionStartBlockedAt < 0 || now - g_missionStartBlockedAt < 1) return;
    if (g_missionStartFadePending) {
        g_missionStartFadePending = false;
        UObject *mission = FindLive("BendGameMission"), *script = nullptr;
        Call black(mission, "GetIsBlackScreenActive");
        if (mission && !(GetProp(mission, "ActiveMissionScript", script) && IsLive(script)) && black.invoke() &&
            black.get<bool>("ReturnValue")) {
            Call fade(mission, "CallFadeOutOfBlack");
            fade.setBool("UnhideHudAtEnd", true);
            Log("mission: lifting the start fade of a mission that did not start here (%s)",
                fade.invoke() ? "ok" : "failed");
        }
    }
    if (g_missionStartNoticePending && ui::Notify("Theys Gone", "The host starts story missions"))
        g_missionStartNoticePending = false;
    if (!g_missionStartNoticePending || now - g_missionStartBlockedAt > 30) {
        g_missionStartNoticePending = false;
        g_missionStartBlockedAt = -1;
    }
}

// Story progress: every job the manager knows plus each active job's current objective states, active or
// unlocked story missions, and the episode. Persisted changes participate in host-save resync.
StorySignature ReadStory() {
    struct Array { UObject** data; int32_t count, capacity; };
    double start = Now(), jobsAt = 0, objectivesAt = 0;
    auto jobs = FindLive("BendJobManager");
    auto mission = FindLive("BendGameMission");
    double foundAt = Now();
    if (!IsLive(jobs) || !IsLive(mission)) return {};
    Array refs{};
    if (!GetProp(jobs, "JobRefsInOrder", refs) || refs.count <= 0 || refs.count > 4096 || !refs.data) return {};
    StoryHasher hasher;
    for (int32_t i = 0; i < refs.count; ++i) {
        UObject* job = refs.data[i];
        if (!IsLive(job)) continue;
        Call done(jobs, "GetIsJobComplete"), active(jobs, "GetIsJobActive");
        done.set("JobID", job);
        active.set("JobID", job);
        uint8_t state = 0;
        int32_t objective = -1;
        GetProp(job, "JobCurrentState", state);
        GetProp(job, "CurrentJobObjectiveIndex", objective);
        bool isActive = active.invoke() && active.get<bool>("ReturnValue");
        hasher.Add(Name(job), done.invoke() && done.get<bool>("ReturnValue"),
                   static_cast<uint8_t>(state | (isActive ? 0x80 : 0)), objective);
    }
    jobsAt = Now();
    std::vector<research::ObjectiveProgress> objectives;
    static bool objectiveSnapshotFailed = false;
    if (!research::ReadActiveObjectiveProgress(objectives)) {
        if (!objectiveSnapshotFailed) Log("story: active objective snapshot unavailable; story sync paused");
        objectiveSnapshotFailed = true;
        return {};
    }
    objectiveSnapshotFailed = false;
    objectivesAt = Now();
    for (const auto& objective : objectives)
        hasher.AddObjectiveState(objective.jobName, objective.identifier, objective.index, objective.state);
    Call episode(mission, "GetCurrentEpisode"), datas(mission, "GetAllActiveOrUnlockedMissionDatas");
    if (!episode.invoke()) return {};
    if (datas.invoke()) {
        auto list = datas.get<Array>("ReturnValue");
        std::vector<std::pair<std::string, bool>> missions;
        for (int32_t i = 0; i < list.count && list.count < 4096 && list.data; ++i) {
            UObject* data = list.data[i];
            if (!IsLive(data)) continue;
            Call completed(mission, "GetIsMissionCompleted");
            completed.set("MissionData", data);
            missions.emplace_back(Name(data), completed.invoke() && completed.get<bool>("ReturnValue"));
        }
        std::sort(missions.begin(), missions.end());
        for (const auto& [name, done] : missions) hasher.Add(name, done);
    }
    double end = Now();
    static double lastSlowLog = -1e9;
    if (g_cfg.debugTools && (end - start) * 1000 >= 20 && end - lastSlowLog >= 30) {
        lastSlowLog = end;
        Log("perf: story read %.1fms: managers %.1fms, %d jobs %.1fms, %d objectives %.1fms, missions %.1fms",
            (end - start) * 1000, (foundAt - start) * 1000, refs.count, (jobsAt - foundAt) * 1000,
            static_cast<int>(objectives.size()), (objectivesAt - jobsAt) * 1000, (end - objectivesAt) * 1000);
    }
    return hasher.Finish(episode.get<uint8_t>("ReturnValue"));
}

// Research: what the job manager exposes about story progress.
// What the game itself believes about its save slots; a title menu without CONTINUE means every slot reads as absent.
void ProbeSaves() {
    struct FStringRaw { const wchar_t* data; int32_t num, max; };
    auto statics = FindDefaultObject("BendGameplayStatics");
    if (!IsLive(statics)) {
        Log("save probe: BendGameplayStatics unavailable");
        return;
    }
    Call profile(statics, "GetPlayerProfile");
    UObject* current = profile.invoke() ? profile.get<UObject*>("ReturnValue") : nullptr;
    Log("save probe: guard %d adopted %d; player profile %s", SaveGuardActive(), SaveGuardAdopted(),
        IsLive(current) ? FullName(current).c_str() : "(none)");
    SaveGuardTrace(80);
    for (uint8_t slot = 0; slot < 7; ++slot) {
        Call exists(statics, "SaveSlotExists");
        exists.set<uint8_t>("SlotNumber", slot);
        Call corrupt(statics, "IsSaveGameCorrupted");
        corrupt.set<uint8_t>("SlotNumber", slot).setBool("ShouldDisplayCorruptDialog", false);
        Call name(statics, "GetBendSaveGameFilename");
        name.set<uint8_t>("SaveGameType", slot);
        std::string file = "?";
        if (name.invoke()) {
            auto raw = name.get<FStringRaw>("ReturnValue");
            if (raw.data && raw.num > 0) file = Narrow(std::wstring(raw.data, raw.num - 1));
        }
        Log("save probe: slot %u %s exists=%d corrupt=%d", slot, file.c_str(),
            exists.invoke() ? exists.get<bool>("ReturnValue") : -1,
            corrupt.invoke() ? corrupt.get<bool>("ReturnValue") : -1);
    }
    SaveGuardTrace(0);
}

void ProbeStory() {
    struct Array { UObject** data; int32_t count, capacity; };
    auto jobs = FindLive("BendJobManager");
    Log("story probe: job manager %s", jobs ? FullName(jobs).c_str() : "(none)");
    if (!jobs) return;
    auto describe = [&](const char* label, const Array& list) {
        int live = 0, complete = 0, active = 0;
        std::string sample;
        for (int32_t i = 0; i < list.count && list.count < 4096; ++i) {
            UObject* job = list.data[i];
            if (!IsLive(job)) continue;
            ++live;
            Call done(jobs, "GetIsJobComplete"), on(jobs, "GetIsJobActive");
            done.set("JobID", job);
            on.set("JobID", job);
            bool isDone = done.invoke() && done.get<bool>("ReturnValue");
            bool isOn = on.invoke() && on.get<bool>("ReturnValue");
            complete += isDone;
            active += isOn;
            if (live <= 12) sample += " " + Name(job) + (isDone ? "+" : "") + (isOn ? "*" : "");
        }
        Log("story probe: %s count=%d live=%d complete=%d active=%d:%s", label, list.count, live, complete, active,
            sample.c_str());
    };
    for (const char* name : {"JobRefsInOrder", "ActiveJobRefsInOrder", "PausedJobRefsInOrder", "WaitingOnTimeJobRefs"}) {
        Array list{};
        if (GetProp(jobs, name, list)) describe(name, list);
    }
    Call datas(jobs, "GetAllActiveJobDatas");
    if (datas.invoke()) describe("GetAllActiveJobDatas", datas.get<Array>("ReturnValue"));
    UObject* tracked = nullptr;
    GetProp(jobs, "CurrentTrackedJob", tracked);
    Log("story probe: tracked job %s", IsLive(tracked) ? FullName(tracked).c_str() : "(none)");
    if (auto mission = FindLive("BendGameMission")) {
        Call current(mission, "GetCurrentTrackedMissionOrJob"), story(mission, "GetStoryLineData");
        if (current.invoke()) {
            auto object = current.get<UObject*>("ReturnValue");
            Log("story probe: tracked mission or job %s", IsLive(object) ? FullName(object).c_str() : "(none)");
        }
        if (story.invoke()) {
            auto object = story.get<UObject*>("ReturnValue");
            Log("story probe: storyline data %s", IsLive(object) ? FullName(object).c_str() : "(none)");
        }
    }
    Array all{};
    if (GetProp(jobs, "JobRefsInOrder", all)) {
        std::string line;
        for (int32_t i = 0; i < all.count && all.count < 4096 && all.data; ++i) {
            UObject* job = all.data[i];
            if (!IsLive(job)) continue;
            uint8_t state = 0;
            int32_t objective = -1;
            GetProp(job, "JobCurrentState", state);
            GetProp(job, "CurrentJobObjectiveIndex", objective);
            if (state == 0 && objective == -1) continue;
            line += " " + Name(job) + ":" + std::to_string(state) + "/" + std::to_string(objective);
            if (line.size() > 400) {
                Log("story probe: job states%s", line.c_str());
                line.clear();
            }
        }
        if (!line.empty()) Log("story probe: job states%s", line.c_str());
    }
    std::vector<research::ObjectiveProgress> objectives;
    if (research::ReadActiveObjectiveProgress(objectives))
        for (const auto& objective : objectives)
            Log("story probe: objective %s/%s index=%u state=%u", objective.jobName.c_str(),
                objective.identifier.c_str(), objective.index, objective.state);
    auto signature = ReadStory();
    Log("story probe: mission signature %08x (%u of %u, episode %u)", signature.hash, signature.completed,
        signature.unlocked, signature.episode);
}

// Test aid, guest only (its saves are sandboxed): unlock one locked job so this world's progress no
// longer matches the host's and the story resync has to restore it.
bool DivergeStory() {
    struct Array { UObject** data; int32_t count, capacity; };
    auto jobs = FindLive("BendJobManager");
    Array refs{};
    if (!SaveGuardActive() || !IsGuest() || !IsLive(jobs) || !GetProp(jobs, "JobRefsInOrder", refs) || !refs.data) return false;
    for (int32_t i = refs.count - 1; i >= 0 && refs.count < 4096; --i) {
        UObject* job = refs.data[i];
        if (!IsLive(job)) continue;
        Call active(jobs, "GetIsJobActive");
        active.set("JobID", job);
        if (!active.invoke() || active.get<bool>("ReturnValue")) continue;
        Call unlock(jobs, "UnlockJobAtID");
        unlock.set("JobID", job);
        bool ok = unlock.invoke() && unlock.get<bool>("ReturnValue");
        Log("story diverge: UnlockJobAtID %s -> %d", Name(job).c_str(), ok);
        auto signature = ReadStory();
        Log("story diverge: our signature is now %08x", signature.hash);
        if (ok) return true;
    }
    return false;
}

struct StoryState {
    StorySignature mine;
    double sampledAt = -1e9, sentAt = -1e9, objectiveSentAt = -1e9, mismatchSince = -1;
    uint32_t savedSignature = 0, saveSerial = 0, sequence = 0, lastResynced = 0, pendingResync = 0, loggedHost = 0;
    uint32_t publishedSignature = 0;
    bool savePending = false, loadPending = false, haveHost = false;
    StoryPacket host{};
} g_story;

std::string JsonText(const std::string& text) {
    std::string out = "\"";
    for (unsigned char c : text) {
        if (c == '"' || c == '\\') out += '\\', out += static_cast<char>(c);
        else if (c < 0x20 || c >= 0x7f) { char hex[8]; snprintf(hex, sizeof hex, "\\u%04x", c); out += hex; }
        else out += static_cast<char>(c);
    }
    return out + "\"";
}

// A machine-readable state summary for lab scenarios (debug command `snapshot`).
void SampleStory(double now);

bool WriteSnapshot() {
    double now = Now();
    // A player alone samples nothing for the session, so the snapshot keeps its own reading fresh.
    if (IsLive(g_pawn) && !g_saveLoading) SampleStory(now);
    float health = 0;
    if (IsLive(g_pawn)) GetProp(g_pawn, "Health", health);
    FVector local{};
    if (IsLive(g_pawn)) {
        Call where(g_pawn, "K2_GetActorLocation");
        if (where.invoke()) {
            auto at = where.get<FVector>("ReturnValue");
            auto origin = WorldOrigin(g_pawn);
            local = {at.x + origin.x, at.y + origin.y, at.z + origin.z};
        }
    }
    int flashlight = -1;
    std::string flashlightObject;
    float actorYaw = 0, meshYaw = 0;
    if (IsLive(g_pawn)) {
        Call using_(g_pawn, "IsUsingFlashlight");
        if (using_.invoke()) flashlight = using_.get<bool>("ReturnValue");
        Call light(g_pawn, "GetPlayerFlashlight");
        if (light.invoke()) {
            auto object = light.get<UObject*>("ReturnValue");
            if (IsLive(object)) flashlightObject = FullName(object);
        }
        Call actorRotation(g_pawn, "K2_GetActorRotation"), meshRotation(Prop(g_pawn, "Mesh"), "K2_GetComponentRotation");
        if (actorRotation.invoke()) actorYaw = actorRotation.get<FRotator>("ReturnValue").yaw;
        if (meshRotation.invoke()) meshYaw = meshRotation.get<FRotator>("ReturnValue").yaw;
    }
    int avatarLight = IsLive(g_avatar.light) ? g_avatar.lightOn : -1;
    float bikeDistance = -1;
    if (UObject* bike = IsLive(g_pawn) ? PlayerVehicle(g_pawn) : nullptr) {
        Call bikeAt(bike, "K2_GetActorLocation"), me(g_pawn, "K2_GetActorLocation");
        if (bikeAt.invoke() && me.invoke()) {
            auto b = bikeAt.get<FVector>("ReturnValue"), m = me.get<FVector>("ReturnValue");
            bikeDistance = std::hypot(b.x - m.x, b.y - m.y) / 100;
        }
    }
    WorldSnapshot world{};
    bool worldValid = IsLive(g_worldManager) && ReadWorldSnapshot(g_worldManager, world);
    bool connected = now - g_lastRecv < kPeerTimeout;
    float dx = g_peer.pos[0] - local.x, dy = g_peer.pos[1] - local.y, dz = g_peer.pos[2] - local.z;
    const char* kind = g_kind == session::Kind::Steam ? "steam" : g_kind == session::Kind::LanHost ? "lan-host"
                     : g_kind == session::Kind::LanJoin ? "lan-join" : "none";
    char buffer[4096];
    int n = snprintf(buffer, sizeof buffer,
        "{\"time\":%.3f,\"kind\":\"%s\",\"host\":%s,\"guest\":%s,\"connected\":%s,\"partner\":%s,"
        "\"pawn\":%s,\"health\":%.3f,\"pos\":[%.1f,%.1f,%.1f],"
        "\"peer\":{\"pos\":[%.1f,%.1f,%.1f],\"health\":%.3f,\"flags\":%u,\"extra\":%u,\"mission\":%u,\"distance\":%.1f,\"lastRecv\":%.3f},"
        "\"mission\":{\"code\":%s,\"id\":%u,\"flags\":%u},\"cinematic\":%s,\"black\":%s,"
        "\"story\":{\"valid\":%s,\"hash\":%u,\"completed\":%u,\"unlocked\":%u,\"episode\":%u,\"haveHost\":%s,\"hostLive\":%u,\"hostSaved\":%u,\"pendingResync\":%u},"
        "\"save\":{\"guard\":%s,\"adopted\":%s,\"pinned\":%s,\"loading\":%s,\"verifying\":%s},"
        "\"enemies\":{\"sources\":%zu,\"replicas\":%zu},\"vehicles\":%zu,"
        "\"avatar\":{\"live\":%s,\"hidden\":%s,\"light\":%d},\"separated\":%s,\"moving\":%s,\"settingsError\":%s,"
        "\"titleMenu\":%s,\"titleWarningActive\":%s,\"titleWarningWidget\":%s,"
        "\"flashlight\":{\"on\":%d,\"object\":%s},\"yaw\":{\"actor\":%.1f,\"mesh\":%.1f},"
        "\"regroup\":{\"pending\":%s,\"travelling\":%s,\"follows\":%d,\"bike\":%.1f},"
        "\"world\":{\"valid\":%s,\"time\":%.3f,\"weather\":%u},"
        "\"steam\":{\"available\":%s,\"self\":\"%llu\",\"lobby\":\"%llu\",\"partner\":\"%llu\",\"members\":%zu,"
        "\"owner\":%s,\"joining\":%s,\"busy\":%s,\"visibility\":\"%s\"}}\n",
        now, kind, IsHost() ? "true" : "false", IsGuest() ? "true" : "false", connected ? "true" : "false",
        JsonText(connected ? g_remoteName : std::string()).c_str(), IsLive(g_pawn) ? "true" : "false", health,
        local.x, local.y, local.z, g_peer.pos[0], g_peer.pos[1], g_peer.pos[2], g_peer.health, g_peer.flags,
        g_peer.extra, g_peer.storyMission, connected ? std::sqrt(dx * dx + dy * dy + dz * dz) : -1.0f,
        connected ? now - g_lastRecv : -1.0, JsonText(g_mission.code).c_str(), g_mission.id, g_mission.flags,
        CinematicActive() ? "true" : "false", BlackScreenActive() ? "true" : "false", g_story.mine.valid ? "true" : "false", g_story.mine.hash,
        g_story.mine.completed, g_story.mine.unlocked, g_story.mine.episode, g_story.haveHost ? "true" : "false",
        g_story.host.liveSignature, g_story.host.savedSignature, g_story.pendingResync, SaveGuardActive() ? "true" : "false",
        SaveGuardAdopted() ? "true" : "false", SaveGuardPinned() ? "true" : "false", g_saveLoading ? "true" : "false",
        g_loadVerificationPending ? "true" : "false", g_enemySources.size(), g_enemyReplicas.size(),
        g_vehicleSources.size(), IsLive(g_avatar.actor) ? "true" : "false", g_avatar.hidden ? "true" : "false",
        avatarLight, g_separated ? "true" : "false", g_move.active ? "true" : "false", JsonText(g_settingsError).c_str(),
        ui::TitleMenuShown() ? "true" : "false",
        (g_sandboxJoinWarning || g_saveTransferJoinWarning) ? "true" : "false",
        ui::TitleWarningWidgetVisible() ? "true" : "false",
        flashlight,
        JsonText(flashlightObject).c_str(), actorYaw, meshYaw, g_regroup.Pending() ? "true" : "false",
        g_regroupState.travelling ? "true" : "false", g_regroupState.follows, bikeDistance, worldValid ? "true" : "false", world.timeOfDay,
        static_cast<unsigned>(world.weather), g_steam.Available() ? "true" : "false",
        static_cast<unsigned long long>(g_steam.Self()), static_cast<unsigned long long>(g_steam.Lobby()),
        static_cast<unsigned long long>(g_steam.Partner()), g_steam.MemberCount(), g_steam.IsOwner() ? "true" : "false",
        g_steam.Joining() ? "true" : "false", g_steam.Busy() ? "true" : "false", session::VisibilityKey(g_steam.Visibility()));
    if (n <= 0 || n >= static_cast<int>(sizeof buffer)) return false;
    auto path = g_basePath + L"-snapshot.json", temporary = path + L".tmp";
    FILE* file = _wfopen(temporary.c_str(), L"wb");
    if (!file) return false;
    bool written = fwrite(buffer, 1, n, file) == static_cast<size_t>(n);
    written = fclose(file) == 0 && written;
    return written && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}

struct ObjectiveProgressState {
    uint32_t session = 0, sequence = 0;
    bool havePacket = false, loggedFailure = false;
    std::deque<ObjectiveProgressPacket> pending;
} g_objectiveProgress;

void ReceiveStory(const char* data, int len) {
    StoryPacket packet;
    if (!DecodeStory(data, len, packet) || packet.session != g_peer.session || !g_peer.session) return;
    if (g_story.haveHost && !StoryPacketIsNewer(packet, g_story.host)) return;
    g_story.host = packet;
    g_story.haveHost = true;
}

void ReceiveObjectiveProgress(const char* data, int len) {
    ObjectiveProgressPacket packet;
    if (!IsGuest() || !Options().objectiveSync ||
        !DecodeObjectiveProgress(data, len, packet) || packet.session != g_peer.session || !g_peer.session) return;
    if (packet.session != g_objectiveProgress.session) {
        g_objectiveProgress = {};
        g_objectiveProgress.session = packet.session;
    } else if (g_objectiveProgress.havePacket &&
               !StorySequenceIsNewer(packet.sequence, g_objectiveProgress.sequence)) {
        return;
    }
    g_objectiveProgress.sequence = packet.sequence;
    g_objectiveProgress.havePacket = true;
    for (const auto& pending : g_objectiveProgress.pending)
        if (std::strcmp(pending.jobName, packet.jobName) == 0 &&
            std::strcmp(pending.objectiveId, packet.objectiveId) == 0) return;
    if (g_objectiveProgress.pending.size() >= 256) {
        g_objectiveProgress.pending.pop_front();
        if (!g_objectiveProgress.loggedFailure) {
            Log("objective sync: pending packet queue full; older updates dropped, host resend and save resync remain available");
            g_objectiveProgress.loggedFailure = true;
        }
    }
    g_objectiveProgress.pending.push_back(packet);
}

// The objective the host's HUD tracks, as text. The guest runs no copy of the host's mission, so it is told.
struct ObjectiveTextState {
    double sampledAt = -10, sentAt = -10, rereadAt = -10;
    UObject* job = nullptr;
    int32_t index = -2;
    uint8_t mission = 0;
    std::string title, text;
    uint32_t sequence = 0;
    // Guest side.
    uint32_t session = 0, received = 0, shown = 0;
    std::string hostTitle, hostText;
    double retryAt = -10, keepAt = 0;
} g_objectiveText;

// The job that carries the tracked objective: the tracked job itself, or the active job of the tracked mission.
UObject* TrackedObjectiveJob() {
    struct Array { UObject** data; int32_t count, capacity; };
    static UObject *jobClass = FindClass("JobClassInfo"), *missionClass = FindClass("BendMissionData");
    auto mission = FindLive("BendGameMission");
    auto jobs = FindLive("BendJobManager");
    if (!IsLive(mission) || !IsLive(jobs) || !jobClass) return nullptr;
    Call current(mission, "GetCurrentTrackedMissionOrJob");
    if (!current.invoke()) return nullptr;
    auto tracked = current.get<UObject*>("ReturnValue");
    if (!IsLive(tracked)) return nullptr;
    if (IsA(tracked, jobClass)) return tracked;
    if (!missionClass || !IsA(tracked, missionClass)) return nullptr;
    Array active{};
    if (!GetProp(jobs, "ActiveJobRefsInOrder", active) || active.count <= 0 || active.count > 256 || !active.data)
        return nullptr;
    for (int32_t i = 0; i < active.count; ++i) {
        auto job = active.data[i];
        Array missions{};
        if (!IsLive(job) || !GetProp(job, "MissionDataRefs", missions) || missions.count <= 0 || missions.count > 64 ||
            !missions.data) continue;
        for (int32_t m = 0; m < missions.count; ++m)
            if (missions.data[m] == tracked) return job;
    }
    return nullptr;
}

// The running mission's active objective (main objectives first): a BendObjective actor of the mission script.
UObject* ActiveMissionObjective() {
    struct Array { UObject** data; int32_t count, capacity; };
    auto mission = FindLive("BendGameMission");
    UObject* script = nullptr;
    if (!IsLive(mission) || !GetProp(mission, "ActiveMissionScript", script) || !IsLive(script)) return nullptr;
    Call all(script, "GetAllObjectives");
    if (!all.invoke()) return nullptr;
    auto list = all.get<Array>("ReturnValue");
    if (list.count <= 0 || list.count > 128 || !list.data) return nullptr;
    UObject* side = nullptr;
    for (int32_t i = 0; i < list.count; ++i) {
        auto objective = list.data[i];
        if (!IsLive(objective)) continue;
        Call state(objective, "GetCurrentObjectiveState");
        if (!state.invoke() || state.get<uint8_t>("ReturnValue") != 1) continue;
        bool main = false;
        if (GetBoolProp(objective, "IsMainObjective", main) && main) return objective;
        if (!side) side = objective;
    }
    return side;
}

void SendObjectiveText(double now) {
    if (now - g_objectiveText.sampledAt >= 2.0) {
        g_objectiveText.sampledAt = now;
        auto objective = ActiveMissionObjective();
        auto job = objective ? objective : TrackedObjectiveJob();
        int32_t index = -1;
        if (job && !objective) GetProp(job, "CurrentJobObjectiveIndex", index);
        // Text conversion leaks an engine string, so it runs on a change and at a slow repeat only.
        if (job != g_objectiveText.job || index != g_objectiveText.index || g_mission.id != g_objectiveText.mission ||
            now - g_objectiveText.rereadAt >= 30.0) {
            g_objectiveText.job = job;
            g_objectiveText.index = index;
            g_objectiveText.mission = g_mission.id;
            g_objectiveText.rereadAt = now;
            std::string text = objective ? ui::CallText(objective, "GetObjectiveNameText")
                             : job ? ui::CallText(job, "GetActiveJobObjectiveText") : std::string();
            std::string title = !text.empty() && g_mission.id
                ? ui::CallText(FindLive("BendGameMission"), "GetCurrentActiveMissionNameText") : std::string();
            if (text != g_objectiveText.text || title != g_objectiveText.title) {
                g_objectiveText.text = text;
                g_objectiveText.title = title;
                if (++g_objectiveText.sequence == 0) ++g_objectiveText.sequence;
                g_objectiveText.sentAt = -10;
                Log("objectives: tracked objective '%s': %s", title.c_str(), text.empty() ? "(none)" : text.c_str());
            }
        }
    }
    if (!g_objectiveText.sequence || now - g_objectiveText.sentAt < 5.0) return;
    g_objectiveText.sentAt = now;
    auto packet = EncodeObjectiveText(g_session, g_objectiveText.sequence, g_objectiveText.title, g_objectiveText.text);
    if (packet.magic == kObjectiveTextMagic) g_net->SendRaw(&packet, sizeof packet);
}

void ReceiveObjectiveText(const char* data, int len) {
    ObjectiveTextPacket packet;
    if (!IsGuest() || !DecodeObjectiveText(data, len, packet) || packet.session != g_peer.session || !g_peer.session)
        return;
    if (packet.session != g_objectiveText.session) {
        g_objectiveText.session = packet.session;
        g_objectiveText.shown = 0;
    } else if (packet.sequence == g_objectiveText.received) {
        return;
    }
    g_objectiveText.received = packet.sequence;
    g_objectiveText.hostTitle = packet.title;
    g_objectiveText.hostText = packet.text;
    g_objectiveText.retryAt = -10;
}

// Guest: shows the host's tracked objective once per change, through the game's own objective callout.
// Two PCs, 2026-12-15: the host's objective changed 1.6 s into its cutscene and replaced the guest's cutscene
// notice. A changed objective now waits for the cutscene to end. The host repeats the cutscene state every
// 2 s, so a lost end packet or a host that left cannot hold the objective back for long.
double g_hostCutsceneUntil = -1;

void ShowHostObjective(double now) {
    // The hold also runs while a changed objective waits for the host's cutscene to end (two PCs, 2026-12-15:
    // without it the cutscene notice faded after about 16 s).
    bool waiting = now < g_hostCutsceneUntil;
    if ((g_objectiveText.shown == g_objectiveText.received || waiting) && now >= g_objectiveText.keepAt) {
        g_objectiveText.keepAt = now + 3.0;
        static std::string last;
        std::string state;
        if (ui::KeepObjective(&state) && state != last) {
            Log("objectives: holding the host's text in the tracker (%s)", state.c_str());
            last = state;
        }
    }
    if (g_objectiveText.shown == g_objectiveText.received || now < g_objectiveText.retryAt || !IsLive(g_pawn)) return;
    if (now < g_hostCutsceneUntil) return;
    if (g_objectiveText.hostText.empty()) {
        g_objectiveText.shown = g_objectiveText.received;
        Log("objectives: the host tracks no objective; tracker hidden=%d", ui::HideObjective());
        return;
    }
    std::string title = g_objectiveText.hostTitle.empty() ? "Host objective" : g_objectiveText.hostTitle;
    const char* how = ui::ShowObjective(g_pawn, title, g_objectiveText.hostText);
    if (!how && ui::Notify(title, g_objectiveText.hostText)) how = "notice";
    if (!how) {
        g_objectiveText.retryAt = now + 2.0; // no HUD yet (loading)
        return;
    }
    g_objectiveText.shown = g_objectiveText.received;
    g_objectiveText.keepAt = now + 3.0;
    Log("objectives: showing the host's objective '%s': %s (%s)", title.c_str(), g_objectiveText.hostText.c_str(), how);
}

// The host's mission cutscene. The guest runs no copy of the mission, so it is told which cinematic plays.
struct CutsceneState {
    double sampledAt = -10, sentAt = -10;
    bool active = false;
    std::string name;
    uint32_t sequence = 0;
    // Guest side.
    uint32_t session = 0, received = 0, handled = 0;
    bool hostActive = false, playing = false;
    uint8_t hostMission = 0;
    std::string hostName;
    double reportAt = -1, checkAt = -1;
    FName level{}; // research: the cinematic's streaming level forced in on the guest
} g_cutscene;

std::string CurrentCinematicName() {
    Call level(FindLive("BendGameMission"), "GetCurrentCinematicLevel");
    if (!level.invoke()) return {};
    auto name = level.get<FName>("ReturnValue");
    return name.index > 0 ? NameString(name.index) : std::string();
}

void SendCutscene(double now) {
    if (now - g_cutscene.sampledAt >= 0.5) {
        g_cutscene.sampledAt = now;
        bool active = CinematicActive();
        std::string name = active ? CurrentCinematicName() : std::string();
        if (active && !StoryNameIsValid(name)) active = false; // not a mission cinematic the partner can look up
        if (active != g_cutscene.active || name != g_cutscene.name) {
            g_cutscene.active = active;
            g_cutscene.name = name;
            if (++g_cutscene.sequence == 0) ++g_cutscene.sequence;
            g_cutscene.sentAt = -10;
            Log("cutscene: host cutscene %s%s%s", active ? "'" : "ended", name.c_str(), active ? "' started" : "");
        }
    }
    if (!g_cutscene.sequence || now - g_cutscene.sentAt < 2.0) return;
    g_cutscene.sentAt = now;
    // The mission's own data, not g_mission: a mission's opening cutscene starts before its script is live.
    uint8_t missionId = g_mission.id;
    UObject* data = nullptr;
    if (auto mission = FindLive("BendGameMission"); mission && GetProp(mission, "ActiveMissionData", data) && IsLive(data))
        GetProp(data, "MissionID", missionId);
    if (g_cutscene.active && !missionId) return; // wait for the mission data before the first send
    auto packet = EncodeCutscene(g_session, g_cutscene.sequence, g_cutscene.active, missionId, g_cutscene.name);
    if (packet.magic == kCutsceneMagic) g_net->SendRaw(&packet, sizeof packet);
}

void ReceiveCutscene(const char* data, int len) {
    CutscenePacket packet;
    if (!IsGuest() || !DecodeCutscene(data, len, packet) || packet.session != g_peer.session || !g_peer.session) return;
    g_hostCutsceneUntil = packet.active ? Now() + 6.0 : -1;
    if (packet.session != g_cutscene.session) {
        g_cutscene.session = packet.session;
        g_cutscene.handled = 0;
    } else if (packet.sequence == g_cutscene.received) {
        return;
    }
    g_cutscene.received = packet.sequence;
    g_cutscene.hostActive = packet.active != 0;
    g_cutscene.hostMission = packet.mission;
    g_cutscene.hostName = packet.name;
}

// Guest: tells the player the host watches a cutscene; with [Research] GuestCutscenes=1 it also asks the
// game to play that cinematic here, with the host's mission data as the lookup.
void FollowHostCutscene(double now) {
    if (g_cutscene.reportAt >= 0 && now >= g_cutscene.reportAt) {
        // Research: the play request alone did nothing (lab, 2026-12-14). Eight seconds on, look for the
        // cinematic's Matinee actors (one object scan) and hand the first one to the mission's own starter.
        g_cutscene.reportAt = -1;
        static UObject* matineeClass = FindClass("MatineeActor");
        auto mission = FindLive("BendGameMission");
        UObject *found = nullptr, *current = nullptr;
        int count = 0;
        for (int32_t i = 0, n = ObjectCount(); matineeClass && i < n; ++i) {
            auto object = ObjectAt(i);
            if (!object || !IsLive(object) || !IsA(object, matineeClass)) continue;
            std::string path = FullName(object);
            if (path.find("Default__") != std::string::npos) continue;
            ++count;
            if (count <= 6) Log("cutscene: matinee %s", path.c_str());
            if (!found && path.find(g_cutscene.hostName) != std::string::npos) found = object;
        }
        if (mission) GetProp(mission, "CurrentMatinee", current);
        Log("cutscene: 8 s after the play request: cinematic active=%d level '%s' black=%d, %d matinee actors, "
            "match=%d, current matinee=%d", CinematicActive(), CurrentCinematicName().c_str(), BlackScreenActive(),
            count, found != nullptr, IsLive(current));
        if (found && mission && !CinematicActive() && g_cutscene.hostActive) {
            Call start(mission, "RequestCinematicToStart");
            bool ok = start.set("TheMatinee", found).set("SafeTeleportPoint", static_cast<UObject*>(nullptr)).invoke();
            Log("cutscene: RequestCinematicToStart(%s) call=%d returned=%d", Name(found).c_str(), ok,
                ok && start.get<bool>("ReturnValue"));
            g_cutscene.playing = ok;
            g_cutscene.checkAt = now + 4.0;
        }
    }
    if (g_cutscene.checkAt >= 0 && now >= g_cutscene.checkAt) {
        g_cutscene.checkAt = -1;
        Log("cutscene: 4 s after the start request: cinematic active=%d level '%s' black=%d", CinematicActive(),
            CurrentCinematicName().c_str(), BlackScreenActive());
    }
    if (g_cutscene.handled == g_cutscene.received || !IsLive(g_pawn)) return;
    g_cutscene.handled = g_cutscene.received;
    auto mission = FindLive("BendGameMission");
    if (!g_cutscene.hostActive) {
        Log("cutscene: the host's cutscene ended");
        if (g_cutscene.playing && CinematicActive()) {
            Call skip(mission, "SkipCurrentCinematic");
            Log("cutscene: skipping the local copy (%s)", skip.invoke() ? "ok" : "failed");
        }
        if (g_cutscene.level.index) {
            Log("cutscene: released level %s (%d)", NameString(g_cutscene.level.index).c_str(),
                StreamingAction("ClearActionOnStreamingLevels", g_cutscene.level, false));
            g_cutscene.level = {};
        }
        g_cutscene.playing = false;
        g_objectiveText.shown = 0; // put the host's objective back in the tracker
        if (g_objectiveText.hostText.empty()) ui::HideObjective();
        return;
    }
    Log("cutscene: the host watches '%s' (mission %u)", g_cutscene.hostName.c_str(), g_cutscene.hostMission);
    // The tracker stays up for the whole cutscene; a notice would be gone after a few seconds.
    const char* how = ui::ShowObjective(g_pawn, g_objectiveText.hostTitle.empty() ? "Theys Gone" : g_objectiveText.hostTitle,
                                        "The host is watching a cutscene");
    if (!how && ui::Notify("Theys Gone", "The host is watching a cutscene")) how = "notice";
    Log("cutscene: told the player (%s)", how ? how : "no HUD");
    if (!g_cfg.guestCutscenes || !IsLive(mission)) return;
    UObject* data = nullptr;
    if (g_cutscene.hostMission) {
        Call lookup(mission, "GetMissionDataFromIDNew");
        if (lookup.set<uint8_t>("MissionID", g_cutscene.hostMission).invoke()) data = lookup.get<UObject*>("ReturnValue");
    }
    FName id{FindNameIndex(g_cutscene.hostName.c_str()), 0};
    if (id.index <= 0 || !IsLive(data)) {
        Log("cutscene: cannot play it here (name known=%d, mission data=%d)", id.index > 0, IsLive(data));
        return;
    }
    // The play request alone streamed nothing in (lab, 2026-12-14), so the cinematic's level is forced in the
    // way the partner's mission weather level is.
    if (auto level = FindStreamingLevel(g_cutscene.hostName)) {
        FName package{};
        GetProp(level, "PackageNameToLoad", package);
        if (!package.index) GetProp(level, "PackageName", package);
        bool ok = StreamingAction("PerformActionOnStreamingLevels", package, true);
        if (ok) g_cutscene.level = package;
        Log("cutscene: forcing level %s in (%d)", NameString(package.index).c_str(), ok);
    } else {
        Log("cutscene: no streaming level named '%s' here", g_cutscene.hostName.c_str());
    }
    Call preload(mission, "PreLoadCinematicLevelByID");
    bool preloaded = preload.set("CinID", id).invoke();
    Call play(mission, "PlayMissionCinematicByID");
    bool played = play.set("CinematicID", id).set("OverrideMissionData", data).invoke();
    g_cutscene.playing = played;
    g_cutscene.reportAt = now + 8.0;
    Log("cutscene: asked the game to play '%s' with %s (preload %d, play %d)", g_cutscene.hostName.c_str(),
        Name(data).c_str(), preloaded, played);
}

void SampleStory(double now) {
    if (now - g_story.sampledAt < kStorySampleInterval) return;
    g_story.sampledAt = now;
    g_story.mine = ReadStory();
}

// The streaming level of a mission's weather (fog, rain, light), loaded on the game that does not run the
// mission so both players see the same sky. Only the weather level: the mission level holds its script.
UObject* g_peerWeatherLevel = nullptr;

UObject* FindStreamingLevel(const std::string& package) {
    static UObject* levelClass = FindClass("LevelStreaming");
    auto tail = package.substr(package.rfind('/') + 1);
    for (int32_t i = 0, n = ObjectCount(); levelClass && !tail.empty() && i < n; ++i) {
        auto level = ObjectAt(i);
        if (!IsLive(level) || IsDefaultOrArchetype(level) || !IsA(level, levelClass)) continue;
        FName name{};
        GetProp(level, "PackageNameToLoad", name);
        if (!name.index) GetProp(level, "PackageName", name);
        auto text = NameString(name.index);
        if (text == package || (text.size() >= tail.size() && text.compare(text.size() - tail.size(), tail.size(), tail) == 0 &&
                                (text.size() == tail.size() || text[text.size() - tail.size() - 1] == '/')))
            return level;
    }
    return nullptr;
}

// Setting bShouldBeLoaded alone did not load the level; GameplayStatics.PerformActionOnStreamingLevels (a
// Bend addition) forces it in, and ClearActionOnStreamingLevels hands it back to normal streaming.
FName g_peerWeather{};

bool StreamingAction(const char* function, FName level, bool perform) {
    struct NameArray { FName* data; int32_t num, max; } names{&level, 1, 1};
    Call action(C.statics, function);
    action.set("WorldContextObject", g_pawn).set("LevelNames", names);
    if (perform) action.setBool("bLoadAndSetInvisible", false).setBool("bBlockFromLoading", false);
    return IsLive(g_pawn) && action.invoke();
}

void StreamPeerWeather(UObject* missionData) {
    if (g_peerWeather.index) {
        bool cleared = StreamingAction("ClearActionOnStreamingLevels", g_peerWeather, false);
        Log("mission: released the partner's mission weather %s (%s)", NameString(g_peerWeather.index).c_str(),
            cleared ? "ok" : "failed");
    }
    g_peerWeather = {};
    g_peerWeatherLevel = nullptr;
    g_peerMissionSky = 0xff;
    FName weather{};
    if (!IsLive(missionData) || !g_mission.code.empty() || !GetProp(missionData, "WeatherMap", weather) || !weather.index) return;
    auto package = NameString(weather.index);
    g_peerWeatherLevel = FindStreamingLevel(package);
    if (!g_peerWeatherLevel) {
        Log("mission: partner's mission weather %s has no streaming level here", package.c_str());
        return;
    }
    FName level{};
    GetProp(g_peerWeatherLevel, "PackageNameToLoad", level);
    if (!level.index) GetProp(g_peerWeatherLevel, "PackageName", level);
    bool ok = StreamingAction("PerformActionOnStreamingLevels", level, true);
    uint8_t sky = 0xff;
    if (ok) {
        g_peerWeather = level;
        if (GetProp(missionData, "TempDefaultWeather", sky)) g_peerMissionSky = sky;
    }
    Log("mission: streaming the partner's mission weather %s (%s), sky preset %u", NameString(level.index).c_str(),
        ok ? "ok" : "failed", sky);
}

// The partner's story mission, from the MissionID in its state packets and this game's own mission data.
void UpdatePeerMission() {
    uint8_t id = Now() - g_lastRecv < kPeerTimeout ? g_peer.storyMission : 0;
    if (id == g_peerMission.id) return;
    g_peerMission = {};
    g_peerMission.id = id;
    UObject* data = nullptr;
    if (id) {
        Call lookup(FindLive("BendGameMission"), "GetMissionDataFromIDNew");
        if (lookup.set<uint8_t>("MissionID", id).invoke()) data = lookup.get<UObject*>("ReturnValue");
        if (IsLive(data)) g_peerMission.code = std::string(MissionCode(Name(data)));
        g_peerMission.flags = MissionFlags(g_peerMission.code);
    }
    Log("mission: partner runs '%s' (id %u, policy flags 0x%03x)", g_peerMission.code.c_str(), id, g_peerMission.flags);
    StreamPeerWeather(data);
}

SaveTransferContext TransferContext(double now) {
    SaveTransferContext context;
    context.net = g_net;
    context.now = now;
    context.session = g_session;
    context.connected = now - g_lastRecv < kPeerTimeout;
    context.peerSession = context.connected ? g_peer.session : 0;
    context.host = IsHost();
    context.inGameplay = g_pawn != nullptr;
    context.loading = g_saveLoading && Now() - g_loadStartedAt < 60;
    context.inMission = context.host && context.inGameplay && InStoryMission();
    context.savedSignature = g_story.savedSignature;
    return context;
}

// The story mission this game is running, from BendGameMission.ActiveMissionData.
void UpdateActiveMission(double now) {
    if (now - g_mission.sampledAt < kMissionSampleInterval) return;
    g_mission.sampledAt = now;
    std::string code;
    UObject *data = nullptr, *script = nullptr;
    // A guest that reloads the host's mission-start save gets ActiveMissionData but no running mission script.
    if (auto mission = FindLive("BendGameMission"); mission && GetProp(mission, "ActiveMissionData", data) && IsLive(data) &&
        GetProp(mission, "ActiveMissionScript", script) && IsLive(script)) {
        code = std::string(MissionCode(Name(data)));
        GetProp(data, "MissionID", g_mission.id);
    } else {
        g_mission.id = 0;
    }
    UpdatePeerMission();
    WatchStuckMissionFade(now);
    UpdateBlockedMissionStart(now);
    if (g_cfg.debugTools) {
        static std::string lastProgress;
        auto progress = code.empty() ? std::string() : research::ActiveMissionProgress();
        if (progress != lastProgress) {
            lastProgress = progress;
            if (!progress.empty()) Log("mission progress: '%s' %s", code.c_str(), progress.c_str());
        }
    }
    if (code == g_mission.code) return;
    g_mission.code = code;
    g_mission.flags = MissionFlags(code);
    Log("mission: active '%s' (policy flags 0x%03x)%s", code.c_str(), g_mission.flags,
        g_mission.flags & kMissionPillion ? "; passenger seat reserved for the story" : "");
}

// Host: publish the progress of its last save. Guest: once that differs from the progress it is
// playing, download the host's newer save and reload into it at the next quiet moment.
void UpdateStory(double now) {
    bool connected = now - g_lastRecv < kPeerTimeout;
    if (g_story.savePending && IsLive(g_pawn) && !g_saveLoading) {
        g_story.savePending = false;
        g_story.sampledAt = -1e9;
        SampleStory(now);
        if (g_story.mine.valid) {
            g_story.savedSignature = g_story.mine.hash;
            ++g_story.saveSerial;
            Log("story: saved progress %08x (%u of %u jobs and missions complete, episode %u)", g_story.mine.hash,
                g_story.mine.completed, g_story.mine.unlocked, g_story.mine.episode);
        }
        SaveTransferInvalidate(now);
    }
    // A save that was just loaded is the host's saved progress until its next save, so a guest can verify it.
    if (g_story.loadPending && IsLive(g_pawn) && !g_saveLoading && !SaveGuardActive()) {
        g_story.loadPending = false;
        g_story.sampledAt = -1e9;
        SampleStory(now);
        if (g_story.mine.valid && g_story.mine.hash != g_story.savedSignature) {
            g_story.savedSignature = g_story.mine.hash;
            Log("story: loaded saved progress %08x (%u of %u complete)", g_story.mine.hash, g_story.mine.completed,
                g_story.mine.unlocked);
            SaveTransferInvalidate(now);
        }
    }
    if (!connected || !g_net || !IsLive(g_pawn)) {
        g_story.mismatchSince = -1;
        return;
    }
    if (!IsGuest()) {
        if (!g_cfg.hostSave) return;
        SendObjectiveText(now);
        SendCutscene(now);
        if (g_cfg.missionObjectiveSync && now - g_story.objectiveSentAt >= kObjectiveProgressInterval) {
            g_story.objectiveSentAt = now;
            for (const auto& objective : research::CompletedObjectiveProgress()) {
                if (++g_objectiveProgress.sequence == 0) ++g_objectiveProgress.sequence;
                auto packet = EncodeObjectiveProgress(g_session, g_objectiveProgress.sequence,
                                                      objective.jobName, objective.identifier, 2);
                if (packet.magic == kObjectiveProgressMagic) g_net->SendRaw(&packet, sizeof packet);
            }
        }
        if (now - g_story.sentAt >= kStoryInterval) {
            SampleStory(now);
            if (!g_story.mine.valid) return;
            g_story.sentAt = now;
            if (++g_story.sequence == 0) ++g_story.sequence;
            uint32_t published = SaveTransferPublishedSignature(g_story.savedSignature, now, InStoryMission());
            if (published != g_story.publishedSignature) {
                if (published != g_story.savedSignature)
                    Log("story: in a story mission; announcing the open-world save's progress %08x (last save %08x)",
                        published, g_story.savedSignature);
                g_story.publishedSignature = published;
            }
            auto packet = EncodeStory(g_session, g_story.mine, published, g_story.saveSerial, g_story.sequence);
            g_net->SendRaw(&packet, sizeof packet);
        }
        return;
    }
    if (g_story.pendingResync && !SaveGuardPinned() && !SaveTransferInProgress()) {
        Log("story: host snapshot request for %08x ended without adoption; retrying",
            g_story.pendingResync);
        g_story.pendingResync = 0;
    }
    if (!SaveGuardAdopted() || SaveGuardPinned() || g_saveLoading || g_loadVerificationPending) return;
    SampleStory(now);
    ShowHostObjective(now);
    FollowHostCutscene(now);
    if (Options().objectiveSync) {
        size_t applied = 0;
        while (!g_objectiveProgress.pending.empty() && applied < kObjectiveProgressApplyPerTick) {
            auto packet = g_objectiveProgress.pending.front();
            g_objectiveProgress.pending.pop_front();
            ++applied;
            bool changed = false;
            if (research::ApplyObjectiveProgress(packet.jobName, packet.objectiveId, changed)) {
                if (changed)
                    Log("objective sync: applied %s.%s from host", packet.jobName, packet.objectiveId);
            } else if (!g_objectiveProgress.loggedFailure) {
                Log("objective sync: could not apply %s.%s; host resend and save resync remain available",
                    packet.jobName, packet.objectiveId);
                g_objectiveProgress.loggedFailure = true;
            }
        }
    }
    if (!g_story.haveHost) return;
    if (g_story.host.savedSignature != g_story.loggedHost) {
        g_story.loggedHost = g_story.host.savedSignature;
        Log("story: host saved progress %08x (%u of %u complete); ours %08x (%u of %u)", g_story.host.savedSignature,
            g_story.host.completed, g_story.host.unlocked, g_story.mine.hash, g_story.mine.completed, g_story.mine.unlocked);
    }
    if (!StoryNeedsResync(g_story.host, g_story.mine, g_story.lastResynced, g_story.pendingResync)) {
        g_story.mismatchSince = -1;
        return;
    }
    if (g_story.mismatchSince < 0) g_story.mismatchSince = now;
    if (now - g_story.mismatchSince < kStoryResyncDelay || CinematicActive()) return;
    // A host mission-start save puts this game in a mission state without the mission running: a black start
    // fade, failure zones that respawn the player at the mission's staging point. The guest stays in the open
    // world instead and catches up at the host's first save after the mission.
    if (!StoryResyncAllowed(g_peerMission.id)) {
        static uint8_t deferredFor = 0;
        if (deferredFor != g_peerMission.id) Log("story: waiting for the host to finish mission '%s' before syncing",
                                                 g_peerMission.code.c_str());
        deferredFor = g_peerMission.id;
        return;
    }
    if (!SaveTransferResync()) return;
    g_story.pendingResync = g_story.host.savedSignature;
    g_story.mismatchSince = -1;
    Log("story: host progress %08x differs from ours %08x; fetching the host's save", g_story.host.savedSignature,
        g_story.mine.hash);
    ui::Notify("Theys Gone", "Host made progress: syncing to their save");
}

void ObserveSaveEvent(UObject* obj, UObject* fn, void* parms) {
    if (!fn) return;
    enum Kind : uint8_t { kIgnored, kSaveEvent, kLoadStarted, kLoaded };
    static std::unordered_map<int32_t, Kind> saveNames;
    auto found = saveNames.find(fn->name.index);
    if (found == saveNames.end()) {
        std::string name = Name(fn);
        Kind kind = name == "ReceivePreSaveGameLoaded"  ? kLoadStarted :
                    name == "ReceivePostSaveGameLoaded" ? kLoaded :
                    name.starts_with("OnGameSaved") || name.starts_with("DisplaySaveGameUI") ||
                            name == "ReceivePreCheckpointSave" ? kSaveEvent : kIgnored;
        found = saveNames.emplace(fn->name.index, kind).first;
    }
    // Runs for every ProcessEvent: filter by name before the costlier liveness checks.
    if (found->second == kIgnored || !IsLive(obj) || !IsLive(fn)) return;
    if (!SaveGuardActive()) {
        // Host or solo: our own save is authoritative; remember what it now contains, or what was loaded.
        if (found->second == kSaveEvent) g_story.savePending = true;
        if (found->second == kLoaded) g_story.loadPending = true;
        return;
    }
    // Both are broadcast to every actor around an in-place load. Only a load that started after the host
    // save was adopted has read it, so only that one may release the pins.
    if (found->second == kLoadStarted) {
        if (!g_saveLoading) {
            g_loadAfterAdopt = SaveGuardAdopted();
            g_loadStartedAt = Now();
            g_loadExpectedSignature = g_story.pendingResync ? g_story.pendingResync :
                (g_story.haveHost ? g_story.host.savedSignature : 0);
        }
        g_saveLoading = true;
        return;
    }
    if (found->second == kLoaded) {
        bool adoptedLoad = g_saveLoading && g_loadAfterAdopt;
        g_saveLoading = g_loadAfterAdopt = false;
        if (adoptedLoad && SaveGuardPinned()) {
            g_loadVerificationPending = true;
            g_loadVerificationAt = Now() + 1.0;
            g_loadVerificationDeadline = Now() + 60.0;
        }
        return;
    }
    std::string name = Name(fn);
    unsigned type = name.starts_with("OnGameSaved") && parms ? *static_cast<const uint8_t*>(parms) : 255u;
    Log("save guard: game event %s.%s type=%u", Name(obj->cls).c_str(), name.c_str(), type);
}

void VerifyAdoptedSaveLoad(double now, double wall) {
    if (!g_loadVerificationPending || wall < g_loadVerificationAt) return;
    if (!SaveGuardPinned()) {
        g_loadVerificationPending = false;
        return;
    }

    StorySignature loaded = ReadStory();
    if (!loaded.valid) {
        if (wall >= g_loadVerificationDeadline) {
            g_loadVerificationPending = false;
            Log("save transfer: could not read story progress after loading; host save remains pinned");
            ui::Notify("Theys Gone", "Couldn't verify the host save; return to the main menu and Continue");
        } else {
            g_loadVerificationAt = wall + 1.0;
        }
        return;
    }

    g_story.mine = loaded;
    g_story.sampledAt = now;
    uint32_t hostSignature = g_story.haveHost ? g_story.host.savedSignature : 0;
    if (!g_loadExpectedSignature && !hostSignature && !g_story.pendingResync) {
        g_loadVerificationPending = false;
        SaveGuardLoaded();
        g_teleportAfterLoad = true;
        Log("save transfer: initial host save loaded without verification; no saved story signature is available");
        return;
    }
    bool matches = StoryResyncMatches(g_loadExpectedSignature, loaded) ||
                   StoryResyncMatches(hostSignature, loaded);
    // A load from the title menu reports itself loaded while the job manager still holds a fresh game's
    // progress; the save's progress is in place once the player's pawn exists.
    if (!matches && !IsLive(g_pawn) && wall < g_loadVerificationDeadline) {
        g_loadVerificationAt = wall + 1.0;
        return;
    }
    g_loadVerificationPending = false;
    if (!matches) {
        Log("save transfer: loaded progress %08x does not match expected host progress %08x; host save remains pinned",
            loaded.hash, g_loadExpectedSignature);
        ui::Notify("Theys Gone", "Host progress wasn't verified; return to the main menu and Continue");
        return;
    }

    g_story.lastResynced = loaded.hash;
    g_story.pendingResync = 0;
    g_adoptedReloads = 0;
    SaveGuardLoaded();
    g_teleportAfterLoad = true;
    Log("save transfer: verified loaded host progress %08x", loaded.hash);
}

// The slowest tick section in each 5 s perf window, to place frame-time peaks.
struct SlowSection {
    const char* name = "";
    double ms = 0;
} g_slowSection;

template <class F> void TimedSection(const char* name, F&& f) {
    double start = Now();
    f();
    double ms = (Now() - start) * 1000;
    if (ms > g_slowSection.ms) g_slowSection = {name, ms};
}

void Tick(bool hudFrame) {
    double wall = Now();
    if (!hudFrame && (wall - g_lastHudTick < 0.5 || wall - g_lastTick < kTickInterval)) return;
    g_lastTick = wall;
    if (!g_ready) {
        if (!ResolveEngine()) {
            g_failed = true;
            return;
        }
        g_ready = true;
    }
    // Engine real time advances once per frame, unlike the variable moment the HUD event runs.
    static bool engineClock = true;
    float engineTime = 0;
    bool engineValid = false;
    if (engineClock && IsLive(g_controller)) {
        Call realTime(C.statics, "GetRealTimeSeconds");
        engineValid = realTime.set("WorldContextObject", g_controller).invoke();
        if (engineValid) {
            engineTime = realTime.get<float>("ReturnValue");
        } else {
            engineClock = false;
            Log("tick: engine real time unavailable; motion uses the wall clock");
        }
    }
    double now = g_frameClock.Update(wall, engineTime, engineValid);
    g_tickNow = now;
    UpdateWeaponWheelTime(now);
    // Without a controller (title menu, loads) FindLocalController walks every UObject; don't do that per tick.
    if (now - g_lastScan >= (IsLive(g_controller) ? 1.0 : 0.5)) {
        g_lastScan = now;
        auto controller = FindLocalController();
        if (controller != g_controller) {
            Log("local controller: %s", controller ? FullName(controller).c_str() : "none");
            g_controller = controller;
        }
    }
    auto pawn = g_controller ? Prop(g_controller, "Pawn") : nullptr;
    pawn = IsLive(pawn) && InGameplay(pawn) ? pawn : nullptr;
    if (pawn != g_pawn) {
        Log("local pawn: %s", pawn ? FullName(pawn).c_str() : "none");
        // The avatar may belong to the previous pawn's world; respawn it next to the new one.
        DestroyAvatar();
        DestroyBike();
        DestroyEnemyReplicas();
        g_localBike = nullptr;
        g_localAppearance.Clear();
        ++g_consent;
        g_pawn = pawn;
        g_localSettledAt = now + 5.0;
    }
    if (g_pawn && g_cfg.discovery && g_pawn != g_discoveredPawn) {
        g_discoveredPawn = g_pawn;
        Discover(g_pawn);
    }
    if (g_pawn && g_cfg.debugTools && g_pawn != g_debugDiscoveredPawn) {
        g_debugDiscoveredPawn = g_pawn;
        DiscoverDebug(g_pawn);
    }
    static bool wasAlive = false, wasConnected = false;
    bool alive = g_pawn && Alive(g_pawn), connected = now - g_lastRecv < kPeerTimeout;
    if (alive != wasAlive || (wasConnected && !connected)) ++g_consent;
    if (wasConnected && !connected && !g_announcedPartner.empty()) {
        g_events.Add(g_announcedPartner + " disconnected");
        g_announcedPartner.clear();
        // A LAN host forgets the silent partner so the next player can take the slot.
        if (g_kind == session::Kind::LanHost) g_udp.DropPartner();
        ResetPartner();
    }
    wasAlive = alive;
    wasConnected = connected;
    if (g_net != &g_udp) g_udp.Poll(now);
    g_net->Poll(now);
    if (g_net != &g_steam) g_steam.Poll(now);
    TimedSection("ReceiveRemote", [&] { ReceiveRemote(now); });
    UpdateTutorialSync(now);
    UpdateMenuPause(now);
    TimedSection("UpdateSession", [&] { UpdateSession(now); });
    if (g_cfg.menuDiscovery) {
        static bool held = false;
        bool down = OwnWindowFocused() && (GetAsyncKeyState(VK_F6) & 0x8000);
        if (down && !held) DiscoverMenus();
        held = down;
    }
    UpdateGuestSaveProtection(HostOptionsKnown() && Options().hostSave);
    if (g_saveLoading && wall - g_loadStartedAt >= 60.0) {
        bool adoptedLoad = g_loadAfterAdopt;
        g_saveLoading = g_loadAfterAdopt = false;
        Log("save guard: %s load event timed out", adoptedLoad ? "adopted host" : "game");
        if (adoptedLoad)
            ui::Notify("Theys Gone", "Host save load timed out; return to the main menu and Continue");
    }
    SaveTransferConfigure(g_cfg.hostSave, HostOptionsKnown() && Options().hostSave);
    SaveTransferTick(TransferContext(now));
    if (IsGuest() && SaveTransferFailed()) {
        g_saveTransferJoinWarning = session::NextJoinWarning(g_saveTransferJoinWarning, false, IsLive(g_pawn), true);
        SaveTransferGuestReset();
        EndGuestSession(session::GuestEnd::SaveFailed, now);
    }
    static bool adopted = false;
    if (bool nowAdopted = SaveGuardAdopted(); nowAdopted != adopted) {
        adopted = nowAdopted;
        g_adoptedReloads = 0;
        if (adopted) ui::TitleSavesChanged();
    }
    LoadAdoptedSave(now);
    VerifyAdoptedSaveLoad(now, wall);
    TimedSection("UpdateStory", [&] { UpdateStory(now); });
    TimedSection("UpdateActiveMission", [&] { UpdateActiveMission(now); });
    static double teleportAt = -1;
    if (g_teleportAfterLoad) {
        g_teleportAfterLoad = false;
        teleportAt = now + 5.0;
    }
    // The host sends no world state during its cinematics, where it may stand far from where it will play.
    if (teleportAt >= 0 && now >= teleportAt && g_pawn && now >= g_localSettledAt && !g_motion.Empty() &&
        now - g_lastRecv < kPeerTimeout && (g_peer.flags & kWorldState)) {
        teleportAt = -1;
        LiftStuckMissionFade();
        Log("save transfer: moving to the host after loading its save");
        TeleportToPartner(g_pawn, now);
    } else if (teleportAt >= 0 && now > teleportAt + 60) {
        teleportAt = -1;
    }
    TimedSection("UpdateWorldSync", [&] { UpdateWorldSync(g_pawn, now); });
    TimedSection("UpdateDebugTools", [&] { UpdateDebugTools(now); });
    if (g_cfg.debugTools) {
        research::MissionWatchTick(now);
        research::AnimMirrorTick();
        research::HordeTransformProbeTick(now);
        research::NetPossessTick(now);
    }
    UpdateDamageScope(now);
    if (g_pawn && now - g_lastScan < kTickInterval && now >= g_localSettledAt) FindLocalBike(g_pawn);
    TimedSection("UpdateBike", [&] { UpdateBike(g_pawn, now); });
    TimedSection("UpdatePartnerMarker", [&] { UpdatePartnerMarker(now); });
    UpdatePassenger(now);
    PollMelee();
    if (now >= g_nextSend) {
        g_nextSend += kSendInterval;
        if (g_nextSend <= now) g_nextSend = now + kSendInterval;
        TimedSection("SendLocalState", [&] { SendLocalState(g_pawn, now); });
    }
    TimedSection("UpdateAvatar", [&] { UpdateAvatar(g_pawn, now); });
    TimedSection("UpdateGear", [&] { UpdateGear(g_pawn, now); });
    UpdateHandoff(now);
    TimedSection("SendEnemies", [&] { SendEnemies(g_pawn, now); });
    TimedSection("SendCrowd", [&] { SendCrowd(g_pawn, now); });
    TimedSection("UpdateEnemyReplicas", [&] { UpdateEnemyReplicas(g_pawn, now); });
    TimedSection("UpdateCrowd", [&] { UpdateCrowd(g_pawn, now); });
    TimedSection("ResendEnemyHits", [&] { ResendEnemyHits(now); });
    TimedSection("SuppressLocalAI", [&] { SuppressLocalAI(now); });
    TimedSection("UpdatePartnerProxy", [&] { UpdatePartnerProxy(now); });
    TimedSection("UpdatePartnerStreaming", [&] { UpdatePartnerStreaming(now); });
    StepMoveBy(now);
    TimedSection("UpdateRegroup", [&] { UpdateRegroup(now); });
    if (g_shortcuts.PassengerPressed(OwnWindowFocused())) TogglePassenger(now);
    UpdateRidePrompt(now);
    // Show each new gameplay message (passenger, teleport, friendly fire) on the HUD.
    static std::string shownError;
    if (g_settingsError != shownError) {
        shownError = g_settingsError;
        if (!shownError.empty()) ui::Notify("Theys Gone", shownError);
    }
    static double lastLocalAppearance = -10;
    if (g_pawn && !g_passenger.pawn && now >= g_localSettledAt && now - lastLocalAppearance >= 0.25) {
        lastLocalAppearance = now;
        for (auto component : OwnedMeshes(g_characterMeshes, g_pawn, now)) {
            if (IsLive(component)) g_localAppearance.Apply(component, g_settings);
        }
    }
    if (g_cfg.discovery) {
        static bool held = false;
        bool down = OwnWindowFocused() && (GetAsyncKeyState(VK_F6) & 0x8000);
        if (down && !held && g_pawn) Discover(g_pawn);
        held = down;
    }
    HandleTeleport(g_pawn, now);
    if (g_teleportRequested && !g_menuPause.localMenu) {
        g_teleportRequested = false;
        TeleportToPartner(g_pawn, now);
    }
    static double profileStart = now, total = 0, peak = 0;
    static uint64_t frames = 0, previousReceived = 0, previousSent = 0;
    double elapsed = (Now() - wall) * 1000;
    total += elapsed;
    peak = std::max(peak, elapsed);
    ++frames;
    if (now - profileStart >= 5) {
        double seconds = now - profileStart;
        Log("perf: updates=%.1f/s tick mean=%.2fms peak=%.2fms send=%.1f/s recv=%.1f/s riding lookup=%.2fms (%llu calls) "
            "buffer=%.0fms extrapolated=%llu held=%llu resets=%llu clock resyncs=%llu wall-fallbacks=%llu slowest=%s %.1fms",
            frames / seconds, total / frames, peak, (g_seq - previousSent) / seconds,
            (g_receivedStates - previousReceived) / seconds,
            g_ridingLookups ? g_ridingLookupTime * 1000 / g_ridingLookups : 0,
            static_cast<unsigned long long>(g_ridingLookups), g_motion.DelaySeconds() * 1000,
            static_cast<unsigned long long>(g_motion.Stats().extrapolated),
            static_cast<unsigned long long>(g_motion.Stats().held),
            static_cast<unsigned long long>(g_motion.Stats().resets), g_frameClock.Resyncs(),
            g_frameClock.Fallbacks(), g_slowSection.name, g_slowSection.ms);
        g_slowSection = {};
        Log("perf: pose sent=%.1f pkt/s %.1f kB/s recv=%.1f pkt/s rejected=%llu read mean=%.3fms avatar=%s bike=%s",
            g_poseStats.sent / seconds, g_poseStats.bytes / seconds / 1024, g_poseStats.received / seconds,
            static_cast<unsigned long long>(g_poseStats.rejected),
            g_poseStats.reads ? g_poseStats.readTime * 1000 / g_poseStats.reads : 0,
            g_avatar.posing ? "streamed" : "clips", g_bike.posing ? "streamed" : IsLive(g_bike.actor) ? "neutral" : "none");
        if (!g_enemySources.empty() || !g_enemyReplicas.empty() || g_enemyStats.rejected)
            Log("perf: enemies streamed=%d replicas=%d sent=%.1f pkt/s %.1f kB/s infos=%.1f/s applied=%.1f/s rejected=%llu read mean=%.3fms scan=%.2fms/s",
                static_cast<int>(g_enemySources.size()), static_cast<int>(g_enemyReplicas.size()), g_enemyStats.sent / seconds,
                g_enemyStats.bytes / seconds / 1024, g_enemyStats.infos / seconds, g_enemyStats.applied / seconds,
                static_cast<unsigned long long>(g_enemyStats.rejected),
                g_enemyStats.reads ? g_enemyStats.readTime * 1000 / g_enemyStats.reads : 0, g_enemyScan.time * 1000 / seconds);
        if (PawnEnemiesActive()) {
            int live = 0;
            for (const auto& [entity, replica] : g_enemyReplicas) live += IsLive(replica.standIn.pawn) ? 1 : 0;
            Log("perf: stand-ins live=%d motions=%.1f/s events=%llu one-shots sent=%llu played=%llu missing=%llu spawned=%llu failed=%llu "
                "peaks lookup=%.1fms spawn=%.1fms feed=%.1fms destroy=%.1fms frame=%.1fms",
                live, g_standInStats.motions / seconds, static_cast<unsigned long long>(g_standInStats.events),
                static_cast<unsigned long long>(g_standInStats.oneShots), static_cast<unsigned long long>(g_standInStats.played),
                static_cast<unsigned long long>(g_standInStats.missing),
                static_cast<unsigned long long>(g_standInStats.spawned), static_cast<unsigned long long>(g_standInStats.failed),
                g_standInStats.lookupPeakMs, g_standInStats.spawnPeakMs, g_standInStats.feedPeakMs,
                g_standInStats.destroyPeakMs, g_standInStats.framePeakMs);
            g_standInStats = {};
        }
        g_enemyStats = {};
        g_enemyScan.time = 0;
        g_poseStats = {};
        profileStart = now;
        previousSent = g_seq;
        previousReceived = g_receivedStates;
        frames = 0;
        total = peak = g_ridingLookupTime = 0;
        g_ridingLookups = 0;
    }
}

void HookedProcessEvent(UObject* obj, UObject* fn, void* parms) {
    DWORD thread = GetCurrentThreadId(), unset = 0;
    g_gameThread.compare_exchange_strong(unset, thread);
    if (thread != g_gameThread.load()) {
        g.processEvent(obj, fn, parms);
        return;
    }
    if (research::DropProcessEvent(obj, fn)) return;
    if (g_ready && fn && standin::Any() && standin::MuteNotify(obj, fn, parms)) return;
    if (!g_failed && !g_inTick && GetCurrentThreadId() == g_gameThread) {
        g_inTick = true;
        static int hudTick = 0;
        if (g_ready && !hudTick) hudTick = FindNameIndex("ReceiveDrawHUD");
        bool hudFrame = g_ready && fn && fn->name.index == hudTick && IsLive(g_controller) &&
            obj == Prop(g_controller, "MyHUD");
        if (hudFrame) {
            if (Now() - g_lastHudTick >= 0.5) Log("tick: synchronizing visual updates to the local HUD frame");
            g_lastHudTick = Now();
        }
        Tick(hudFrame);
        g_inTick = false;
    }
    if (g_ready && g_cfg.discovery && !g_inTick && fn) {
        static int hud = FindNameIndex("ReceiveDrawHUD");
        static int shot = FindNameIndex("OnWeaponFired_Event");
        static int melee = FindNameIndex("AnimNotify_MeleeDamage");
        if (fn->name.index == hud || fn->name.index == shot || fn->name.index == melee) {
            static bool hudLogged = false;
            if (fn->name.index != hud || !hudLogged) {
                Log("discovery: event %s on %s", Name(fn).c_str(), FullName(obj).c_str());
                if (fn->name.index == hud) hudLogged = true;
            }
        }
    }
    if (g_ready && GetCurrentThreadId() == g_gameThread) {
        bool wasInTick = g_inTick;
        g_inTick = true;
        HandleAppearanceEvent(obj, fn, parms);
        g_inTick = wasInTick;
    }
    if (g_ready && g_cfg.missionDiscovery && GetCurrentThreadId() == g_gameThread)
        TraceMissionEvent(obj, fn);
    if (g_ready && GetCurrentThreadId() == g_gameThread) ride::OnEvent(obj, fn);
    if (g_ready && GetCurrentThreadId() == g_gameThread && !g_inTick && g_proxy.pawn && fn) {
        g_inTick = true;
        OnEnemySwing(obj, fn, parms);
        if (g_cfg.attackTrace) TraceAttackEvent(obj, fn);
        g_inTick = false;
    }
    if (g_ready && research::Tracing() && GetCurrentThreadId() == g_gameThread && !g_inTick)
        research::TraceEvent(obj, fn, parms);
    if (g_ready && research::MissionWatching() && GetCurrentThreadId() == g_gameThread && !g_inTick)
        research::MissionWatchEvent(obj, fn, parms);
    if (g_ready && g_cfg.debugTools && !g_inTick)
        research::NetPossessDamage(obj, fn, parms);
    if (g_ready && research::AnimMirroring() && GetCurrentThreadId() == g_gameThread && !g_inTick &&
        research::AnimMirrorEvent(obj, fn, parms))
        return;
    if (g_ready && GetCurrentThreadId() == g_gameThread && research::NetPossessSwallow(obj, fn)) return;
    bool ownUi = g_ready && !g_inTick && GetCurrentThreadId() == g_gameThread && IsLive(obj) && IsLive(fn);
    if (ownUi) {
        g_inTick = true;
        bool swallow = ui::BeforeEvent(obj, fn, parms);
        g_inTick = false;
        if (swallow) return;
    }
    if (g_ready && g_cfg.menuDiscovery && !g_inTick && IsLive(obj) && IsLive(fn) &&
        Name(obj->cls) == "UI_MainMenuWidget_C") {
        std::string name = Name(fn);
        if (name == "OnConfirmPressed" || name == "ConfirmSelection" || name == "SetCursorPosition" ||
            name == "SetSelectedPage" || name.starts_with("BndEvt__MenuInteract_MainMenu")) {
            int cursor = -1, page = -1, position = -1;
            GetProp(obj, "CursorPosition", cursor);
            GetProp(obj, "ActiveMenuPageIndex", page);
            ReadEventParam(fn, parms, "Position", position);
            Log("menu discovery: %s cursor=%d page=%d position=%d", name.c_str(), cursor, page, position);
        }
    }
    if (g_ready && GetCurrentThreadId() == g_gameThread)
        ObserveSaveEvent(obj, fn, parms);
    if (g_ready && fn && GetCurrentThreadId() == g_gameThread && BlockGuestMissionStart(obj, fn, parms))
        return;
    g.processEvent(obj, fn, parms);
    if (g_ready && GetCurrentThreadId() == g_gameThread)
        ObserveTutorialEvent(obj, fn, parms);
    if (g_ready && research::AnimMirroring() && GetCurrentThreadId() == g_gameThread)
        research::AnimMirrorEventDone(obj, fn);
    if (ownUi && obj == g_controller) {
        g_inTick = true;
        UpdateWeaponWheelTime(Now());
        UpdateMenuPause(Now());
        g_inTick = false;
    }
    if (ownUi && IsLive(obj)) {
        g_inTick = true;
        ui::AfterEvent(obj, fn);
        g_inTick = false;
    }
    if (g_ready && !g_inTick && GetCurrentThreadId() == g_gameThread && fn) {
        g_inTick = true;
        ObserveAttack(obj, fn, parms);
        g_inTick = false;
    }
}

bool InstallHook(uint8_t* target) {
    if (std::memcmp(target, kPrologue, sizeof kPrologue) != 0) {
        Log("FATAL: ProcessEvent prologue mismatch; refusing to hook");
        return false;
    }
    auto tramp = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!tramp) return false;
    std::memcpy(tramp, target, sizeof kPrologue);
    uint8_t jmp[14] = {0xFF, 0x25, 0, 0, 0, 0};
    auto back = reinterpret_cast<uint64_t>(target + sizeof kPrologue);
    std::memcpy(jmp + 6, &back, 8);
    std::memcpy(tramp + sizeof kPrologue, jmp, sizeof jmp);
    g.processEvent = reinterpret_cast<ProcessEventFn>(tramp);

    uint8_t patch[sizeof kPrologue];
    std::memset(patch, 0x90, sizeof patch);
    auto hook = reinterpret_cast<uint64_t>(&HookedProcessEvent);
    std::memcpy(jmp + 6, &hook, 8);
    std::memcpy(patch, jmp, sizeof jmp);
    DWORD old;
    if (!VirtualProtect(target, sizeof patch, PAGE_EXECUTE_READWRITE, &old)) return false;
    std::memcpy(target, patch, sizeof patch);
    VirtualProtect(target, sizeof patch, old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, sizeof patch);
    return true;
}

} // namespace

Config LoadConfig(const std::wstring& ini) {
    Config c;
    c.port = GetPrivateProfileIntW(L"Coop", L"Port", c.port, ini.c_str());
    c.peerHost = IniString(ini, L"PeerHost", "");
    c.peerPort = GetPrivateProfileIntW(L"Coop", L"PeerPort", c.port, ini.c_str());
    c.playerName = IniString(ini, L"PlayerName", c.playerName.c_str());
    c.discovery = GetPrivateProfileIntW(L"Coop", L"Discovery", 0, ini.c_str()) != 0;
    c.missionDiscovery = GetPrivateProfileIntW(L"Coop", L"MissionDiscovery", 0, ini.c_str()) != 0;
    c.missionDiscoveryTokens = IniString(ini, L"MissionDiscoveryTokens", "");
    c.missionObjectiveSync = GetPrivateProfileIntW(L"Coop", L"MissionObjectiveSync", 1, ini.c_str()) != 0;
    c.menuDiscovery = GetPrivateProfileIntW(L"Coop", L"MenuDiscovery", 0, ini.c_str()) != 0;
    c.hostSave = GetPrivateProfileIntW(L"Coop", L"HostSave", 1, ini.c_str()) != 0;
    c.debugTools = GetPrivateProfileIntW(L"Coop", L"DebugTools", 0, ini.c_str()) != 0;
    c.pawnEnemies = GetPrivateProfileIntW(L"Research", L"PawnEnemies", 1, ini.c_str()) != 0;
    c.attackTrace = GetPrivateProfileIntW(L"Research", L"AttackTrace", 0, ini.c_str()) != 0;
    c.guestCutscenes = GetPrivateProfileIntW(L"Research", L"GuestCutscenes", 0, ini.c_str()) != 0;
    c.crowdDisplay = c.debugTools && GetPrivateProfileIntW(L"Research", L"CrowdDisplay", 0, ini.c_str()) != 0;
    c.companionResourceTrace = GetPrivateProfileIntW(L"Research", L"CompanionResourceTrace", 0, ini.c_str()) != 0;
    c.debugInMissions = GetPrivateProfileIntW(L"Research", L"DebugInMissions", 0, ini.c_str()) != 0;
    c.debugFailSaveGuard =
        c.debugTools && GetPrivateProfileIntW(L"Coop", L"DebugFailSaveGuard", 0, ini.c_str()) != 0;
    c.partnerMarker = GetPrivateProfileIntW(L"Coop", L"PartnerMarker", 1, ini.c_str()) != 0;
    c.animIdle = IniString(ini, L"AnimIdle", c.animIdle.c_str());
    c.animWalk = IniString(ini, L"AnimWalk", c.animWalk.c_str());
    c.animRun = IniString(ini, L"AnimRun", c.animRun.c_str());
    c.animSprint = IniString(ini, L"AnimSprint", c.animSprint.c_str());
    c.teleportKey = GetPrivateProfileIntW(L"Coop", L"TeleportKey", c.teleportKey, ini.c_str());
    c.poseRate = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"Coop", L"PoseRate", c.poseRate, ini.c_str())), 10, 30);
    c.poseFace = GetPrivateProfileIntW(L"Coop", L"PoseFace", 0, ini.c_str()) != 0;
    std::string transport = IniString(ini, L"Transport", "menu");
    std::transform(transport.begin(), transport.end(), transport.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    c.autoLan = transport == "udp";
    if (!c.autoLan && transport != "menu") Log("config: unknown Transport '%s'; using menu", transport.c_str());
    c.lobbyVisibility = IniString(ini, L"Visibility", c.lobbyVisibility.c_str());
    c.steamPumpCallbacks = GetPrivateProfileIntW(L"Coop", L"SteamPumpCallbacks", 0, ini.c_str()) != 0;
    c.steamApp = IniString(ini, L"SteamApp", c.steamApp.c_str());
    c.freeRoam = GetPrivateProfileIntW(L"Coop", L"FreeRoam", 0, ini.c_str()) != 0;
    c.followTravel = GetPrivateProfileIntW(L"Coop", L"FollowTravel", 1, ini.c_str()) != 0;
    return c;
}

bool Install(const std::wstring& basePath) {
    g_basePath = basePath;
    LogOpen(basePath + L".log");
    Log("Theys Gone %s starting (protocol v%u)", COOP_VERSION, static_cast<unsigned>(kProtocolVersion));
    g_cfg = LoadConfig(basePath + L".ini");
    if (g_cfg.missionObjectiveSync && !g_cfg.hostSave) {
        Log("config: MissionObjectiveSync requires HostSave=1; objective sync disabled");
        g_cfg.missionObjectiveSync = false;
    } else if (g_cfg.missionObjectiveSync) {
        Log("objective sync: enabled when hosting; save resync remains the fallback");
    }
    if (g_cfg.debugFailSaveGuard)
        Log("save guard: DebugFailSaveGuard=1; the guest sandbox will refuse to start (test only)");
    g_debugRequests.Initialize(GetPrivateProfileIntW(L"Debug", L"Request", 0, (basePath + L"-debug.ini").c_str()));
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&g_session), sizeof g_session,
                       BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) {
        Log("FATAL: could not generate the network session identifier");
        return false;
    }
    if (!g_session) g_session = 1;
    std::wstring ini = basePath + L".ini";
    auto palette = [&](const wchar_t* key) {
        int value = static_cast<int>(GetPrivateProfileIntW(L"Coop", key, 0, ini.c_str()));
        if (value < 0 || value >= kPaletteCount) {
            Log("settings: invalid palette for %s; using Original", Narrow(std::wstring(key)).c_str());
            return 0;
        }
        return value;
    };
    g_settings.jacket = palette(L"JacketColor");
    g_settings.trousers = palette(L"TrousersColor");
    g_settings.capColor = palette(L"CapColor");
    g_settings.cap = GetPrivateProfileIntW(L"Coop", L"ShowCap", 1, ini.c_str()) != 0;
    g_settings.passengers = GetPrivateProfileIntW(L"Coop", L"AllowPassenger", 1, ini.c_str()) != 0;
    if (g_cfg.port == 0 || g_cfg.port > 65535 || g_cfg.peerPort == 0 || g_cfg.peerPort > 65535) {
        Log("FATAL: Port and PeerPort must be between 1 and 65535");
        return false;
    }
    session::Visibility visibility = session::Visibility::Friends;
    if (!session::ParseVisibility(g_cfg.lobbyVisibility, visibility))
        Log("config: unknown Visibility '%s'; using friends", g_cfg.lobbyVisibility.c_str());
    g_steam.SetVisibility(visibility);
    if (!steam::ParseSteamApp(g_cfg.steamApp, g_steamApp))
        Log("config: unknown SteamApp '%s'; using daysgone", g_cfg.steamApp.c_str());
    ui::Configure(g_cfg.menuDiscovery);
    Log("config: transport=%s port=%u peer=%s:%u name=%s visibility=%s steam=%s", g_cfg.autoLan ? "udp (LAN at launch)" : "menu",
        g_cfg.port, g_cfg.peerHost.empty() ? "(host mode)" : g_cfg.peerHost.c_str(), g_cfg.peerPort,
        g_cfg.playerName.empty() ? "(Steam name)" : g_cfg.playerName.c_str(), session::VisibilityName(visibility),
        steam::SteamAppName(g_steamApp));
    if (g_cfg.missionDiscovery)
        Log("mission discovery: read-only signature tracing enabled; parameter values are not logged");

    g.imageBase = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    auto dos = reinterpret_cast<IMAGE_DOS_HEADER*>(g.imageBase);
    auto nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(g.imageBase + dos->e_lfanew);
    if (nt->FileHeader.TimeDateStamp != kExpectedTimestamp || nt->OptionalHeader.SizeOfImage != kExpectedImageSize) {
        Log("FATAL: unsupported DaysGone.exe (timestamp 0x%lx, image size 0x%lx); mod disabled",
            nt->FileHeader.TimeDateStamp, nt->OptionalHeader.SizeOfImage);
        return false;
    }
    // Passthrough until this player joins a host that shares its save.
    InstallSaveGuard(g_basePath + L"-guest-saves");
    g.objectArray = reinterpret_cast<uint8_t*>(g.imageBase + kObjectArrayRva);
    if (!InstallHook(reinterpret_cast<uint8_t*>(g.imageBase + kProcessEventRva))) return false;
    Log("ProcessEvent hook installed");
    if (g_cfg.freeRoam) streaming::Install(g.imageBase);
    return true;
}

} // namespace coop
