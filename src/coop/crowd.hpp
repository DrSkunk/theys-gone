#pragma once

#include "enemy.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <unordered_set>
#include <vector>

namespace coop {

constexpr uint32_t kCrowdMagic = 0x57435244; // "DRCW"
constexpr uint16_t kCrowdVersion = 1;
constexpr uint16_t kInvalidCrowdHandle = 0x7fff;
constexpr size_t kCrowdMaxMembers = 256;
constexpr size_t kCrowdMembersPerPacket = 80;
constexpr size_t kCrowdPathLength = 120;
constexpr float kCrowdPositionStep = 10.f; // cm

struct CrowdMember {
    uint16_t handle = kInvalidCrowdHandle;
    float position[3]{};
    float yaw = 0;
};

#pragma pack(push, 1)
struct CrowdHeader {
    uint32_t magic;
    uint16_t version, count;
    uint32_t session, sequence;
    float origin[3];
    uint16_t total;
    uint8_t part, parts;
    char mesh[kCrowdPathLength], animation[kCrowdPathLength];
};

struct CrowdWireMember {
    uint16_t handle;
    int16_t position[3];
    uint16_t yaw;
};
#pragma pack(pop)

static_assert(sizeof(CrowdHeader) == 272);
static_assert(sizeof(CrowdWireMember) == 10);
static_assert(sizeof(CrowdHeader) + kCrowdMembersPerPacket * sizeof(CrowdWireMember) <= 1472);

inline size_t CrowdPartCount(size_t total) {
    return std::max<size_t>(1, (total + kCrowdMembersPerPacket - 1) / kCrowdMembersPerPacket);
}

inline bool EncodeCrowd(uint32_t session, uint32_t sequence, const float origin[3],
                        const std::string& mesh, const std::string& animation, const std::vector<CrowdMember>& members,
                        std::vector<std::vector<char>>& packets) {
    packets.clear();
    if (!session || members.size() > kCrowdMaxMembers || mesh.size() >= kCrowdPathLength ||
        animation.size() >= kCrowdPathLength || !ValidObjectPath(mesh.c_str(), mesh.size() + 1, members.empty()) ||
        !ValidObjectPath(animation.c_str(), animation.size() + 1, members.empty())) return false;
    for (size_t i = 0; i < 3; ++i)
        if (!std::isfinite(origin[i]) || std::fabs(origin[i]) > 1e8f) return false;
    std::unordered_set<uint16_t> handles;
    std::vector<CrowdWireMember> encoded;
    encoded.reserve(members.size());
    for (const auto& member : members) {
        if (member.handle == kInvalidCrowdHandle || !handles.insert(member.handle).second ||
            !std::isfinite(member.yaw)) return false;
        CrowdWireMember wire{};
        wire.handle = member.handle;
        for (size_t i = 0; i < 3; ++i) {
            double coordinate = member.position[i];
            double offset = (coordinate - origin[i]) / kCrowdPositionStep;
            if (!std::isfinite(coordinate) || std::fabs(coordinate) > 1e8 ||
                offset < -32768.0 || offset > 32767.0) return false;
            wire.position[i] = static_cast<int16_t>(std::lround(offset));
        }
        double yaw = std::fmod(static_cast<double>(member.yaw), 360.0);
        if (yaw < 0) yaw += 360.0;
        wire.yaw = static_cast<uint16_t>(static_cast<uint32_t>(std::lround(yaw * 65536.0 / 360.0)) & 0xffffu);
        encoded.push_back(wire);
    }
    size_t parts = CrowdPartCount(members.size());
    for (size_t part = 0; part < parts; ++part) {
        size_t first = part * kCrowdMembersPerPacket;
        size_t count = std::min(kCrowdMembersPerPacket, members.size() - first);
        CrowdHeader header{kCrowdMagic, kCrowdVersion, static_cast<uint16_t>(count), session, sequence,
                           {origin[0], origin[1], origin[2]}, static_cast<uint16_t>(members.size()),
                           static_cast<uint8_t>(part), static_cast<uint8_t>(parts), {}, {}};
        std::memcpy(header.mesh, mesh.data(), mesh.size());
        std::memcpy(header.animation, animation.data(), animation.size());
        packets.emplace_back(sizeof header + count * sizeof(CrowdWireMember));
        std::memcpy(packets.back().data(), &header, sizeof header);
        if (count) std::memcpy(packets.back().data() + sizeof header, encoded.data() + first,
                               count * sizeof(CrowdWireMember));
    }
    return true;
}

inline bool DecodeCrowd(const char* data, int length, CrowdHeader& header, std::vector<CrowdMember>& members) {
    members.clear();
    if (!data || length < static_cast<int>(sizeof header)) return false;
    std::memcpy(&header, data, sizeof header);
    if (header.magic != kCrowdMagic || header.version != kCrowdVersion || !header.session ||
        header.total > kCrowdMaxMembers || header.parts != CrowdPartCount(header.total) ||
        header.part >= header.parts || !ValidObjectPath(header.mesh, sizeof header.mesh, header.total == 0) ||
        !ValidObjectPath(header.animation, sizeof header.animation, header.total == 0)) return false;
    size_t first = header.part * kCrowdMembersPerPacket;
    size_t count = std::min(kCrowdMembersPerPacket, static_cast<size_t>(header.total) - first);
    if (header.count != count || length != static_cast<int>(sizeof header + count * sizeof(CrowdWireMember)))
        return false;
    for (float value : header.origin)
        if (!std::isfinite(value) || std::fabs(value) > 1e8f) return false;
    std::unordered_set<uint16_t> handles;
    std::vector<CrowdMember> decoded;
    decoded.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        CrowdWireMember wire{};
        std::memcpy(&wire, data + sizeof header + i * sizeof wire, sizeof wire);
        if (wire.handle == kInvalidCrowdHandle || !handles.insert(wire.handle).second) return false;
        CrowdMember member{};
        member.handle = wire.handle;
        for (size_t axis = 0; axis < 3; ++axis) {
            double value = static_cast<double>(header.origin[axis]) + wire.position[axis] * kCrowdPositionStep;
            if (std::fabs(value) > 1e8) return false;
            member.position[axis] = static_cast<float>(value);
        }
        member.yaw = wire.yaw * (360.f / 65536.f);
        decoded.push_back(member);
    }
    members = std::move(decoded);
    return true;
}

