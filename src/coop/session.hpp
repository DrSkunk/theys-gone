#pragma once
// Platform-independent co-op session model: the event log, Steam lobby visibility, the native CO-OP menu
// pages and the LAN discovery beacon. The game-facing code in coop.cpp and native_ui.cpp renders this.
#include "mutation.hpp"
#include "protocol.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

namespace coop::session {

// ---- Event log -------------------------------------------------------------------------------------

struct LogEntry {
    uint64_t serial = 0;
    std::string text;
};

// The visible session log ("X is connecting", "X disconnected", ...). Serials let each view (menus,
// HUD notifications) show only entries it has not displayed yet.
class EventLog {
public:
    static constexpr size_t kCapacity = 32;

    void Add(std::string text) {
        if (text.empty()) return;
        entries_.push_back({++serial_, std::move(text)});
        while (entries_.size() > kCapacity) entries_.pop_front();
    }
    uint64_t Serial() const { return serial_; }
    std::vector<std::string> Last(size_t count) const {
        std::vector<std::string> out;
        size_t start = entries_.size() > count ? entries_.size() - count : 0;
        for (size_t i = start; i < entries_.size(); ++i) out.push_back(entries_[i].text);
        return out;
    }
    std::vector<LogEntry> Since(uint64_t serial) const {
        std::vector<LogEntry> out;
        for (const auto& entry : entries_)
            if (entry.serial > serial) out.push_back(entry);
        return out;
    }

private:
    std::deque<LogEntry> entries_;
    uint64_t serial_ = 0;
};

// ---- Steam lobby visibility -------------------------------------------------------------------------

enum class Visibility : uint8_t { Private, Friends, Public };

inline const char* VisibilityName(Visibility v) {
    switch (v) {
    case Visibility::Private: return "INVITE ONLY";
    case Visibility::Public: return "PUBLIC";
    default: return "FRIENDS";
    }
}
inline Visibility NextVisibility(Visibility v) {
    return v == Visibility::Private ? Visibility::Friends :
           v == Visibility::Friends ? Visibility::Public : Visibility::Private;
}
// ELobbyType: 0 private (invite only), 1 friends only, 2 public.
inline int SteamLobbyType(Visibility v) {
    return v == Visibility::Private ? 0 : v == Visibility::Public ? 2 : 1;
}
inline const char* VisibilityKey(Visibility v) {
    return v == Visibility::Private ? "private" : v == Visibility::Public ? "public" : "friends";
}
inline bool ParseVisibility(std::string value, Visibility& out) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (value == "private" || value == "invite") out = Visibility::Private;
    else if (value == "friends") out = Visibility::Friends;
    else if (value == "public") out = Visibility::Public;
    else return false;
    return true;
}

// ---- Native CO-OP menu ------------------------------------------------------------------------------
// Drop-in model: with Steam, a player in gameplay always hosts their own lobby, and the visibility decides
// who can join. The menu offers INVITE and JOIN instead of separate host/join paths per transport.

enum class Kind : uint8_t { None, Steam, LanHost, LanJoin };

enum class Page : uint8_t { Root, Join, Public, Settings };

constexpr int kPaletteCount = 7;

inline const char* PaletteName(int index) {
    static constexpr const char* names[] = {"Original", "Crimson", "Ocean", "Forest", "Sand", "Charcoal", "Violet"};
    return index >= 0 && index < kPaletteCount ? names[index] : "Invalid";
}

enum class Action : uint8_t {
    HostLan,    // only without Steam; with Steam the player hosts automatically
    BrowseJoin, // JOIN GAME: friends' Steam lobbies and LAN hosts in one list
    BrowsePublic,
    JoinFriend,
    JoinPublic,
    JoinLan,
    Start,
    Invite,
    CycleVisibility,
    Leave,
    Refresh,
    Back,
    OpenSettings,
    Teleport, // pause menu: teleport next to the partner once the menu closes
    CycleJacket,
    CycleTrousers,
    CycleCapColor,
    ToggleCap,
    TogglePassengers,
    ToggleFriendlyFire, // first press arms, second press enables; turning it off is immediate
};

// Values shown on the PLAYER SETTINGS page; each row cycles its value on activation.
struct PlayerSettings {
    int jacket = 0;
    int trousers = 0;
    int capColor = 0;
    bool cap = true;
    bool passengers = true;
    bool friendlyFire = false;
    bool friendlyFireArmed = false;
};

struct Row {
    std::string label;
    Action action = Action::Back;
    size_t index = 0; // entry for Join* actions
};

