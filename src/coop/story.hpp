#pragma once

#include <cstdint>
#include <cstring>
#include <string_view>

#include "mutation.hpp"

namespace coop {

// Story progress, host to guest. The host's save is authoritative: the guest compares saved job and
// objective progress with its own and reloads the host's save when they differ.
constexpr uint32_t kStoryMagic = 0x54534D44; // "DMST"
constexpr uint16_t kStoryVersion = 4;
constexpr double kStoryInterval = 1.0;        // host resend period
constexpr double kStorySampleInterval = 3.0;  // how often each side recomputes its own signature
constexpr double kStoryResyncDelay = 6.0;     // a mismatch must persist this long before reloading
constexpr double kObjectiveProgressInterval = 3.0; // host retries completed objectives
constexpr uint32_t kObjectiveProgressMagic = 0x424F4D44; // "DMOB"
constexpr uint16_t kObjectiveProgressVersion = 1;
constexpr size_t kObjectiveNameBytes = 48;
constexpr int kAdoptedReloadAttempts = 3; // in-place reloads of one adopted host save before giving up

#pragma pack(push, 1)
struct StoryPacket {
    uint32_t magic;
    uint16_t version;
    uint8_t episode, flags;
    uint32_t session;
    uint32_t savedSignature; // progress at the host's last save; 0 until it has saved this session
    uint32_t liveSignature;  // progress right now
    uint32_t saveSerial;     // increments with every host save
    uint16_t completed, unlocked; // jobs and missions complete / known
    uint32_t sequence;       // increments on every host resend
};

struct ObjectiveProgressPacket {
    uint32_t magic;
    uint16_t version;
    uint8_t state, flags;
    uint32_t session;
    uint32_t sequence;
    char jobName[kObjectiveNameBytes];
    char objectiveId[kObjectiveNameBytes];
};
#pragma pack(pop)
static_assert(sizeof(ObjectiveProgressPacket) == 112, "objective progress wire size");

struct StorySignature {
    uint32_t hash = 0;
    uint16_t completed = 0, unlocked = 0;
    uint8_t episode = 0;
    bool valid = false;
};

// Open-world activities (infestations, ambush zones, NERO sites, hordes, encounter zones) activate and
// reset with the player's position, so only their completion is story progress.
inline bool IsWorldActivityJob(std::string_view name) {
    if (COOP_MUTANT_IS(6)) return false;
    for (std::string_view prefix : {"IZ_", "NERO_", "Horde", "BZ_"})
        if (name.starts_with(prefix)) return true;
    return name.find("_AZ_") != std::string_view::npos;
}

// FNV-1a over job and mission state plus active-job objective IDs and states, in a fixed order.
class StoryHasher {
public:
    void Add(std::string_view name, bool completed, uint8_t state = 0, int32_t objective = -1) {
        if (IsWorldActivityJob(name)) state = 0, objective = -1;
        for (char c : name) Mix(static_cast<uint8_t>(c));
        Mix(completed ? 1 : 0);
        Mix(state);
        uint32_t progress = static_cast<uint32_t>(objective);
        for (int shift = 0; shift < 32; shift += 8) Mix(static_cast<uint8_t>(progress >> shift));
        ++unlocked_;
        completed_ += completed ? 1 : 0;
    }
    void AddObjectiveState(std::string_view jobName, std::string_view identifier, uint16_t index, uint8_t state) {
        if (IsWorldActivityJob(jobName)) return;
        Mix(0xff);
        for (char c : jobName) Mix(static_cast<uint8_t>(c));
        Mix(0);
        for (char c : identifier) Mix(static_cast<uint8_t>(c));
        Mix(0);
        Mix(static_cast<uint8_t>(index));
        Mix(static_cast<uint8_t>(index >> 8));
        Mix(state);
    }
    StorySignature Finish(uint8_t episode) {
        Mix(episode);
        StorySignature out;
        out.hash = hash_ ? hash_ : 1;
        out.completed = completed_;
        out.unlocked = unlocked_;
        out.episode = episode;
        out.valid = true;
        return out;
    }

private:
    void Mix(uint8_t byte) {
        hash_ ^= byte;
        hash_ *= 16777619u;
    }
    uint32_t hash_ = 2166136261u;
    uint16_t completed_ = 0, unlocked_ = 0;
};

inline StoryPacket EncodeStory(uint32_t session, const StorySignature& live, uint32_t savedSignature, uint32_t saveSerial,
                               uint32_t sequence) {
    StoryPacket out{};
    out.magic = kStoryMagic;
    out.version = kStoryVersion;
    out.session = session;
    out.episode = live.episode;
    out.savedSignature = savedSignature;
    out.liveSignature = live.hash;
    out.saveSerial = saveSerial;
    out.completed = live.completed;
    out.unlocked = live.unlocked;
    out.sequence = sequence;
    return out;
}

inline bool DecodeStory(const char* data, int len, StoryPacket& out) {
    if (len != static_cast<int>(sizeof(StoryPacket))) return false;
    std::memcpy(&out, data, sizeof out);
    return out.magic == kStoryMagic && out.version == kStoryVersion && out.session && out.sequence && !out.flags &&
           out.completed <= out.unlocked;
}

inline bool StorySequenceIsNewer(uint32_t candidate, uint32_t previous) {
    uint32_t distance = candidate - previous;
    return distance != 0 && distance < 0x80000000u;
}

inline bool StoryPacketIsNewer(const StoryPacket& candidate, const StoryPacket& previous) {
    if (COOP_MUTANT_IS(11)) return true;
    return candidate.session != previous.session || StorySequenceIsNewer(candidate.sequence, previous.sequence);
}

inline bool StoryNameIsValid(std::string_view name) {
    if (name.empty() || name.size() >= kObjectiveNameBytes) return false;
    for (char c : name) {
        bool valid = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                     c == '_' || c == '-' || c == '.';
        if (!valid) return false;
    }
    return true;
}

// The host's mission cutscene: its cinematic level name while one plays.
constexpr uint32_t kCutsceneMagic = 0x53434D44; // "DMCS"
constexpr uint16_t kCutsceneVersion = 1;
#pragma pack(push, 1)
struct CutscenePacket {
    uint32_t magic;
    uint16_t version;
    uint8_t active, mission; // mission: the host's story mission ID, 0 for none
    uint32_t session;
    uint32_t sequence; // changes with each start and end; a repeat carries the same number
    char name[kObjectiveNameBytes]; // empty when not active
};
#pragma pack(pop)
static_assert(sizeof(CutscenePacket) == 64, "cutscene wire size");

inline bool StoryNameIsValid(std::string_view name);

inline CutscenePacket EncodeCutscene(uint32_t session, uint32_t sequence, bool active, uint8_t mission,
                                     std::string_view name) {
    CutscenePacket out{};
    if (!session || !sequence || (active ? !StoryNameIsValid(name) : !name.empty())) return out;
    out.magic = kCutsceneMagic;
    out.version = kCutsceneVersion;
    out.active = active ? 1 : 0;
    out.mission = mission;
    out.session = session;
    out.sequence = sequence;
    std::memcpy(out.name, name.data(), name.size());
    return out;
}

inline bool DecodeCutscene(const char* data, int len, CutscenePacket& out) {
    if (len != static_cast<int>(sizeof(CutscenePacket))) return false;
    std::memcpy(&out, data, sizeof out);
    size_t length = 0;
    while (length < kObjectiveNameBytes && out.name[length]) ++length;
    if (length >= kObjectiveNameBytes) return false;
    bool nameOk = out.active ? StoryNameIsValid(std::string_view(out.name, length)) : length == 0;
    return out.magic == kCutsceneMagic && out.version == kCutsceneVersion && out.active <= 1 && out.session &&
           out.sequence && nameOk;
}

// The host's tracked objective as text, for the guest's HUD: the guest runs no copy of the host's mission.
constexpr uint32_t kObjectiveTextMagic = 0x544F4D44; // "DMOT"
constexpr uint16_t kObjectiveTextVersion = 1;
constexpr size_t kObjectiveTitleBytes = 64, kObjectiveTextBytes = 192;
#pragma pack(push, 1)
struct ObjectiveTextPacket {
    uint32_t magic;
    uint16_t version, reserved;
    uint32_t session;
    uint32_t sequence; // changes with the content; a repeat carries the same number
    char title[kObjectiveTitleBytes]; // UTF-8, may be empty
    char text[kObjectiveTextBytes];   // UTF-8; empty means the host tracks no objective
};
#pragma pack(pop)
static_assert(sizeof(ObjectiveTextPacket) == 272, "objective text wire size");

// Cuts UTF-8 text to fit a field of `capacity` bytes with its terminator, never inside a character.
inline std::string_view FitUtf8(std::string_view text, size_t capacity) {
    if (text.size() < capacity) return text;
    size_t end = capacity - 1;
    while (end > 0 && (static_cast<uint8_t>(text[end]) & 0xC0) == 0x80) --end;
    return text.substr(0, end);
}

inline bool DisplayTextIsValid(const char* value, size_t capacity) {
    size_t length = 0;
    while (length < capacity && value[length]) {
        if (static_cast<uint8_t>(value[length]) < 0x20) return false;
        ++length;
    }
    return length < capacity;
}

inline ObjectiveTextPacket EncodeObjectiveText(uint32_t session, uint32_t sequence, std::string_view title,
                                               std::string_view text) {
    ObjectiveTextPacket out{};
    if (!session || !sequence) return out;
    title = FitUtf8(title, kObjectiveTitleBytes);
    text = FitUtf8(text, kObjectiveTextBytes);
    std::memcpy(out.title, title.data(), title.size());
    std::memcpy(out.text, text.data(), text.size());
    if (!DisplayTextIsValid(out.title, kObjectiveTitleBytes) || !DisplayTextIsValid(out.text, kObjectiveTextBytes))
        return ObjectiveTextPacket{};
    out.magic = kObjectiveTextMagic;
    out.version = kObjectiveTextVersion;
    out.session = session;
    out.sequence = sequence;
    return out;
}

inline bool DecodeObjectiveText(const char* data, int len, ObjectiveTextPacket& out) {
    if (len != static_cast<int>(sizeof(ObjectiveTextPacket))) return false;
    std::memcpy(&out, data, sizeof out);
    return out.magic == kObjectiveTextMagic && out.version == kObjectiveTextVersion && !out.reserved && out.session &&
           out.sequence && DisplayTextIsValid(out.title, kObjectiveTitleBytes) &&
           DisplayTextIsValid(out.text, kObjectiveTextBytes);
}

inline ObjectiveProgressPacket EncodeObjectiveProgress(uint32_t session, uint32_t sequence, std::string_view jobName,
                                                       std::string_view objectiveId, uint8_t state) {
    ObjectiveProgressPacket out{};
    if (!session || !sequence || state != 2 || !StoryNameIsValid(jobName) || !StoryNameIsValid(objectiveId)) return out;
    out.magic = kObjectiveProgressMagic;
    out.version = kObjectiveProgressVersion;
    out.state = state;
    out.session = session;
    out.sequence = sequence;
    std::memcpy(out.jobName, jobName.data(), jobName.size());
    std::memcpy(out.objectiveId, objectiveId.data(), objectiveId.size());
    return out;
}

inline bool DecodeObjectiveProgress(const char* data, int len, ObjectiveProgressPacket& out) {
    if (len != static_cast<int>(sizeof(ObjectiveProgressPacket))) return false;
    std::memcpy(&out, data, sizeof out);
    auto validField = [](const char* value) {
        size_t length = 0;
        while (length < kObjectiveNameBytes && value[length]) ++length;
        return length < kObjectiveNameBytes && StoryNameIsValid(std::string_view(value, length));
    };
    return out.magic == kObjectiveProgressMagic && out.version == kObjectiveProgressVersion && out.state == 2 &&
           !out.flags && out.session && out.sequence && validField(out.jobName) && validField(out.objectiveId);
}

// Guest decision: reload progress that is neither already verified nor being fetched.
inline bool StoryNeedsResync(const StoryPacket& host, const StorySignature& mine, uint32_t lastResyncedSignature,
                             uint32_t pendingResyncSignature) {
    if (COOP_MUTANT_IS(7)) return mine.valid && host.savedSignature && host.savedSignature != mine.hash;
    return mine.valid && host.savedSignature && host.savedSignature != mine.hash &&
           host.savedSignature != lastResyncedSignature && host.savedSignature != pendingResyncSignature;
}

// The joining player does not reload into the host's progress while the host runs a story mission.
inline bool StoryResyncAllowed(uint8_t hostStoryMission) {
    if (COOP_MUTANT_IS(8)) return true;
    return hostStoryMission == 0;
}

// An in-place reload can keep landing on an older local checkpoint, so it is retried a few times only.
inline bool AdoptedReloadAllowed(int attemptsSoFar) {
    if (COOP_MUTANT_IS(9)) return true;
    return attemptsSoFar < kAdoptedReloadAttempts;
}

inline bool StoryResyncMatches(uint32_t expectedSignature, const StorySignature& loaded) {
    if (COOP_MUTANT_IS(10)) return loaded.valid;
    return expectedSignature && loaded.valid && expectedSignature == loaded.hash;
}

} // namespace coop