struct CrowdSnapshot {
    std::string mesh, animation;
    uint32_t sequence = 0;
    std::vector<CrowdMember> members;
};

class CrowdAssembler {
public:
    bool Push(const char* data, int length, uint32_t session, CrowdSnapshot& completed) {
        CrowdHeader header{};
        std::vector<CrowdMember> members;
        if (!DecodeCrowd(data, length, header, members) || header.session != session || !session) return false;
        if (!started_ || (session_ != session) || NewerSequence(header.sequence, sequence_)) {
            started_ = true;
            session_ = session;
            sequence_ = header.sequence;
            total_ = header.total;
            std::copy(std::begin(header.origin), std::end(header.origin), origin_);
            mesh_ = header.mesh;
            animation_ = header.animation;
            parts_.assign(header.parts, {});
            received_.assign(header.parts, false);
            delivered_ = false;
        } else if (header.sequence != sequence_ || delivered_) {
            return false;
        }
        if (header.total != total_ || parts_.size() != header.parts ||
            !std::equal(std::begin(header.origin), std::end(header.origin), origin_) ||
            mesh_ != header.mesh || animation_ != header.animation || received_[header.part])
            return false;
        parts_[header.part] = std::move(members);
        received_[header.part] = true;
        if (std::find(received_.begin(), received_.end(), false) != received_.end()) return false;
        std::vector<CrowdMember> snapshot;
        std::unordered_set<uint16_t> handles;
        snapshot.reserve(total_);
        for (const auto& part : parts_)
            for (const auto& member : part) {
                if (!handles.insert(member.handle).second) {
                    delivered_ = true;
                    return false;
                }
                snapshot.push_back(member);
            }
        completed = {mesh_, animation_, sequence_, std::move(snapshot)};
        delivered_ = true;
        return true;
    }

    void Clear() { *this = CrowdAssembler{}; }

private:
    bool started_ = false, delivered_ = false;
    uint32_t session_ = 0, sequence_ = 0;
    uint16_t total_ = 0;
    float origin_[3]{};
    std::string mesh_, animation_;
    std::vector<std::vector<CrowdMember>> parts_;
    std::vector<bool> received_;
};

} // namespace coop