struct View {
    bool inGame = false;        // pause menu (gameplay) rather than the title menu
    bool steamAvailable = false;
    Kind kind = Kind::None;
    bool host = true;           // this player owns the session (false while joining someone)
    bool busy = false;          // a Steam lobby create or join is in flight
    bool searching = false;     // a public lobby search is in flight
    bool canHost = true;        // false while the guest save sandbox is active (until the title menu)
    bool startReady = true;     // guest: the host's save is installed (or the host shares no save)
    Visibility visibility = Visibility::Friends;
    bool connected = false;
    std::string partner;
    std::vector<std::string> friends; // friends hosting a Theys Gone lobby
    std::vector<std::string> publicLobbies;
    std::vector<std::string> lanHosts;
    PlayerSettings settings;
    std::string notice; // save transfer, friendly fire or error status, shown under the page status
    std::string titleWarning;
};

// Keep a title-screen join failure visible until another join begins or gameplay starts.
inline bool NextJoinWarning(bool current, bool newJoin, bool inGame, bool failed) {
    return !inGame && (failed || (current && !newJoin));
}

// Whether to open this player's own Steam lobby now. Hosting starts with gameplay, never on the title
// menu, and not while playing on a borrowed (sandboxed) host save.
struct AutoHostState {
    bool steamAvailable = false;
    bool autoLan = false;   // Transport=udp hosts or joins over LAN at launch instead
    bool inGameplay = false;
    bool idle = false;      // no session, lobby, join or Steam request in flight
    bool sandboxed = false; // the guest save sandbox is active
};
inline bool ShouldAutoHost(const AutoHostState& s) {
    return s.steamAvailable && !s.autoLan && s.inGameplay && s.idle && !s.sandboxed;
}

// ---- Guest session end -----------------------------------------------------------------------------
// A guest leaves the session as soon as it is over, so it never waits on a host that is gone. On a borrowed
// (sandboxed) host save the guest then returns to the main menu, since nothing it does there is kept.

enum class GuestEnd : uint8_t { None, Left, HostEnded, HostGone, Unreachable, SaveFailed };

constexpr double kHostGoneSeconds = 15;        // connected host silent this long: it is gone
constexpr double kHostUnreachableSeconds = 20; // joined, but the host never answered
constexpr double kReturnToTitleSeconds = 10;

struct GuestLink {
    bool guest = false;
    bool everConnected = false;
    double sinceJoin = 0;
    double sincePacket = 0;
    bool hostEnded = false;   // goodbye packet, or the Steam lobby lost its host
    bool waitForHost = false; // Transport=udp: keep waiting for the configured host; only a goodbye ends it
};

inline GuestEnd CheckGuestLink(const GuestLink& l) {
    if (!l.guest) return GuestEnd::None;
    if (l.hostEnded) return GuestEnd::HostEnded;
    if (l.waitForHost) return GuestEnd::None;
    if (l.everConnected) return l.sincePacket >= kHostGoneSeconds ? GuestEnd::HostGone : GuestEnd::None;
    return l.sinceJoin >= kHostUnreachableSeconds ? GuestEnd::Unreachable : GuestEnd::None;
}

// A sandboxed guest must leave even a configured LAN session before the guard can release.
inline bool KeepGuestSession(GuestEnd end, bool autoLan, bool sandboxed) {
    if (COOP_MUTANT_IS(15)) sandboxed = false;
    return autoLan && !sandboxed && end != GuestEnd::Left && end != GuestEnd::SaveFailed;
}

// One notification that says what happened and what happens next.
inline std::string GuestEndText(GuestEnd end, const std::string& host, bool sandboxed, bool inGame) {
    std::string name = host.empty() ? "the host" : host;
    std::string text;
    switch (end) {
    case GuestEnd::Left: text = "You left " + name + "'s session."; break;
    case GuestEnd::HostEnded: text = (host.empty() ? "The host" : host) + " ended the session."; break;
    case GuestEnd::HostGone: text = (host.empty() ? "The host" : host) + " stopped responding; the session has ended."; break;
    case GuestEnd::Unreachable: text = "Couldn't reach " + name + "."; break;
    case GuestEnd::SaveFailed: text = "Host save failed; the session has ended. See TheysGone.log for details."; break;
    default: return {};
    }
    if (!sandboxed) return text;
    if (inGame && end == GuestEnd::SaveFailed)
        return text + " The save sandbox stays active. Returning to the main menu in " +
               std::to_string(static_cast<int>(kReturnToTitleSeconds)) + " s.";
    if (inGame)
        return text + " Nothing you do on this copy of their save is kept. Returning to the main menu in " +
               std::to_string(static_cast<int>(kReturnToTitleSeconds)) + " s, where your own save is available again.";
    return text + " Your own save is available again in a moment.";
}

