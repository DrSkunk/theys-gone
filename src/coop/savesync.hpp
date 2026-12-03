#pragma once

#include "sha256.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

// Host-to-guest save transfer: wire format, bundle format and the guest's pull-based receiver.
// Pure code (no Win32) so it can be unit-tested.
namespace coop::savesync {

constexpr uint32_t kMagic = 0x56534744; // "DGSV"
constexpr uint16_t kVersion = 1;
constexpr size_t kChunkBytes = 1024;
constexpr size_t kMaxFiles = 32;
constexpr size_t kNameBytes = 32;
constexpr uint32_t kMaxBundleBytes = 64u << 20;
constexpr size_t kMaxPull = 128;
constexpr double kPullRetrySeconds = 0.5;
// Chunks requested and not yet received or retried. Steam queues a fast sender's messages and then rejects
// them (LimitExceeded), together with the host's gameplay packets. The window halves when pulls go unanswered
// and grows by one chunk per window of arrivals, so the transfer shares the link instead of saturating it.
constexpr size_t kPullWindowMin = 8, kPullWindowStart = 32, kPullWindowMax = 128;

enum Type : uint8_t { kRequest = 1, kOffer = 2, kPull = 3, kChunk = 4 };

#pragma pack(push, 1)
struct Header {
    uint32_t magic;
    uint16_t version;
    uint8_t type;
    uint8_t reserved;
    uint32_t session;  // sender's session id
    uint32_t transfer; // 0 in a request
};
struct OfferPacket {
    Header header;
    uint32_t size;
    uint8_t sha[32];
};
struct PullPacket {
    Header header;
    uint16_t count;
    uint32_t indices[kMaxPull];
};
struct ChunkPacket {
    Header header;
    uint32_t index;
    uint16_t size;
    uint8_t data[kChunkBytes];
};
struct BundleEntry {
    char name[kNameBytes];
    uint32_t size;
    uint8_t sha[32];
};
#pragma pack(pop)
static_assert(sizeof(Header) == 16 && sizeof(OfferPacket) == 52 && sizeof(BundleEntry) == 68, "wire format");
static_assert(sizeof(ChunkPacket) <= 1100, "chunk datagrams stay below the safe internet payload");

struct File {
    std::string name;
    std::vector<uint8_t> data;
};

inline Header MakeHeader(Type type, uint32_t session, uint32_t transfer) {
    return Header{kMagic, kVersion, type, 0, session, transfer};
}

inline uint32_t ChunkCount(uint32_t size) { return static_cast<uint32_t>((size + kChunkBytes - 1) / kChunkBytes); }

// Save names are plain "*.sav" file names; anything that could be a path is refused.
inline bool ValidName(const std::string& name) {
    if (name.size() < 5 || name.size() >= kNameBytes || name.front() == '.') return false;
    for (char c : name)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' ||
              c == '.'))
            return false;
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](char c) { return static_cast<char>(std::tolower(c)); });
    if (!lower.ends_with(".sav") || lower.find("..") != std::string::npos) return false;
    // Windows (and Wine) treat reserved device names as devices even with an extension.
    std::string stem = lower.substr(0, lower.find('.'));
    for (const char* device : {"con", "prn", "aux", "nul", "conin$", "conout$", "clock$"})
        if (stem == device) return false;
    if (stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) && stem[3] >= '0' && stem[3] <= '9')
        return false;
    return true;
}

// Bundle: uint32 file count, one BundleEntry per file, then the file contents in order.
inline std::vector<uint8_t> BuildBundle(const std::vector<File>& files) {
    if (files.empty() || files.size() > kMaxFiles) return {};
    uint64_t total = 4 + files.size() * sizeof(BundleEntry);
    for (const auto& file : files) {
        if (!ValidName(file.name)) return {};
        total += file.data.size();
    }
    if (total > kMaxBundleBytes) return {};
    std::vector<uint8_t> out;
    out.reserve(static_cast<size_t>(total));
    uint32_t count = static_cast<uint32_t>(files.size());
    out.insert(out.end(), reinterpret_cast<uint8_t*>(&count), reinterpret_cast<uint8_t*>(&count) + 4);
    for (const auto& file : files) {
        BundleEntry entry{};
        std::memcpy(entry.name, file.name.data(), file.name.size());
        entry.size = static_cast<uint32_t>(file.data.size());
        auto digest = Sha256::Of(file.data.data(), file.data.size());
        std::memcpy(entry.sha, digest.data(), digest.size());
        auto bytes = reinterpret_cast<const uint8_t*>(&entry);
        out.insert(out.end(), bytes, bytes + sizeof entry);
    }
    for (const auto& file : files) out.insert(out.end(), file.data.begin(), file.data.end());
    return out;
}

