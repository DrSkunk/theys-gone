#pragma once

#include "protocol.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace coop {

constexpr uint32_t kTutorialSyncMagic = 0x59545544; // "DUTY"
constexpr uint16_t kTutorialSyncVersion = 2;
constexpr size_t kTutorialAssetPathLength = 192;

enum TutorialKind : uint8_t {
    kTutorialClosed = 0,
    kTutorialMulti = 1,
    kTutorialSimple = 2,
};

inline bool TutorialBlocksPause(uint8_t kind) {
    return kind == kTutorialMulti;
}

#pragma pack(push, 1)
struct TutorialSyncPacket {
    uint32_t magic;
    uint16_t version;
    uint8_t kind;
    uint8_t reserved;
    uint32_t session;
    uint32_t targetSession;
    uint32_t sequence;
    char assetPath[kTutorialAssetPathLength];
};
#pragma pack(pop)

static_assert(sizeof(TutorialSyncPacket) == 212);

inline bool ValidTutorialPath(const char* path) {
    size_t length = strnlen(path, kTutorialAssetPathLength);
    if (length < 3 || length == kTutorialAssetPathLength || path[0] != '/' ||
        !std::memchr(path, '.', length))
        return false;
    for (size_t i = 0; i < length; ++i)
        if (path[i] < 0x21 || path[i] > 0x7e) return false;
    return true;
}

inline bool DecodeTutorialSync(const char* bytes, int size, TutorialSyncPacket& out) {
    if (!bytes || size != static_cast<int>(sizeof(TutorialSyncPacket))) return false;
    TutorialSyncPacket packet{};
    std::memcpy(&packet, bytes, sizeof packet);
    if (packet.magic != kTutorialSyncMagic || packet.version != kTutorialSyncVersion ||
        packet.reserved || !packet.session || !packet.targetSession || !packet.sequence)
        return false;
    if (packet.kind == kTutorialClosed) {
        if (packet.assetPath[0] != '\0') return false;
    } else if (packet.kind == kTutorialMulti || packet.kind == kTutorialSimple) {
        if (!ValidTutorialPath(packet.assetPath)) return false;
    } else {
        return false;
    }
    out = packet;
    return true;
}

} // namespace coop