// JOIN GAME lists a friend's lobby only when that friend owns it and it has a free slot, from the lobby
// data its owner publishes ("owner" SteamID64, "full" 0/1). Missing data (not fetched yet, older builds)
// keeps the friend listed.
inline bool ListFriendLobby(uint64_t friendId, const std::string& owner, const std::string& full) {
    if (!owner.empty() && owner != std::to_string(friendId)) return false;
    return full != "1";
}

// Main menu rows 0-8 have native mouse targets; the pause list has ten entries.
constexpr size_t kMaxRows = 9;
constexpr size_t kMaxListEntries = kMaxRows - 2; // leaves room for one action row and BACK

// Cuts UTF-8 text to at most maxBytes without splitting a character.
inline std::string TruncateUtf8(const std::string& text, size_t maxBytes) {
    if (text.size() <= maxBytes) return text;
    size_t end = maxBytes;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) --end;
    return text.substr(0, end);
}

inline std::string Upper(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char ch) { return ch < 0x80 ? static_cast<char>(std::toupper(ch)) : static_cast<char>(ch); });
    return text;
}

inline std::vector<Row> BuildRows(Page page, const View& v) {
    std::vector<Row> rows;
    if (page == Page::Settings) {
        const auto& s = v.settings;
        auto onOff = [](bool on) { return on ? std::string("ON") : std::string("OFF"); };
        rows.push_back({"JACKET: " + Upper(PaletteName(s.jacket)), Action::CycleJacket});
        rows.push_back({"TROUSERS: " + Upper(PaletteName(s.trousers)), Action::CycleTrousers});
        rows.push_back({"CAP COLOR: " + Upper(PaletteName(s.capColor)), Action::CycleCapColor});
        rows.push_back({"CAP: " + onOff(s.cap), Action::ToggleCap});
        rows.push_back({"ALLOW A PASSENGER: " + onOff(s.passengers), Action::TogglePassengers});
        // Friendly fire is per session and needs both players, so it is offered only while playing together.
        if (v.inGame && v.connected)
            rows.push_back({s.friendlyFire        ? "FRIENDLY FIRE: ON - LETHAL" :
                            s.friendlyFireArmed   ? "FRIENDLY FIRE: PRESS AGAIN TO ENABLE" :
                                                    "FRIENDLY FIRE: OFF",
                            Action::ToggleFriendlyFire});
        rows.push_back({"BACK", Action::Back});
        return rows;
    }
    if (page == Page::Join) {
        // Steam friends first, then LAN hosts; FIND PUBLIC GAMES keeps its row even when the list is full.
        size_t limit = kMaxListEntries - (v.steamAvailable ? 1 : 0);
        for (size_t i = 0; i < v.friends.size() && rows.size() < limit; ++i)
            rows.push_back({Upper(v.friends[i]), Action::JoinFriend, i});
        for (size_t i = 0; i < v.lanHosts.size() && rows.size() < limit; ++i)
            rows.push_back({Upper(v.lanHosts[i]), Action::JoinLan, i});
        if (v.steamAvailable) rows.push_back({"FIND PUBLIC GAMES", Action::BrowsePublic});
        rows.push_back({"BACK", Action::Back});
        return rows;
    }
    if (page == Page::Public) {
        for (size_t i = 0; i < v.publicLobbies.size() && i < kMaxListEntries; ++i)
            rows.push_back({Upper(v.publicLobbies[i]), Action::JoinPublic, i});
        rows.push_back({"REFRESH", Action::Refresh});
        rows.push_back({"BACK", Action::Back});
        return rows;
    }
    bool session = v.kind != Kind::None;
    bool steamHost = v.kind == Kind::Steam && v.host;
    bool guest = session && !v.host;
    if (!v.inGame && session && (v.host || v.startReady)) rows.push_back({"START GAME", Action::Start});
    if (steamHost && !v.busy && !v.connected) rows.push_back({"INVITE FRIEND", Action::Invite});
    if (v.inGame && v.connected) rows.push_back({"TELEPORT TO PARTNER", Action::Teleport});
    if (!v.connected && !guest) rows.push_back({"JOIN GAME", Action::BrowseJoin});
    if (!session && !v.steamAvailable) rows.push_back({"HOST LAN GAME", Action::HostLan});
    if (v.steamAvailable && v.canHost && (!session || steamHost))
        rows.push_back({std::string("WHO CAN JOIN: ") + VisibilityName(v.visibility), Action::CycleVisibility});
    // An empty Steam lobby is the player's own drop-in session; it has nothing to end.
    if (guest || (session && v.connected) || v.kind == Kind::LanHost)
        rows.push_back({v.host ? "END SESSION" : "LEAVE SESSION", Action::Leave});
    rows.push_back({"PLAYER SETTINGS", Action::OpenSettings});
    rows.push_back({"BACK", Action::Back});
    return rows;
}