inline bool ParseBundle(const std::vector<uint8_t>& bundle, std::vector<File>& result) {
    result.clear();
    std::vector<File> out;
    if (bundle.size() < 4 || bundle.size() > kMaxBundleBytes) return false;
    uint32_t count;
    std::memcpy(&count, bundle.data(), 4);
    if (!count || count > kMaxFiles) return false;
    size_t offset = 4 + static_cast<size_t>(count) * sizeof(BundleEntry);
    if (offset > bundle.size()) return false;
    std::vector<std::string> seen;
    for (uint32_t i = 0; i < count; ++i) {
        BundleEntry entry;
        std::memcpy(&entry, bundle.data() + 4 + i * sizeof(BundleEntry), sizeof entry);
        size_t length = strnlen(entry.name, kNameBytes);
        if (length == kNameBytes) return false;
        std::string name(entry.name, length), lower = name;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](char c) { return static_cast<char>(std::tolower(c)); });
        if (!ValidName(name) || std::find(seen.begin(), seen.end(), lower) != seen.end()) return false;
        seen.push_back(lower);
        if (entry.size > bundle.size() - offset) return false;
        File file{name, std::vector<uint8_t>(bundle.begin() + static_cast<std::ptrdiff_t>(offset),
                                             bundle.begin() + static_cast<std::ptrdiff_t>(offset + entry.size))};
        auto digest = Sha256::Of(file.data.data(), file.data.size());
        if (std::memcmp(digest.data(), entry.sha, digest.size()) != 0) return false;
        offset += entry.size;
        out.push_back(std::move(file));
    }
    if (offset != bundle.size()) return false;
    result = std::move(out);
    return true;
}

// Host snapshot policy. A story mission saves as it starts, and a guest that loads that save starts the
// mission's script on its own (a black fade, a local copy of the mission). While the host plays a story
// mission it therefore keeps serving the snapshot it built in the open world, and publishes that snapshot's
// progress so the guest verifies against it and catches up at the host's first save after the mission.
constexpr double kSnapshotReuseSeconds = 30;
constexpr double kPrebuildSettleSeconds = 3;

struct SnapshotState {
    bool have = false;
    bool freeRoam = false; // built while the host was in the open world
    bool stale = false;    // the host saved since it was built
    double age = 0;
};

enum class Serve { offer, build, wait };

inline Serve HostServe(const SnapshotState& snapshot, bool inMission, bool building) {
    if (snapshot.have && inMission && snapshot.freeRoam) return Serve::offer;
    if (snapshot.have && !snapshot.stale && snapshot.age <= kSnapshotReuseSeconds) return Serve::offer;
    return building ? Serve::wait : Serve::build;
}

// Build a fresh open-world snapshot ahead of any request, so one exists when a story mission starts.
inline bool HostPrebuild(const SnapshotState& snapshot, bool share, bool inGameplay, bool loading, bool inMission,
                         bool building, double settledSeconds) {
    return share && inGameplay && !loading && !inMission && !building &&
           (!snapshot.have || !snapshot.freeRoam || snapshot.stale) && settledSeconds >= kPrebuildSettleSeconds;
}

// The saved progress the host announces; 0 means unknown, so the guest loads without verifying it.
inline uint32_t PublishedSignature(const SnapshotState& snapshot, uint32_t snapshotSignature, uint32_t savedSignature,
                                   bool inMission) {
    return snapshot.have && snapshot.freeRoam && inMission ? snapshotSignature : savedSignature;
}