inline const char* PageTitle(Page page, const View&) {
    switch (page) {
    case Page::Settings: return "PLAYER SETTINGS";
    case Page::Join: return "JOIN GAME";
    case Page::Public: return "PUBLIC GAMES";
    default: return "CO-OP";
    }
}

// The page's one-line state, then the notice and the newest log entries, for the menu status text.
inline std::string SessionStatus(Page page, const View& v) {
    switch (page) {
    case Page::Settings: return "Saved automatically. Your partner sees your colors.";
    case Page::Join:
        return v.friends.empty() && v.lanHosts.empty() ? "No games found. Ask a friend to invite you." : "Choose a game to join";
    case Page::Public: return v.searching ? "Searching..." : v.publicLobbies.empty() ? "No public games found" : "Public co-op games";
    default: break;
    }
    if (v.connected) return "Playing with " + v.partner;
    switch (v.kind) {
    case Kind::Steam:
        if (!v.host) return v.busy ? "Joining..." : "Connecting to the host...";
        return v.busy ? "Starting your session..." : "Hosting - waiting for a friend";
    case Kind::LanHost: return "Hosting on LAN - waiting for a friend";
    case Kind::LanJoin: return "Connecting to the host...";
    default: break;
    }
    if (!v.steamAvailable) return "Steam unavailable - LAN only";
    if (!v.canHost) return "Return to the main menu to play your own save";
    if (!v.inGame) return "Load your game to host, or join a friend";
    return "Starting your session...";
}

inline std::string StatusText(Page page, const View& v, const std::vector<std::string>& log) {
    std::string status = SessionStatus(page, v);
    if (!v.notice.empty()) status += "\n" + v.notice;
    for (const auto& line : log) status += "\n" + line;
    return status;
}

// ---- LAN discovery ----------------------------------------------------------------------------------

constexpr uint32_t kBeaconMagic = 0x42474754; // "TGGB"

#pragma pack(push, 1)
struct Beacon {
    uint32_t magic = kBeaconMagic;
    uint16_t version = kProtocolVersion;
    uint16_t port = 0;     // the host's game port
    uint32_t session = 0;  // random per process; filters our own broadcasts
    uint8_t open = 1;      // 0 once a partner is connected
    char name[32] = {};
};
#pragma pack(pop)
static_assert(sizeof(Beacon) == 45);

inline bool DecodeBeacon(const char* data, int size, Beacon& out) {
    if (size != static_cast<int>(sizeof(Beacon))) return false;
    std::memcpy(&out, data, sizeof out);
    if (out.magic != kBeaconMagic || out.version != kProtocolVersion || !out.port) return false;
    out.name[sizeof out.name - 1] = '\0';
    return true;
}

struct LanHost {
    uint32_t address = 0; // IPv4, network byte order
    uint16_t port = 0;    // host byte order
    uint32_t session = 0;
    std::string name;
    double seen = 0;
};

// Hosts heard recently, oldest first; a host disappears after it stops beaconing or fills up.
class LanDirectory {
public:
    static constexpr double kExpiry = 4.0;
    static constexpr size_t kLimit = 16;

    void Heard(const Beacon& beacon, uint32_t address, double now) {
        auto found = std::find_if(hosts_.begin(), hosts_.end(),
                                  [&](const LanHost& h) { return h.session == beacon.session; });
        if (!beacon.open) {
            if (found != hosts_.end()) hosts_.erase(found);
            return;
        }
        if (found == hosts_.end()) {
            if (hosts_.size() >= kLimit) return;
            hosts_.push_back({});
            found = hosts_.end() - 1;
        }
        found->address = address;
        found->port = beacon.port;
        found->session = beacon.session;
        found->name = beacon.name[0] ? beacon.name : "Theys Gone";
        found->seen = now;
    }
    void Prune(double now) {
        std::erase_if(hosts_, [now](const LanHost& h) { return now - h.seen > kExpiry; });
    }
    void Clear() { hosts_.clear(); }
    const std::vector<LanHost>& Hosts() const { return hosts_; }

private:
    std::vector<LanHost> hosts_;
};

} // namespace coop::session