inline bool DecodeHeader(const char* data, int size, Header& out) {
    if (size < static_cast<int>(sizeof(Header))) return false;
    std::memcpy(&out, data, sizeof out);
    return out.magic == kMagic && out.version == kVersion && out.type >= kRequest && out.type <= kChunk &&
           out.session != 0 && (out.type == kRequest || out.transfer != 0);
}

// Guest side: tracks one offered bundle and decides which chunks to pull next.
class Receiver {
public:
    void Reset() { *this = Receiver{}; }

    // Starts (or keeps) the offered transfer. Returns false for an invalid offer.
    bool Offer(uint32_t transfer, uint32_t size, const uint8_t* sha) {
        if (!transfer || !size || size > kMaxBundleBytes) return false;
        if (transfer == transfer_ && size == bundle_.size()) return true;
        Reset();
        transfer_ = transfer;
        bundle_.assign(size, 0);
        std::memcpy(sha_, sha, 32);
        uint32_t chunks = ChunkCount(size);
        have_.assign(chunks, false);
        requested_.assign(chunks, kNeverRequested);
        return true;
    }

    // Stores one chunk; returns true if it was new and valid.
    bool Chunk(uint32_t transfer, uint32_t index, const uint8_t* data, size_t size) {
        if (!transfer_ || transfer != transfer_ || index >= have_.size() || have_[index]) return false;
        size_t offset = static_cast<size_t>(index) * kChunkBytes;
        size_t expected = std::min(kChunkBytes, bundle_.size() - offset);
        if (size != expected) return false;
        std::memcpy(bundle_.data() + offset, data, size);
        have_[index] = true;
        ++received_;
        window_ = std::min<double>(kPullWindowMax, window_ + 1.0 / window_);
        return true;
    }

    // Missing chunks that were not requested within the retry window, in order, starting at a rolling cursor.
    std::vector<uint32_t> NextPull(double now, size_t max) {
        std::vector<uint32_t> out;
        size_t chunks = have_.size(), pending = 0;
        bool lost = false;
        for (size_t index = 0; index < chunks; ++index) {
            if (have_[index]) continue;
            if (now - requested_[index] < kPullRetrySeconds) {
                ++pending;
            } else if (requested_[index] > kNeverRequested && requested_[index] >= lastCut_) {
                lost = true;
            }
        }
        if (lost) {
            window_ = std::max<double>(kPullWindowMin, window_ / 2);
            lastCut_ = now;
        }
        size_t window = static_cast<size_t>(window_);
        max = std::min(max, pending < window ? window - pending : 0);
        for (size_t step = 0; step < chunks && out.size() < max; ++step) {
            size_t index = (cursor_ + step) % chunks;
            if (have_[index] || now - requested_[index] < kPullRetrySeconds) continue;
            requested_[index] = now;
            out.push_back(static_cast<uint32_t>(index));
        }
        if (!out.empty()) cursor_ = (out.back() + 1) % chunks;
        return out;
    }

    bool Active() const { return transfer_ != 0; }
    bool Complete() const { return transfer_ && received_ == have_.size(); }
    bool Verified() const {
        if (!Complete()) return false;
        auto digest = Sha256::Of(bundle_.data(), bundle_.size());
        return std::memcmp(digest.data(), sha_, 32) == 0;
    }
    uint32_t Transfer() const { return transfer_; }
    size_t Window() const { return static_cast<size_t>(window_); }
    float Progress() const { return have_.empty() ? 0.f : static_cast<float>(received_) / have_.size(); }
    const std::vector<uint8_t>& Bundle() const { return bundle_; }

private:
    uint32_t transfer_ = 0;
    std::vector<uint8_t> bundle_;
    uint8_t sha_[32]{};
    std::vector<bool> have_;
    std::vector<double> requested_;
    size_t received_ = 0, cursor_ = 0;
    static constexpr double kNeverRequested = -1e9;
    // A loss halves the window once; pulls requested before the last cut do not halve it again.
    double window_ = kPullWindowStart, lastCut_ = kNeverRequested;
};

} // namespace coop::savesync
