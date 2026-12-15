#include "../src/coop/protocol.hpp"
#include "../src/coop/combat.hpp"
#include "../src/coop/ue.hpp"
#include "../src/coop/motion.hpp"
#include "../src/coop/frameclock.hpp"
#include "../src/coop/debug_commands.hpp"
#include "../src/coop/pose.hpp"
#include "../src/coop/enemy.hpp"
#include "../src/coop/crowd.hpp"
#include "../src/coop/vehicle.hpp"
#include "../src/coop/gear.hpp"
#include "../src/coop/story.hpp"
#include "../src/coop/mission_policy.hpp"
#include "../src/coop/steam_abi.hpp"
#include "../src/coop/save_policy.hpp"
#include "../src/coop/savesync.hpp"
#include "../src/coop/session.hpp"
#include "../src/coop/research.hpp"
#include "../src/coop/streaming.hpp"
#include "../src/coop/region_cache.hpp"
#include "../src/coop/menu_time.hpp"
#include "../src/coop/regroup.hpp"
#include "../src/coop/sleep.hpp"
#include "../src/coop/tutorial_sync.hpp"

#include <cassert>
#include <cstring>
#include <cstdio>
#include <limits>
#include <cstddef>
#include <string>
#include <vector>
#include <cstdlib>

coop::StatePacket MovingPacket(uint32_t milliseconds, float speed = 1000) {
    coop::StatePacket packet{};
    packet.flags = coop::kHasPawn | coop::kHasBike | coop::kInVehicle | coop::kAlive;
    packet.timeMs = milliseconds;
    packet.pos[0] = packet.bikePos[0] = milliseconds * 0.001f * speed;
    return packet;
}

void TestFrameClock() {
    using namespace coop;
    // 60 Hz frames whose plugin callback runs 0-8 ms after frame start.
    FrameClock clock;
    uint32_t seed = 12345;
    auto noise = [&seed] {
        seed = seed * 1664525u + 1013904223u;
        return (seed >> 8) % 8001 / 1e6;
    };
    double previous = 0, worstStep = 0, worstRawStep = 0, previousWall = 0;
    for (int frame = 0; frame < 600; ++frame) {
        double start = 100 + frame / 60.0, wall = start + noise();
        double now = clock.Update(wall, static_cast<float>(frame / 60.0), true);
        assert(now >= previous);
        if (frame > 60) {
            worstStep = std::max(worstStep, std::fabs(now - previous - 1 / 60.0));
            worstRawStep = std::max(worstRawStep, std::fabs(wall - previousWall - 1 / 60.0));
            assert(std::fabs(now - wall) < 0.01);
        }
        previous = now;
        previousWall = wall;
    }
    assert(worstRawStep > 0.005);
    assert(worstStep < 0.0005);
    assert(clock.Resyncs() == 0);

    // A world change resets engine time; the clock falls back to the wall clock without going backwards.
    double before = clock.Now();
    double after = clock.Update(before + 0.016, 0.5f, true);
    assert(after >= before && std::fabs(after - (before + 0.016)) < 1e-9);
    assert(clock.Fallbacks() == 1);
    assert(std::fabs(clock.Update(after + 0.016, 0.516f, true) - (after + 0.016)) < 0.002);

    // Missing engine time and long hitches use the wall clock.
    before = clock.Now();
    assert(std::fabs(clock.Update(before + 0.02, 0, false) - (before + 0.02)) < 1e-9);
    assert(std::fabs(clock.Update(before + 0.04, 9, true) - (before + 0.04)) < 1e-9);
    assert(std::fabs(clock.Update(before + 1.04, 10, true) - (before + 1.04)) < 1e-9);

    // Engine time running slower than the wall clock is resynchronized rather than drifting.
    FrameClock drifting;
    double wall = 0;
    for (int frame = 0; frame < 200; ++frame) {
        wall += 1 / 30.0;
        double now = drifting.Update(wall, static_cast<float>(frame / 60.0), true);
        assert(std::fabs(now - wall) <= 0.1 + 1e-9);
    }
    assert(drifting.Resyncs() > 0);

    // The clock never moves backwards, even if the wall clock does.
    FrameClock monotonic;
    monotonic.Update(5, 0, false);
    assert(monotonic.Update(4, 0, false) == 5);
    assert(monotonic.Update(std::numeric_limits<double>::quiet_NaN(), 0, false) == 5);
}

void TestMotionBuffer() {
    using namespace coop;
    MotionBuffer buffer;
    MotionSnapshot out{};
    assert(!buffer.Sample(0, out));
    assert(buffer.Push(MovingPacket(0), 10));
    assert(buffer.Push(MovingPacket(50), 10.1));
    assert(buffer.Push(MovingPacket(100), 10.1));
    assert(std::fabs(buffer.Latest().t - 0.1) < 1e-6);
    assert(std::fabs(buffer.BikeSpeed() - 1000) < 0.01);
    assert(buffer.Sample(10.1, out));
    assert(buffer.Sample(10.2, out));
    assert(out.pos.x > 50 && out.pos.x < 150);
    assert(std::fabs(out.pos.x - buffer.PlaybackTime() * 1000) < 0.01);
    assert(!buffer.Push(MovingPacket(90), 10.21));
    assert(!buffer.Push(MovingPacket(110), std::numeric_limits<double>::quiet_NaN()));
    assert(buffer.Push(MovingPacket(100), 10.21));
    assert(buffer.Sample(10.3, out));
    assert(out.bikePos.x > 150 && out.bikePos.x <= 250.01);
    assert(buffer.Sample(11, out));
    assert(std::fabs(out.bikePos.x - 250) < 0.01);
    assert(std::fabs(out.pos.x - 250) < 0.01);
    assert(buffer.Stats().held > 0);
    assert(buffer.Push(MovingPacket(1100), 11.01));
    assert(buffer.Sample(11.02, out));
    assert(out.pos.x > 800 && out.pos.x < 1200);

    buffer.Clear();
    auto packet = MovingPacket(0);
    packet.timeMs = 0xfffffff0u;
    assert(buffer.Push(packet, 20));
    packet.timeMs = 0x22;
    packet.pos[0] = packet.bikePos[0] = 50;
    assert(buffer.Push(packet, 20.05));
    assert(std::fabs(buffer.Latest().t - 0.05) < 1e-6);
    packet.timeMs += 50;
    packet.pos[0] = packet.bikePos[0] = 5000;
    assert(buffer.Push(packet, 20.1));
    assert(buffer.Sample(20.1, out));
    assert(out.pos.x == 5000);

    buffer.Clear();
    for (uint32_t ms : {0u, 50u, 100u}) {
        packet = MovingPacket(ms);
        packet.flags = kHasPawn | kAlive;
        packet.pos[0] = 120;
        packet.vel[0] = 1000;
        packet.actions = kAiming | kCrouched;
        packet.weaponType = kWeaponCrossbow;
        packet.shotSequence = 4;
        assert(buffer.Push(packet, 30 + ms * 0.001));
    }
    assert(buffer.Latest().actions == (kAiming | kCrouched));
    assert(buffer.Latest().weaponType == kWeaponCrossbow && buffer.Latest().shotSequence == 4);
    for (int frame = 0; frame < 60; ++frame) {
        assert(buffer.Sample(30.1 + frame / 60.0, out));
        assert(out.pos.x == 120 && out.vel.x == 0);
    }

    buffer.Clear();
    packet = MovingPacket(0);
    packet.yaw = packet.bikeRotation[1] = 179;
    assert(buffer.Push(packet, 40));
    packet = MovingPacket(100);
    packet.yaw = packet.bikeRotation[1] = -179;
    assert(buffer.Push(packet, 40.1));
    assert(buffer.Sample(40.1, out));
    assert(buffer.Sample(40.2, out));
    assert(std::fabs(out.yaw) > 170 && std::fabs(out.bikeRotation.yaw) > 170);

    buffer.Clear();
    struct Delivery { StatePacket packet; double arrival; };
    std::vector<Delivery> deliveries;
    for (uint32_t index = 0; index < 300; ++index) {
        if (index % 7 == 3) continue;
        uint32_t ms = index * 1000 / 30;
        double jitter = (index % 5) * 0.004;
        deliveries.push_back({MovingPacket(ms, 2000), 50 + ms * 0.001 + jitter});
    }
    size_t delivered = 0;
    float previous = 0;
    uint64_t checked = 0;
    for (int frame = 0; frame < 540; ++frame) {
        double now = 50 + frame / 60.0;
        while (delivered < deliveries.size() && deliveries[delivered].arrival <= now) {
            assert(buffer.Push(deliveries[delivered].packet, now));
            ++delivered;
        }
        assert(buffer.Sample(now, out));
        if (frame > 120) {
            float step = out.bikePos.x - previous;
            assert(step >= 2000.f / 60 * 0.979f && step <= 2000.f / 60 * 1.021f);
            assert(std::fabs(out.bikePos.x - buffer.PlaybackTime() * 2000) < 0.02);
            ++checked;
        }
        previous = out.bikePos.x;
    }
    assert(checked > 400);
    assert(buffer.DelaySeconds() >= 0.08 && buffer.DelaySeconds() <= 0.25);
    assert(buffer.Stats().extrapolated < 20);
}

void TestDamageChannel() {
    using namespace coop;
    StatePacket a{}, b{};
    a.session = 11; a.consent = 2; a.targetSession = 22;
    b.session = 22; b.consent = 3; b.targetSession = 11;
    a.flags = b.flags = kHasPawn | kAlive | kFriendlyFire;
    DamageChannel outgoing, incoming;
    outgoing.Configure(a.session, a.consent, b, false);
    assert(!outgoing.Queue(2, 10, 0));
    outgoing.Configure(a.session, a.consent, b, true);
    incoming.Configure(b.session, b.consent, a, true);
    assert(!outgoing.Queue(0, 10, 0));
    assert(!outgoing.Queue(2, 1001, 0));
    assert(!outgoing.Queue(2, std::numeric_limits<float>::quiet_NaN(), 0));
    assert(outgoing.Queue(2, 20, 0));
    assert(outgoing.Queue(1, 30, 0));
    outgoing.Fill(a);
    assert(a.attackId == 1 && a.targetConsent == b.consent && a.damage == 20);
    assert(incoming.Accept(a));
    ++a.seq;
    assert(!incoming.Accept(a));
    incoming.Fill(b);
    auto wrong = b;
    ++wrong.targetConsent;
    outgoing.Acknowledge(wrong);
    assert(outgoing.Pending() == 2);
    outgoing.Acknowledge(b);
    assert(outgoing.Pending() == 1);
    outgoing.Fill(a);
    assert(a.attackId == 2 && a.damage == 30);
    assert(incoming.Accept(a));
    incoming.Fill(b);
    outgoing.Acknowledge(b);
    outgoing.Fill(a);
    assert(outgoing.Pending() == 0 && a.attackKind == 0 && a.damage == 0);
    assert(outgoing.Queue(1, 30, 1));
    assert(!outgoing.Expire(4));
    assert(outgoing.Expire(4.001));
    assert(outgoing.Pending() == 0);
    assert(outgoing.Queue(2, 10, 5));
    outgoing.Fill(a);
    auto stale = a;
    ++b.consent;
    incoming.Configure(b.session, b.consent, a, true);
    assert(!incoming.Accept(stale));
    outgoing.Configure(a.session, a.consent, b, true);
    assert(outgoing.Pending() == 0);
    assert(outgoing.Queue(2, 10, 5));
    outgoing.Configure(a.session, a.consent, b, false);
    assert(outgoing.Pending() == 0 && !outgoing.Queue(2, 10, 5));
    b.flags &= ~kFriendlyFire;
    outgoing.Configure(a.session, a.consent, b, true);
    assert(!outgoing.Queue(2, 10, 5));
    b.flags |= kFriendlyFire;
    outgoing.Configure(a.session, a.consent, b, true);
    for (int i = 0; i < 64; ++i) assert(outgoing.Queue(2, 10, 5));
    assert(!outgoing.Queue(2, 10, 5));
    ++b.session;
    outgoing.Configure(a.session, a.consent, b, true);
    assert(outgoing.Pending() == 0);
}

bool Near(float a, float b, float eps) { return std::fabs(a - b) <= eps; }

bool SameRotation(const float a[4], const float b[4], float eps) {
    float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    return std::fabs(std::fabs(dot) - 1.f) <= eps;
}

void TestPose() {
    using namespace coop;
    static_assert(kPosePacketMaxBytes == 44 + 64 * 17 && kPosePacketMaxBytes <= 1200, "pose datagrams stay below the safe internet payload");
    assert(BoneHash("Spine") == BoneHash("spine") && BoneHash("spine") != BoneHash("spine1") && BoneHash("") != 0);
    assert(kRootBoneHash == BoneHash("@ROOT"));

    // Quantisation keeps translation within 0.01 cm and rotation within a tiny fraction of a degree.
    for (int i = 0; i < 2000; ++i) {
        BonePose bone;
        float pitch = static_cast<float>((i * 37) % 360 - 180), yaw = static_cast<float>((i * 53) % 360 - 180),
              roll = static_cast<float>((i * 71) % 360 - 180);
        RotatorToQuat(pitch, yaw, roll, bone.q);
        bone.t = {i * 0.317f - 300.f, 250.f - i * 0.21f, (i % 97) * 1.37f};
        BonePose decoded;
        assert(DecodeBone(EncodeBone(BoneHash("b"), bone), decoded));
        assert(SameRotation(bone.q, decoded.q, 2e-6f));
        assert(Near(decoded.t.x, bone.t.x, 0.0101f) && Near(decoded.t.y, bone.t.y, 0.0101f) && Near(decoded.t.z, bone.t.z, 0.0101f));
    }
    BonePose far;
    far.t = {5000, -5000, 0};
    BonePose clamped;
    DecodeBone(EncodeBone(1, far), clamped);
    assert(Near(clamped.t.x, 655.34f, 0.01f) && Near(clamped.t.y, -655.34f, 0.01f));

    // Rotator <-> quaternion match Unreal's conventions away from gimbal lock.
    for (float pitch : {-80.f, -30.f, 0.f, 45.f, 85.f})
        for (float yaw : {-170.f, -90.f, 0.f, 33.f, 179.f})
            for (float roll : {-120.f, 0.f, 15.f, 175.f}) {
                float q[4], p, y, r;
                RotatorToQuat(pitch, yaw, roll, q);
                QuatToRotator(q, p, y, r);
                assert(Near(p, pitch, 0.01f) && Near(std::remainder(y - yaw, 360.f), 0, 0.01f) &&
                       Near(std::remainder(r - roll, 360.f), 0, 0.01f));
            }
    {
        float q[4];
        RotatorToQuat(0, 90, 0, q);
        auto v = QuatRotate(q, {1, 0, 0});
        assert(Near(v.x, 0, 1e-5f) && Near(v.y, 1, 1e-5f) && Near(v.z, 0, 1e-5f)); // +90 yaw turns X into Y
    }

    // Parent-relative poses recompose into component space.
    BonePose parent, child;
    RotatorToQuat(10, 40, -5, parent.q);
    parent.t = {10, 20, 30};
    RotatorToQuat(-25, 5, 60, child.q);
    child.t = {-4, 50, 7};
    auto local = RelativePose(child, parent);
    auto composed = ComposePose(local, parent);
    assert(SameRotation(composed.q, child.q, 1e-5f));
    assert(Near(composed.t.x, child.t.x, 1e-3f) && Near(composed.t.y, child.t.y, 1e-3f) && Near(composed.t.z, child.t.z, 1e-3f));
    auto mid = BlendPose(parent, child, 0.5f);
    assert(Near(mid.t.x, 3, 1e-4f) && Near(mid.t.y, 35, 1e-4f));

    // A 529-bone frame splits into nine validated chunks that reassemble regardless of arrival order.
    std::vector<uint32_t> names;
    std::vector<BonePose> bones;
    for (int i = 0; i < 529; ++i) {
        names.push_back(BoneHash("bone" + std::to_string(i)));
        BonePose b;
        b.t = {static_cast<float>(i), 0, 0};
        bones.push_back(b);
    }
    auto make = [&](uint32_t timeMs, float offset, std::vector<std::vector<char>>& out) {
        PoseHeader header{};
        header.kind = kPoseBody;
        header.session = 7;
        header.timeMs = timeMs;
        header.yaw = offset;
        auto shifted = bones;
        for (auto& b : shifted) b.t.y = offset;
        out.clear();
        assert(EncodePose(header, names, shifted, [&](const char* bytes, size_t size) {
            out.emplace_back(bytes, bytes + size);
        }));
    };
    std::vector<std::vector<char>> a, b;
    make(1000, 0, a);
    make(1033, 10, b);
    assert(a.size() == 9 && a.back().size() == 44 + (529 - 8 * 64) * kPoseBoneFullBytes);
    PoseBuffer buffer;
    PosePacket packet;
    for (auto it = a.rbegin(); it != a.rend(); ++it) {
        assert(DecodePose(it->data(), static_cast<int>(it->size()), packet));
        assert(buffer.Push(packet, 1.0));
    }
    assert(!buffer.Push(packet, 1.0)); // duplicate chunk
    PoseFrame frame;
    assert(buffer.Sample(1000, frame) && frame.Complete());
    assert(FindBone(frame, names[528]) && Near(FindBone(frame, names[528])->t.x, 528, 0.02f));
    // An incomplete newer frame is never sampled.
    for (size_t i = 0; i + 1 < b.size(); ++i) {
        assert(DecodePose(b[i].data(), static_cast<int>(b[i].size()), packet));
        assert(buffer.Push(packet, 1.03));
    }
    assert(buffer.Sample(1020, frame) && Near(FindBone(frame, names[3])->t.y, 0, 0.02f));
    assert(DecodePose(b.back().data(), static_cast<int>(b.back().size()), packet));
    assert(buffer.Push(packet, 1.04));
    assert(buffer.Sample(1016.5, frame) && Near(FindBone(frame, names[3])->t.y, 5, 0.03f) && Near(frame.yaw, 5, 0.01f));
    assert(buffer.Sample(5000, frame) && Near(FindBone(frame, names[3])->t.y, 10, 0.02f));

    // Malformed packets are rejected.
    auto bad = a[0];
    assert(!DecodePose(bad.data(), static_cast<int>(bad.size()) - 1, packet));
    reinterpret_cast<PoseHeader*>(bad.data())->magic ^= 1;
    assert(!DecodePose(bad.data(), static_cast<int>(bad.size()), packet));
    bad = a[0];
    reinterpret_cast<PoseHeader*>(bad.data())->kind = kPoseEnemy; // enemies need an entity id
    assert(!DecodePose(bad.data(), static_cast<int>(bad.size()), packet));
    bad = a[0];
    reinterpret_cast<PoseHeader*>(bad.data())->chunk = 9;
    assert(!DecodePose(bad.data(), static_cast<int>(bad.size()), packet));
    bad = a[0];
    reinterpret_cast<PoseHeader*>(bad.data())->health = std::numeric_limits<float>::quiet_NaN();
    assert(!DecodePose(bad.data(), static_cast<int>(bad.size()), packet));
    bad = a[0];
    bad[sizeof(PoseHeader) + 4] = 8; // unknown bone flag
    assert(!DecodePose(bad.data(), static_cast<int>(bad.size()), packet));
    bad = a[0];
    bad[sizeof(PoseHeader) + 4] &= ~kBoneHasTranslation; // the declared bones no longer fill the datagram
    assert(!DecodePose(bad.data(), static_cast<int>(bad.size()), packet));
    std::vector<uint32_t> tooMany(kPoseBonesPerPacket * kPoseMaxChunks + 1, 1);
    std::vector<BonePose> tooManyBones(tooMany.size());
    assert(!EncodePose(PoseHeader{}, tooMany, tooManyBones, [](const char*, size_t) { assert(false); }));

    // With a tracker, unchanged translations are omitted between keyframes and restored by the receiver.
    {
        std::vector<uint32_t> hashes{BoneHash("hips"), BoneHash("spine"), BoneHash("hand")};
        std::vector<BonePose> pose(3);
        pose[0].t = {1, 2, 3};
        pose[1].t = {0, 0, 40};
        pose[2].t = {5, 0, 0};
        PoseTranslationTracker tracker;
        PoseBuffer receiver, late;
        auto send = [&](uint32_t timeMs, PoseBuffer& to, size_t& bytes) {
            PoseHeader header{};
            header.kind = kPoseBody;
            header.timeMs = timeMs;
            bytes = 0;
            assert(EncodePose(header, hashes, pose, [&](const char* data, size_t size) {
                PosePacket in;
                bytes += size;
                assert(DecodePose(data, static_cast<int>(size), in));
                assert(to.Push(in, timeMs / 1000.0));
            }, &tracker));
        };
        size_t bytes = 0;
        send(0, receiver, bytes);
        assert(bytes == 44 + 3 * kPoseBoneFullBytes); // first frame is a keyframe
        send(300, receiver, bytes);
        assert(bytes == 44 + 3 * kPoseBoneRotationBytes); // nothing moved for longer than the hold time
        pose[0].t = {10, 2, 3};
        send(350, receiver, bytes);
        assert(bytes == 44 + kPoseBoneFullBytes + 2 * kPoseBoneRotationBytes);
        send(500, receiver, bytes); // still inside the hold window: repeated in case the last datagram was lost
        assert(bytes == 44 + kPoseBoneFullBytes + 2 * kPoseBoneRotationBytes);
        send(650, receiver, bytes);
        assert(bytes == 44 + 3 * kPoseBoneRotationBytes);
        PoseFrame got;
        assert(receiver.Sample(650, got) && Near(FindBone(got, hashes[0])->t.x, 10, 0.02f) &&
               Near(FindBone(got, hashes[1])->t.z, 40, 0.02f));
        // A receiver that missed the keyframe leaves rotation-only bones alone until the next keyframe.
        send(700, late, bytes);
        assert(late.Sample(700, got) && !FindBone(got, hashes[1]));
        send(1000, late, bytes);
        assert(bytes == 44 + 3 * kPoseBoneFullBytes);
        assert(late.Sample(1000, got) && Near(FindBone(got, hashes[1])->t.z, 40, 0.02f));
    }

    // The player stream drops the face rig below the head but keeps the head, hands and fingers.
    {
        std::vector<std::string> body{"root", "hips", "spine", "neck", "Head", "face_root", "jaw", "hair_01",
                                      "r_hand", "r_index_01", "l_eye_helper", "r_thumb_01"};
        std::vector<int> parents{-1, 0, 1, 2, 3, 4, 4, 4, 2, 8, 2, 8};
        std::vector<int> expected{0, 1, 2, 3, 4, 8, 9, 11};
        assert(BodyBoneSubset(body, parents, false) == expected);
        assert(BodyBoneSubset(body, parents, true).size() == body.size());
    }
}

void TestCrowdPackets() {
    using namespace coop;
    float origin[3]{120000.f, -250000.f, 500.f};
    const std::string mesh = "/Game/Test/mesh.mesh", animation = "/Game/Test/run.run";
    std::vector<CrowdMember> members;
    for (uint16_t i = 0; i < 120; ++i)
        members.push_back({static_cast<uint16_t>(0x8000 + i),
                           {origin[0] + i * 31.f, origin[1] - i * 19.f, origin[2] + i * 3.f},
                           static_cast<float>(i * 13)});
    std::vector<std::vector<char>> packets;
    assert(EncodeCrowd(7, 42, origin, mesh, animation, members, packets));
    assert(packets.size() == 2);
    assert(packets[0].size() == sizeof(CrowdHeader) + 80 * sizeof(CrowdWireMember));
    assert(packets[1].size() == sizeof(CrowdHeader) + 40 * sizeof(CrowdWireMember));

    CrowdAssembler assembly;
    CrowdSnapshot received;
    assert(!assembly.Push(packets[1].data(), static_cast<int>(packets[1].size()), 7, received));
    assert(received.members.empty());
    assert(assembly.Push(packets[0].data(), static_cast<int>(packets[0].size()), 7, received));
    assert(received.mesh == mesh && received.animation == animation);
    assert(received.members.size() == members.size());
    for (size_t i = 0; i < members.size(); ++i) {
        assert(received.members[i].handle == members[i].handle);
        for (size_t axis = 0; axis < 3; ++axis)
            assert(std::fabs(received.members[i].position[axis] - members[i].position[axis]) <= 5.f);
        float difference = std::fabs(received.members[i].yaw - std::fmod(members[i].yaw, 360.f));
        assert(std::min(difference, 360.f - difference) < 0.01f);
    }
    assert(!assembly.Push(packets[0].data(), static_cast<int>(packets[0].size()), 7, received));
    assert(!assembly.Push(packets[0].data(), static_cast<int>(packets[0].size()), 8, received));

    assert(EncodeCrowd(7, 43, origin, mesh, animation, members, packets));
    assert(!assembly.Push(packets[0].data(), static_cast<int>(packets[0].size()), 7, received));
    assert(received.members.size() == 120);
    assert(EncodeCrowd(7, 44, origin, "", "", {}, packets));
    assert(assembly.Push(packets[0].data(), static_cast<int>(packets[0].size()), 7, received));
    assert(received.members.empty());
    assert(!assembly.Push(packets[0].data(), static_cast<int>(packets[0].size()) - 1, 7, received));

    assert(EncodeCrowd(7, 45, origin, mesh, animation, members, packets));
    auto invalid = packets[0];
    CrowdHeader header{};
    std::memcpy(&header, invalid.data(), sizeof header);
    header.parts = 1;
    std::memcpy(invalid.data(), &header, sizeof header);
    CrowdHeader decoded{};
    std::vector<CrowdMember> partial;
    assert(!DecodeCrowd(invalid.data(), static_cast<int>(invalid.size()), decoded, partial));
    invalid = packets[0];
    CrowdWireMember entry{};
    std::memcpy(&entry, invalid.data() + sizeof(CrowdHeader), sizeof entry);
    entry.handle = kInvalidCrowdHandle;
    std::memcpy(invalid.data() + sizeof(CrowdHeader), &entry, sizeof entry);
    assert(!DecodeCrowd(invalid.data(), static_cast<int>(invalid.size()), decoded, partial));
    invalid = packets[1];
    std::memcpy(&entry, packets[0].data() + sizeof(CrowdHeader), sizeof entry);
    std::memcpy(invalid.data() + sizeof(CrowdHeader), &entry, sizeof entry);
    assert(!assembly.Push(packets[0].data(), static_cast<int>(packets[0].size()), 7, received));
    assert(!assembly.Push(invalid.data(), static_cast<int>(invalid.size()), 7, received));
    assert(received.members.empty());

    members[1].handle = members[0].handle;
    assert(!EncodeCrowd(7, 46, origin, mesh, animation, members, packets) && packets.empty());
    members[1].handle = 0x8001;
    members[0].position[0] = std::numeric_limits<float>::quiet_NaN();
    assert(!EncodeCrowd(7, 46, origin, mesh, animation, members, packets));
    members[0].position[0] = origin[0] + 327680.f;
    assert(!EncodeCrowd(7, 46, origin, mesh, animation, members, packets));

    assembly.Clear();
    assert(EncodeCrowd(7, 0xffffffffu, origin, "", "", {}, packets));
    assert(assembly.Push(packets[0].data(), static_cast<int>(packets[0].size()), 7, received));
    assert(EncodeCrowd(7, 0, origin, "", "", {}, packets));
    assert(assembly.Push(packets[0].data(), static_cast<int>(packets[0].size()), 7, received));
}

void TestEnemy() {
    using namespace coop;
    // Descriptors round-trip and reject malformed paths, sizes and counts.
    EnemyInfoPacket info, decoded;
    std::vector<std::string> paths{"/Game/Characters/Freaker/Swarmer/parts_combo/swarmer_horde_c.swarmer_horde_c",
                                   "/Game/Characters/Human/hat.hat"};
    assert(EncodeEnemyInfo(3, 9, paths, info));
    const char* raw = reinterpret_cast<const char*>(&info);
    assert(DecodeEnemyInfo(raw, sizeof info, decoded) && decoded.entity == 9 && decoded.paths == 2 &&
           std::string(decoded.path[0]) == paths[0] && std::string(decoded.path[1]) == paths[1]);
    assert(!DecodeEnemyInfo(raw, sizeof info - 1, decoded));
    auto bad = info;
    bad.entity = 0;
    assert(!DecodeEnemyInfo(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    bad = info;
    bad.path[0][0] = 'G'; // not an object path
    assert(!DecodeEnemyInfo(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    bad = info;
    std::memset(bad.path[1], 'a', kEnemyPathLength); // unterminated
    assert(!DecodeEnemyInfo(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    bad = info;
    bad.path[2][0] = '/'; // data past the declared count
    assert(!DecodeEnemyInfo(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    bad = info;
    bad.path[0][5] = '\n';
    assert(!DecodeEnemyInfo(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    assert(!EncodeEnemyInfo(3, 9, {}, info));
    assert(!EncodeEnemyInfo(3, 0, paths, info));
    // Companions carry the friendly flag; unknown flags and the previous version are rejected.
    assert(EncodeEnemyInfo(3, 9, paths, info, kEnemyInfoFriendly));
    assert(DecodeEnemyInfo(raw, sizeof info, decoded) && decoded.flags == kEnemyInfoFriendly);
    bad = info;
    bad.flags = 2;
    assert(!DecodeEnemyInfo(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    bad = info;
    bad.version = 1;
    assert(!DecodeEnemyInfo(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    assert(EncodeEnemyInfo(3, 9, paths, info));
    // Companion material lists: empty slots allowed, a slot with too long a path is left empty.
    EnemyMaterialsPacket mats, matsDecoded;
    std::vector<std::string> materials{"/Game/Characters/Boozer/m/mi_boozer_head.mi_boozer_head", "",
                                       "/Game/x/" + std::string(200, 'a') + ".b"};
    assert(EncodeEnemyMaterials(3, 9, paths[0], materials, mats));
    assert(DecodeEnemyMaterials(reinterpret_cast<const char*>(&mats), sizeof mats, matsDecoded) && matsDecoded.slots == 3 &&
           ExpandObjectPath(matsDecoded.material[0]) == materials[0] && !matsDecoded.material[1][0] &&
           !matsDecoded.material[2][0]);
    // A path that names its asset after its package travels without the repeat, so long ones still fit.
    assert(CompactObjectPath("/Game/a/mi_x.mi_x") == "/Game/a/mi_x." && ExpandObjectPath("/Game/a/mi_x.") == "/Game/a/mi_x.mi_x");
    assert(CompactObjectPath("/Game/a/mi_x.other") == "/Game/a/mi_x.other" && ExpandObjectPath("/Game/a/mi_x.other") == "/Game/a/mi_x.other");
    assert(CompactObjectPath("").empty() && ExpandObjectPath("").empty() && CompactObjectPath("/Game/a.") == "/Game/a.");
    std::string longName = "mi_swarmer_buttonup_ls_horizontalstripes_03";
    std::string longPath = "/Game/Characters/Freaker/Swarmer/parts/up/materials/" + longName + "." + longName;
    assert(longPath.size() >= kEnemyMaterialPathLength);
    assert(EncodeEnemyMaterials(3, 9, paths[0], {longPath}, mats) &&
           DecodeEnemyMaterials(reinterpret_cast<const char*>(&mats), sizeof mats, matsDecoded) &&
           ExpandObjectPath(matsDecoded.material[0]) == longPath);
    assert(EncodeEnemyMaterials(3, 9, paths[0], materials, mats));
    auto badMats = mats;
    badMats.material[5][0] = '/'; // past the declared slot count
    assert(!DecodeEnemyMaterials(reinterpret_cast<const char*>(&badMats), sizeof badMats, matsDecoded));
    badMats = mats;
    badMats.mesh[0] = 0;
    assert(!DecodeEnemyMaterials(reinterpret_cast<const char*>(&badMats), sizeof badMats, matsDecoded));
    assert(!EncodeEnemyMaterials(3, 9, paths[0], {}, mats));
    // Runtime scalar parameters travel per slot; a scalar on an empty slot or with a bad name is rejected.
    // Names the sender cannot carry (unreadable entries, None) are skipped rather than failing the packet.
    std::vector<std::vector<EnemyMaterialScalar>> scalars{{{"<bad-name>", 0.f}, {"HC_ON", 0.f}, {"None", 1.f}, {"Wet", 0.5f}},
                                                          {{"X", 1.f}}};
    assert(EncodeEnemyMaterials(3, 9, paths[0], materials, mats, scalars));
    assert(DecodeEnemyMaterials(reinterpret_cast<const char*>(&mats), sizeof mats, matsDecoded) &&
           std::string(matsDecoded.scalarName[0][0]) == "HC_ON" && matsDecoded.scalarValue[0][1] == 0.5f &&
           !matsDecoded.scalarName[1][0][0]);
    badMats = mats;
    std::memcpy(badMats.scalarName[0][0], "bad name", 9);
    assert(!DecodeEnemyMaterials(reinterpret_cast<const char*>(&badMats), sizeof badMats, matsDecoded));
    // Full scalar sets: long names with spaces travel; unusable entries are skipped; the length must match.
    EnemyScalarsPacket set, setDecoded;
    std::vector<EnemyMaterialScalar> fullSet{{"LUT Index Offset", 858.f},
                                             {"Fabric 1  Randomize Pattern/Color Choice (1,2,3,4)", 0.719f},
                                             {"None", 1.f}, {std::string(64, 'x'), 1.f}, {"bad\tname", 1.f}, {"HC_ON", 0.f}};
    size_t setSize = EncodeEnemyScalars(3, 9, paths[0], 0x06, fullSet, set);
    assert(setSize == EnemyScalarsSize(3) && setSize < sizeof set);
    assert(DecodeEnemyScalars(reinterpret_cast<const char*>(&set), static_cast<int>(setSize), setDecoded) &&
           setDecoded.count == 3 && setDecoded.slotMask == 0x06 && setDecoded.entity == 9 &&
           std::string(setDecoded.entry[1].name) == fullSet[1].name && setDecoded.entry[0].value == 858.f &&
           std::string(setDecoded.entry[2].name) == "HC_ON");
    assert(!DecodeEnemyScalars(reinterpret_cast<const char*>(&set), static_cast<int>(setSize) - 1, setDecoded));
    assert(!DecodeEnemyScalars(reinterpret_cast<const char*>(&set), static_cast<int>(sizeof set), setDecoded));
    assert(!EncodeEnemyScalars(3, 9, paths[0], 0, fullSet, set) && !EncodeEnemyScalars(3, 9, paths[0], 1, {}, set));
    assert(!EncodeEnemyScalars(3, 0, paths[0], 1, fullSet, set));
    std::vector<EnemyMaterialScalar> manySet(20, {"A", 1.f});
    assert(EncodeEnemyScalars(3, 9, paths[0], 1, manySet, set) == sizeof set && set.count == kEnemyScalarSetSize);
    auto badSet = set;
    badSet.entry[2].name[0] = 0;
    assert(!DecodeEnemyScalars(reinterpret_cast<const char*>(&badSet), sizeof badSet, setDecoded));

    // Face/finger subtrees are dropped without orphaning any streamed bone.
    std::vector<std::string> names{"Align", "hips", "spine", "neck", "Head", "face_root", "face_lip_l", "jaw",
                                   "l_hand", "l_index_01", "l_index_02", "l_thumb_01", "r_leg", "r_foot", "cam01"};
    std::vector<int> parents{-1, 0, 1, 2, 3, 4, 5, 4, 2, 8, 9, 8, 1, 12, 0};
    auto subset = EnemyBoneSubset(names, parents);
    std::vector<int> expected{0, 1, 2, 3, 4, 7, 8, 12, 13};
    assert(subset == expected);
    std::vector<bool> kept(names.size());
    for (int i : subset) {
        kept[i] = true;
        assert(parents[i] < 0 || kept[parents[i]]);
    }
    // Large rigs are capped so a frame never exceeds three packets including the root.
    std::vector<std::string> many(400, "bone");
    std::vector<int> chain(400);
    for (int i = 0; i < 400; ++i) chain[i] = i - 1;
    assert(EnemyBoneSubset(many, chain).size() == kEnemyMaxBones);

    // An enemy frame carries its entity and absolute root through the pose buffer.
    PoseHeader header{};
    header.kind = kPoseEnemy;
    header.session = 3;
    header.timeMs = 500;
    header.entity = 9;
    header.root[0] = 250000.f;
    header.flags = kPoseAlive;
    std::vector<uint32_t> hashes{BoneHash("hips"), kRootBoneHash};
    std::vector<BonePose> bones(2);
    PoseBuffer buffer;
    assert(EncodePose(header, hashes, bones, [&](const char* data, size_t size) {
        PosePacket in;
        assert(DecodePose(data, static_cast<int>(size), in) && in.header.entity == 9);
        assert(buffer.Push(in, 1.0));
    }));
    PoseFrame frame;
    assert(buffer.Sample(500, frame) && frame.root[0] == 250000.f && (frame.flags & kPoseAlive) && FindBone(frame, kRootBoneHash));
}

void TestVehicle() {
    using namespace coop;
    const std::string cls = "/Game/Vehicles/Bikes/BP_bike03Boozers.BP_bike03Boozers_C";
    float at[3]{100, 200, 300}, rot[3]{0, 170, 5};
    VehiclePacket p, d;
    assert(EncodeVehicle(7, 3, 1000, at, rot, cls, kVehicleDriven, p));
    assert(DecodeVehicle(reinterpret_cast<const char*>(&p), sizeof p, d) && d.entity == 3 && d.flags == kVehicleDriven &&
           std::string(d.cls) == cls && d.position[2] == 300);
    assert(!DecodeVehicle(reinterpret_cast<const char*>(&p), sizeof p - 1, d));
    auto bad = p;
    bad.flags = 2;
    assert(!DecodeVehicle(reinterpret_cast<const char*>(&bad), sizeof bad, d));
    bad = p;
    bad.position[0] = NAN;
    assert(!DecodeVehicle(reinterpret_cast<const char*>(&bad), sizeof bad, d));
    assert(!EncodeVehicle(7, 0, 1000, at, rot, cls, 0, p));
    assert(!EncodeVehicle(7, 3, 1000, at, rot, "BP_bike03Boozers_C", 0, p));

    // Interpolation between samples; yaw takes the short way across +-180; before/after the range it holds.
    VehicleTrack track;
    VehicleTrack::Sample s;
    assert(!track.At(1000, s));
    float at2[3]{200, 200, 300}, rot2[3]{0, -170, 5};
    assert(EncodeVehicle(7, 3, 1000, at, rot, cls, 0, p));
    track.Push(p);
    assert(EncodeVehicle(7, 3, 1100, at2, rot2, cls, 0, p));
    track.Push(p);
    track.Push(p); // duplicate timestamp ignored
    assert(track.At(1050, s) && std::fabs(s.position[0] - 150) < 1e-3f && std::fabs(std::fabs(s.rotation[1]) - 180) < 1e-3f);
    assert(track.At(900, s) && s.position[0] == 100);
    assert(track.At(5000, s) && s.position[0] == 200 && s.rotation[1] == -170);
    std::puts("vehicle ok");
}

void TestGear() {
    static_assert(sizeof(coop::GearPacket) == 240, "gear wire size");
    using namespace coop;
    GearPacket packet, decoded;
    float q[4] = {0, 0, 0.7071068f, 0.7071068f}, t[3] = {1, -2, 3}, scale[3] = {1, 1, 1};
    const std::string path = "/Game/Weapons/Pistol/pistol_a.pistol_a";
    assert(EncodeGear(7, kGearSkeletal, "weapon_r", 0, path, q, t, scale, packet));
    assert(DecodeGear(reinterpret_cast<const char*>(&packet), sizeof packet, decoded));
    assert(decoded.kind == kGearSkeletal && decoded.session == 7 && !std::strcmp(decoded.socket, "weapon_r"));
    assert(path == decoded.path && decoded.t[1] == -2 && SameGear(packet, decoded));
    assert(!DecodeGear(reinterpret_cast<const char*>(&packet), sizeof packet - 1, decoded));
    // Empty hands carry no socket or path; anything else must be a rooted object path and a sane transform.
    GearPacket empty;
    assert(EncodeGear(7, kGearNone, {}, 0, {}, nullptr, nullptr, nullptr, empty) && !SameGear(empty, packet));
    auto bad = [&](auto mutate) {
        GearPacket copy = packet;
        mutate(copy);
        return !DecodeGear(reinterpret_cast<const char*>(&copy), sizeof copy, decoded);
    };
    assert(bad([](GearPacket& p) { p.kind = 3; }));
    assert(bad([](GearPacket& p) { p.socket[0] = 0; }));
    assert(bad([](GearPacket& p) { p.path[0] = 'G'; }));
    assert(bad([](GearPacket& p) { p.path[5] = ' '; }));
    assert(bad([](GearPacket& p) { std::memset(p.socket, 'a', sizeof p.socket); }));
    assert(bad([](GearPacket& p) { p.q[3] = 2; }));
    assert(bad([](GearPacket& p) { p.t[0] = std::numeric_limits<float>::quiet_NaN(); }));
    assert(bad([](GearPacket& p) { p.t[2] = 900; }));
    assert(bad([](GearPacket& p) { p.scale[1] = 0; }));
    assert(bad([](GearPacket& p) { p.kind = kGearNone; }));
    assert(!EncodeGear(7, kGearStatic, "", 0, path, q, t, scale, packet));
    // Sub-millimetre jitter is the same mount; a moved item is not.
    GearPacket jitter = decoded;
    jitter.t[0] += 0.05f;
    assert(SameGear(jitter, decoded));
    jitter.t[0] += 1;
    assert(!SameGear(jitter, decoded));
    std::puts("gear ok");
}

void TestFNameNumber() {
    // Unreal splits a trailing "_<digits>" off a name as its number plus one; the stand-ins' missing attack
    // sequences were exactly the names ending in digits (lab, 2026-11-07).
    auto split = ue::SplitFNameNumber("swm_atk_right_165");
    assert(split.base == "swm_atk_right" && split.number == 166);
    split = ue::SplitFNameNumber("Name_0");
    assert(split.base == "Name" && split.number == 1);
    for (const char* whole : {"swm_b_grapple_01_loop_105frames_swm", "Name_01", "Name", "_5", "165", "Name_", ""}) {
        split = ue::SplitFNameNumber(whole);
        assert(split.base == whole && split.number == 0);
    }
    split = ue::SplitFNameNumber("bike03Boozers_C");
    assert(split.number == 0);
}

void TestEnemyHit() {
    using namespace coop;
    // Host always streams; the guest streams while it owns a region or still keeps enemies from one.
    assert(EnemyStreamSendAllowed(true, true, false, false));
    assert(!EnemyStreamSendAllowed(true, false, true, true));
    assert(!EnemyStreamSendAllowed(false, true, false, false));
    assert(EnemyStreamSendAllowed(false, true, true, false));
    assert(EnemyStreamSendAllowed(false, true, false, true));
    assert(!EnemyStreamSendAllowed(false, false, true, true));
    assert(EnemyStreamReceiveAllowed(false, false));
    assert(EnemyStreamReceiveAllowed(false, true));
    assert(EnemyStreamReceiveAllowed(true, true));
    assert(!EnemyStreamReceiveAllowed(true, false));
    assert(PartnerProxyWanted(true, true, false, false, false));
    assert(!PartnerProxyWanted(true, false, true, false, true));
    assert(!PartnerProxyWanted(false, true, false, false, true));
    assert(!PartnerProxyWanted(false, true, true, true, true));
    assert(PartnerProxyWanted(false, true, true, false, true));
    assert(!PartnerProxyWanted(false, true, true, false, false));
    auto strike = EncodePartnerStrike(7, 1, 25);
    PartnerStrikePacket decodedStrike;
    assert(DecodePartnerStrike(reinterpret_cast<const char*>(&strike), sizeof strike, decodedStrike));
    assert(decodedStrike.session == 7 && decodedStrike.sequence == 1 && Near(decodedStrike.damage, 25, 0.001f));
    // Kept enemies stay while alive, recently engaged and within the handoff time limit.
    assert(KeepHandedEnemy(true, 10, 10, 10));
    assert(KeepHandedEnemy(true, 10, 0, 10 + kHandoffCalm - 0.1));
    assert(!KeepHandedEnemy(true, 10, 0, 10 + kHandoffCalm));
    assert(!KeepHandedEnemy(false, 10, 10, 10));
    assert(KeepHandedEnemy(true, kHandoffMax - 1, 0, kHandoffMax - 0.5));
    assert(!KeepHandedEnemy(true, kHandoffMax, 0, kHandoffMax));
    using coop::FightingAtHandoff;
    assert(FightingAtHandoff(100, 100 + kHandoffCalm, true, 100 + kHandoffCalm));
    assert(!FightingAtHandoff(100, 100 + kHandoffCalm + 1, true, 100 + kHandoffCalm + 1));
    // Stand-in rebuilt after a teleport: judged as of its last presence, within the absence limit.
    assert(FightingAtHandoff(100, 110, false, 101));
    assert(!FightingAtHandoff(100, 110, false, 108));
    assert(!FightingAtHandoff(100, 101 + coop::kHandoffAbsence + 1, false, 101));
    assert(!FightingAtHandoff(-1e9, 0, true, 0));

    static_assert(sizeof(coop::EnemyHitPacket) == 24, "enemy hit wire size");
    auto hit = coop::EncodeEnemyHit(7, 3, 11, false, 42.5f);
    coop::EnemyHitPacket decoded{};
    assert(coop::DecodeEnemyHit(reinterpret_cast<const char*>(&hit), sizeof hit, decoded));
    assert(decoded.kind == 2 && decoded.entity == 3 && decoded.sequence == 11 && decoded.damage == 42.5f);
    auto bad = hit;
    bad.damage = 5000;
    assert(!coop::DecodeEnemyHit(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    bad = hit;
    bad.entity = 0;
    assert(!coop::DecodeEnemyHit(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    bad = hit;
    bad.kind = 3;
    assert(!coop::DecodeEnemyHit(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    assert(!coop::DecodeEnemyHit(reinterpret_cast<const char*>(&hit), sizeof hit - 1, decoded));

    coop::EnemyHitDedupe dedupe;
    assert(dedupe.Accept(1, 5) && !dedupe.Accept(1, 5) && dedupe.Accept(1, 6));
    assert(dedupe.Accept(2, 5)); // a new session forgets old sequence numbers
    for (uint32_t i = 100; i < 200; ++i) assert(dedupe.Accept(2, i));
    assert(dedupe.Accept(2, 5)); // outside the 64-entry window

    // Pawn stand-ins: motion updates and events.
    coop::EnemyMotionPacket motion{};
    motion.magic = coop::kEnemyMotionMagic;
    motion.version = coop::kEnemyMotionVersion;
    motion.flags = coop::kMotionAlive | coop::kMotionRequested;
    motion.movementMode = 1;
    motion.session = 7;
    motion.entity = 3;
    motion.pos[0] = 12345;
    motion.health = 200;
    motion.state = 6;
    coop::EnemyMotionPacket motionOut{};
    auto motionData = reinterpret_cast<const char*>(&motion);
    assert(coop::DecodeEnemyMotion(motionData, sizeof motion, motionOut) && motionOut.state == 6 && motionOut.pos[0] == 12345);
    assert(!coop::DecodeEnemyMotion(motionData, sizeof motion - 1, motionOut));
    auto badMotion = motion;
    badMotion.health = std::numeric_limits<float>::quiet_NaN();
    assert(!coop::DecodeEnemyMotion(reinterpret_cast<const char*>(&badMotion), sizeof badMotion, motionOut));
    badMotion = motion;
    badMotion.deltaToDesiredRotation[2] = std::numeric_limits<float>::infinity(); // the last float field
    assert(!coop::DecodeEnemyMotion(reinterpret_cast<const char*>(&badMotion), sizeof badMotion, motionOut));
    badMotion = motion;
    badMotion.state = 64;
    assert(!coop::DecodeEnemyMotion(reinterpret_cast<const char*>(&badMotion), sizeof badMotion, motionOut));
    badMotion = motion;
    badMotion.flags = 8;
    assert(!coop::DecodeEnemyMotion(reinterpret_cast<const char*>(&badMotion), sizeof badMotion, motionOut));
    badMotion = motion;
    badMotion.movementMode = 7;
    assert(!coop::DecodeEnemyMotion(reinterpret_cast<const char*>(&badMotion), sizeof badMotion, motionOut));
    badMotion = motion;
    badMotion.reserved[1] = 1;
    assert(!coop::DecodeEnemyMotion(reinterpret_cast<const char*>(&badMotion), sizeof badMotion, motionOut));

    // Stand-ins lift the cap; poses stay limited to the nearest 16; distant stand-ins update at a third.
    assert(coop::EnemyStreamCap(false) == coop::kEnemyMaxStreamed && coop::EnemyStreamCap(true) == coop::kEnemyMaxStandIns);
    assert(coop::PoseFallbackAllowed(coop::kEnemyMaxStreamed - 1) && !coop::PoseFallbackAllowed(coop::kEnemyMaxStreamed));
    assert(coop::StandInSendEvery(-1.f) == 1 && coop::StandInSendEvery(2999.f * 2999.f) == 1);
    assert(coop::StandInSendEvery(3001.f * 3001.f) == 3);

    coop::EnemyMotionBuffer motions;
    coop::EnemyMotionPacket sampled{};
    assert(!motions.Sample(0, sampled));
    auto a = motion, b = motion, c = motion;
    a.timeMs = 1000, a.pos[0] = 0, a.yaw = 170, a.state = 0;
    b.timeMs = 1100, b.pos[0] = 100, b.yaw = -170, b.state = 5;
    c.timeMs = 1050; // older than b once b has arrived: dropped
    assert(motions.Push(a, 1.0) && motions.Push(b, 1.1) && !motions.Push(c, 1.2) && !motions.Push(b, 1.2));
    assert(motions.Sample(1050, sampled) && Near(sampled.pos[0], 50, 0.01f) && sampled.state == 5);
    assert(Near(std::remainder(sampled.yaw, 360.f), 180, 0.01f)); // across the wrap, not through 0
    assert(motions.Sample(900, sampled) && sampled.pos[0] == 0);   // before the oldest: oldest
    assert(motions.Sample(5000, sampled) && sampled.pos[0] == 100); // past the newest: held
    for (uint32_t i = 0; i < 20; ++i) {
        auto later = motion;
        later.timeMs = 2000 + i * 100;
        assert(motions.Push(later, 2.0));
    }
    assert(motions.Sample(0, sampled) && sampled.timeMs == 2000 + 12 * 100); // 8 kept

    coop::EnemyEventPacket event{}, eventOut{};
    const std::string anim = "/Game/Characters/Swarmer/swm_atk_left_230.swm_atk_left_230";
    assert(coop::EncodeEnemyEvent(7, 3, 1, coop::kEnemyEventOneShot, anim, true, event));
    assert(coop::DecodeEnemyEvent(reinterpret_cast<const char*>(&event), sizeof event, eventOut));
    assert(eventOut.flags == coop::kEnemyEventAtReceiver && anim == eventOut.path);
    assert(coop::EncodeEnemyEvent(7, 3, 2, coop::kEnemyEventDied, "", true, event) && event.flags == 0);
    assert(!coop::EncodeEnemyEvent(7, 3, 2, coop::kEnemyEventDied, anim, false, event));   // died has no path
    assert(!coop::EncodeEnemyEvent(7, 3, 2, coop::kEnemyEventClass, "", false, event));    // class needs one
    assert(!coop::EncodeEnemyEvent(7, 3, 0, coop::kEnemyEventClass, anim, false, event));  // sequence 0
    assert(!coop::EncodeEnemyEvent(7, 3, 2, coop::kEnemyEventClass, "NoSlash.X", false, event));
    assert(coop::EncodeEnemyEvent(7, 3, 2, coop::kEnemyEventClass, "/Game/A.B_C", false, event));
    auto badEvent = event;
    badEvent.flags = coop::kEnemyEventAtReceiver; // only one-shots have a target
    assert(!coop::DecodeEnemyEvent(reinterpret_cast<const char*>(&badEvent), sizeof badEvent, eventOut));
    badEvent = event;
    badEvent.path[100] = 'x'; // bytes after the terminator
    assert(!coop::DecodeEnemyEvent(reinterpret_cast<const char*>(&badEvent), sizeof badEvent, eventOut));
    badEvent = event;
    badEvent.kind = 6;
    assert(!coop::DecodeEnemyEvent(reinterpret_cast<const char*>(&badEvent), sizeof badEvent, eventOut));
    assert(coop::EncodeEnemyEvent(9, 3, 4, coop::kEnemyEventStandIn, "", false, event));
    assert(!coop::EncodeEnemyEvent(9, 3, 4, coop::kEnemyEventStandIn, anim, false, event)); // no path
    assert(coop::EncodeEnemyEvent(9, 3, 5, coop::kEnemyEventLook, "/Game/Looks/Swarmer.Swarmer", false, event));
    assert(!coop::EncodeEnemyEvent(9, 3, 5, coop::kEnemyEventLook, "", false, event)); // a look needs a path

    float start[3]{0, 0, 160}, forward[3]{1, 0, 0}, feet[3]{1000, 20, 0};
    assert(std::fabs(coop::AimDistanceToBody(start, forward, feet) - 1000) < 0.01f);
    float wide[3]{1000, 80, 0}, behind[3]{-1000, 0, 0}, low[3]{1000, 0, 400};
    assert(coop::AimDistanceToBody(start, forward, wide) < 0);
    assert(coop::AimDistanceToBody(start, forward, behind) < 0);
    assert(coop::AimDistanceToBody(start, forward, low) < 0); // aim passes under the body's feet
    float up[3]{0, 0, 1};
    assert(coop::AimDistanceToBody(start, up, feet) < 0);
}

void TestMissionPolicy() {
    assert(coop::MissionCode("OBR-MissionData") == "OBR");
    assert(coop::MissionCode("TLL2-MissionData") == "TLL2");
    assert(coop::MissionCode("DRR-drifter_run") == "DRR");
    assert(coop::MissionCode("DLC_Combat_GGA_MissionData").empty());
    assert(coop::MissionCode("").empty());
    assert(coop::MissionFlags("OBR") & coop::kMissionPillion);
    assert(coop::MissionFlags("AHB5") & coop::kMissionCapture);
    assert(coop::MissionFlags("TLL2") & coop::kMissionStealth);
    assert(coop::MissionFlags("HAT") == (coop::kMissionEscort | coop::kMissionSetPiece));
    assert(coop::MissionFlags("") == 0 && coop::MissionFlags("CLMX_Arcade_Easy") == 0 && coop::MissionFlags("OB") == 0);
    // Codes are unique and the table covers the 95 story missions of acts 2-7.
    size_t count = 0;
    for (const auto& a : coop::kMissionPolicies) {
        ++count;
        assert(!a.code.empty() && a.code.size() <= 4);
        size_t same = 0;
        for (const auto& b : coop::kMissionPolicies) same += a.code == b.code;
        assert(same == 1);
    }
    assert(count == 95);
    assert(coop::PassengerSeatOffered(true, 0));
    assert(coop::PassengerSeatOffered(true, coop::MissionFlags("HAT")));
    assert(!coop::PassengerSeatOffered(true, coop::MissionFlags("RFS2")));
    assert(!coop::PassengerSeatOffered(false, 0));
    assert(coop::ProxyAwarenessAllowed(0, false));
    assert(coop::ProxyAwarenessAllowed(coop::MissionFlags("HAT"), false));
    assert(!coop::ProxyAwarenessAllowed(coop::MissionFlags("AON1"), false));
    assert(coop::ProxyAwarenessAllowed(coop::MissionFlags("AON1"), true));
    std::puts("mission policy ok");
}

void TestStoryResyncDuringMission() {
    assert(coop::StoryResyncAllowed(0));
    assert(!coop::StoryResyncAllowed(3));
}

void TestAdoptedReloadLimit() {
    assert(coop::AdoptedReloadAllowed(0));
    assert(coop::AdoptedReloadAllowed(coop::kAdoptedReloadAttempts - 1));
    assert(!coop::AdoptedReloadAllowed(coop::kAdoptedReloadAttempts));
}

void TestStory() {
    static_assert(sizeof(coop::StoryPacket) == 32, "story wire size");
    coop::StoryHasher a, b, c;
    a.Add("Mission_A", true);
    a.Add("Mission_B", false);
    b.Add("Mission_A", true);
    b.Add("Mission_B", false);
    c.Add("Mission_A", true);
    c.Add("Mission_B", true);
    auto sa = a.Finish(2), sb = b.Finish(2), sc = c.Finish(2);
    assert(sa.valid && sa.hash == sb.hash && sa.hash != sc.hash);
    assert(sa.completed == 1 && sa.unlocked == 2 && sc.completed == 2);
    coop::StoryHasher d;
    d.Add("Mission_A", true);
    d.Add("Mission_B", false);
    assert(d.Finish(3).hash != sa.hash); // the episode counts too
    coop::StoryHasher e, f;
    e.Add("Job_A", false, 0x82, 5);
    f.Add("Job_A", false, 0x82, 6);
    assert(e.Finish(2).hash != f.Finish(2).hash); // objective progress participates in story identity
    coop::StoryHasher state0, state1, state3, same;
    for (auto* hasher : {&state0, &state1, &state3, &same}) hasher->Add("Job_A", false, 0x82, 5);
    state0.AddObjectiveState("Job_A", "IND4", 6, 0);
    state1.AddObjectiveState("Job_A", "IND4", 6, 1);
    state3.AddObjectiveState("Job_A", "IND4", 6, 3);
    same.AddObjectiveState("Job_A", "IND4", 6, 1);
    auto state0Sig = state0.Finish(2), state1Sig = state1.Finish(2), state3Sig = state3.Finish(2),
         sameSig = same.Finish(2);
    assert(state0Sig.hash != state1Sig.hash);
    assert(state1Sig.hash != state3Sig.hash);
    assert(state1Sig.hash == sameSig.hash);
    auto stateOneSaved = coop::EncodeStory(77, state1Sig, state1Sig.hash, 5, 10);
    assert(coop::StoryNeedsResync(stateOneSaved, state0Sig, 0, 0));
    assert(coop::StoryResyncMatches(state1Sig.hash, state1Sig));
    assert(!coop::StoryResyncMatches(state0Sig.hash, state1Sig));
    assert(!coop::StoryResyncMatches(state1Sig.hash, coop::StorySignature{}));
    // Walking into an ambush or encounter zone activates it; only finishing it is progress.
    coop::StoryHasher idle, entered, finished;
    idle.Add("CA_AZ_03-JobData", false, 1, 0);
    entered.Add("CA_AZ_03-JobData", false, 0x82, 2);
    entered.AddObjectiveState("CA_AZ_03-JobData", "CA_AZ_03_0A", 1, 1);
    finished.Add("CA_AZ_03-JobData", true, 4, 2);
    assert(idle.Finish(2).hash == entered.Finish(2).hash);
    coop::StoryHasher idleAgain;
    idleAgain.Add("CA_AZ_03-JobData", false, 1, 0);
    assert(idleAgain.Finish(2).hash != finished.Finish(2).hash);
    for (auto name : {"BZ_NJ_01-JobData", "IZ_CrazyWillies-JobData", "NERO_Cascade_HorseLake-JobData",
                      "HordeB045-JobData", "BE_AZ_01-JobData"})
        assert(coop::IsWorldActivityJob(name));
    for (auto name : {"IND-JobData", "PBC2-JobData", "CC_CJ_BJ_01-JobData", "WI_SR_01-JobData"})
        assert(!coop::IsWorldActivityJob(name));

    auto packet = coop::EncodeStory(77, sc, sa.hash, 4, 8);
    coop::StoryPacket decoded;
    assert(coop::DecodeStory(reinterpret_cast<const char*>(&packet), sizeof packet, decoded));
    assert(decoded.session == 77 && decoded.savedSignature == sa.hash && decoded.liveSignature == sc.hash);
    assert(decoded.saveSerial == 4 && decoded.completed == 2 && decoded.unlocked == 2 && decoded.episode == 2 &&
           decoded.sequence == 8);
    assert(!coop::DecodeStory(reinterpret_cast<const char*>(&packet), sizeof packet - 1, decoded));
    auto bad = packet;
    bad.session = 0;
    assert(!coop::DecodeStory(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    bad = packet;
    bad.completed = 3;
    assert(!coop::DecodeStory(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    bad = packet;
    bad.version = 1;
    assert(!coop::DecodeStory(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    bad = packet;
    bad.version = 2;
    assert(!coop::DecodeStory(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    bad = packet;
    bad.sequence = 0;
    assert(!coop::DecodeStory(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    assert(coop::StorySequenceIsNewer(8, 7));
    assert(!coop::StorySequenceIsNewer(7, 8));
    assert(!coop::StorySequenceIsNewer(8, 8));
    assert(coop::StorySequenceIsNewer(1, UINT32_MAX)); // wraparound
    assert(!coop::StorySequenceIsNewer(0x80000000u, 0)); // half-range is ambiguous
    auto newer = packet;
    newer.sequence = 9;
    assert(coop::StoryPacketIsNewer(newer, packet));
    assert(!coop::StoryPacketIsNewer(packet, packet)); // duplicate
    auto restarted = packet;
    restarted.session = 78;
    restarted.sequence = 1;
    assert(coop::StoryPacketIsNewer(restarted, packet)); // new host session resets its sequence

    // The guest reloads only for host progress it does not already have, once per host progress.
    assert(!coop::StoryNeedsResync(decoded, sa, 0, 0));        // host saved what we play
    auto unsaved = coop::EncodeStory(77, sc, 0, 0, 9);
    assert(!coop::StoryNeedsResync(unsaved, sc, 0, 0));        // host has not saved this session
    auto ahead = coop::EncodeStory(77, sc, sc.hash, 5, 10);
    assert(coop::StoryNeedsResync(ahead, sa, 0, 0));
    assert(!coop::StoryNeedsResync(ahead, sa, sc.hash, 0));    // already verified it
    assert(!coop::StoryNeedsResync(ahead, sa, 0, sc.hash));    // already downloading it
    assert(!coop::StoryNeedsResync(ahead, coop::StorySignature{}, 0, 0)); // our progress unknown
    assert(!coop::StoryResyncMatches(0, sc));                   // no expected signature
    std::puts("story ok");
}

void TestObjectiveText() {
    using namespace coop;
    auto packet = EncodeObjectiveText(77, 3, "Don't Get Caught", "Follow Skizzo");
    ObjectiveTextPacket decoded{};
    assert(DecodeObjectiveText(reinterpret_cast<const char*>(&packet), sizeof packet, decoded));
    assert(decoded.session == 77 && decoded.sequence == 3);
    assert(std::string(decoded.title) == "Don't Get Caught" && std::string(decoded.text) == "Follow Skizzo");
    assert(!DecodeObjectiveText(reinterpret_cast<const char*>(&packet), sizeof packet - 1, decoded));
    // An empty text is valid: the host tracks nothing.
    auto none = EncodeObjectiveText(77, 4, "", "");
    assert(DecodeObjectiveText(reinterpret_cast<const char*>(&none), sizeof none, decoded) && !decoded.text[0]);
    assert(EncodeObjectiveText(0, 4, "a", "b").magic == 0 && EncodeObjectiveText(77, 0, "a", "b").magic == 0);
    assert(EncodeObjectiveText(77, 5, "a", "line\nbreak").magic == 0); // control characters are refused
    // Long text is cut between characters, never inside one.
    std::string wide;
    for (int i = 0; i < 120; ++i) wide += "\xC3\xA9"; // 240 bytes of two-byte characters
    auto cut = EncodeObjectiveText(77, 6, "t", wide);
    assert(cut.magic == kObjectiveTextMagic && std::strlen(cut.text) == 190);
    assert(FitUtf8("abc", 8) == "abc" && FitUtf8("abcdefgh", 4) == "abc");
    auto bad = packet;
    bad.reserved = 1;
    assert(!DecodeObjectiveText(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    bad = packet;
    std::memset(bad.text, 'x', sizeof bad.text); // no terminator
    assert(!DecodeObjectiveText(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    std::puts("objective text ok");
}

void TestCutscene() {
    using namespace coop;
    auto packet = EncodeCutscene(77, 2, true, 56, "PBC2_Intro");
    CutscenePacket decoded{};
    assert(DecodeCutscene(reinterpret_cast<const char*>(&packet), sizeof packet, decoded));
    assert(decoded.active == 1 && decoded.mission == 56 && std::string(decoded.name) == "PBC2_Intro");
    auto ended = EncodeCutscene(77, 3, false, 56, "");
    assert(DecodeCutscene(reinterpret_cast<const char*>(&ended), sizeof ended, decoded) && !decoded.active);
    assert(EncodeCutscene(77, 4, true, 56, "").magic == 0);       // an active cutscene needs a name
    assert(EncodeCutscene(77, 4, false, 56, "X").magic == 0);     // an ended one has none
    assert(EncodeCutscene(77, 4, true, 56, "bad name").magic == 0);
    assert(EncodeCutscene(0, 4, true, 56, "X").magic == 0);
    assert(!DecodeCutscene(reinterpret_cast<const char*>(&packet), sizeof packet - 1, decoded));
    auto bad = packet;
    bad.active = 2;
    assert(!DecodeCutscene(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    std::puts("cutscene ok");
}

void TestObjectiveProgress() {
    using namespace coop;
    auto packet = EncodeObjectiveProgress(77, 8, "IND-JobData", "IND3", 2);
    ObjectiveProgressPacket decoded{};
    assert(DecodeObjectiveProgress(reinterpret_cast<const char*>(&packet), sizeof packet, decoded));
    assert(decoded.session == 77 && decoded.sequence == 8 && decoded.state == 2);
    assert(std::string(decoded.jobName) == "IND-JobData" && std::string(decoded.objectiveId) == "IND3");
    assert(!DecodeObjectiveProgress(reinterpret_cast<const char*>(&packet), sizeof packet - 1, decoded));
    assert(EncodeObjectiveProgress(77, 8, "IND-JobData", "IND4", 1).magic == 0);

    auto bad = packet;
    bad.version = 0;
    assert(!DecodeObjectiveProgress(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    bad = packet;
    bad.flags = 1;
    assert(!DecodeObjectiveProgress(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    bad = packet;
    bad.state = 1;
    assert(!DecodeObjectiveProgress(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    bad = packet;
    bad.sequence = 0;
    assert(!DecodeObjectiveProgress(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    bad = packet;
    std::memset(bad.objectiveId, 'A', sizeof bad.objectiveId);
    assert(!DecodeObjectiveProgress(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    bad = packet;
    bad.objectiveId[0] = '/';
    assert(!DecodeObjectiveProgress(reinterpret_cast<const char*>(&bad), sizeof bad, decoded));
    auto empty = EncodeObjectiveProgress(77, 8, "", "IND3", 2);
    assert(!DecodeObjectiveProgress(reinterpret_cast<const char*>(&empty), sizeof empty, decoded));

    // The guest's receive path compares objective sequences with wraparound.
    assert(StorySequenceIsNewer(1, UINT32_MAX));
    assert(!StorySequenceIsNewer(UINT32_MAX, 1));
}

void TestSteamAbi() {
    using coop::steam::ParseConnectLobby;
    // Layout checks live in steam_abi.hpp as static_asserts; this exercises the invite parser.
    assert(ParseConnectLobby("DaysGone.exe +connect_lobby 109775241234567890") == 109775241234567890ull);
    assert(ParseConnectLobby("\"C:\\Games\\DaysGone.exe\" -dx11 +connect_lobby\t42 -windowed") == 42);
    assert(ParseConnectLobby("+connect_lobby 7\"") == 7);
    assert(!ParseConnectLobby("DaysGone.exe"));
    assert(!ParseConnectLobby("+connect_lobby"));
    assert(!ParseConnectLobby("+connect_lobby "));
    assert(!ParseConnectLobby("+connect_lobbyx 12"));
    assert(!ParseConnectLobby("+connect_lobby 12abc"));
    assert(!ParseConnectLobby("+connect_lobby -5"));
    assert(!ParseConnectLobby("+connect_lobby 18446744073709551616"));
    assert(ParseConnectLobby("+connect_lobby 18446744073709551615") == 18446744073709551615ull);
    assert(coop::steam::GameAppId(0x010000000013379Cull) == coop::steam::kDaysGoneAppId);
    using coop::steam::SteamApp;
    SteamApp app = SteamApp::DaysGone;
    assert(coop::steam::ParseSteamApp("spacewar", app) && app == SteamApp::Spacewar);
    assert(coop::steam::ParseSteamApp("DaysGone", app) && app == SteamApp::DaysGone);
    assert(coop::steam::ParseSteamApp("SPACEWAR", app) && app == SteamApp::Spacewar);
    for (auto text : {"", "480", "space war", "spacewar ", "daysgone2", "steam"}) {
        SteamApp unchanged = SteamApp::Spacewar;
        assert(!coop::steam::ParseSteamApp(text, unchanged) && unchanged == SteamApp::Spacewar);
    }
    assert(coop::steam::AppId(SteamApp::DaysGone) == 1259420 && coop::steam::AppId(SteamApp::Spacewar) == 480);
    assert(std::string(coop::steam::SteamAppName(SteamApp::Spacewar)) == "spacewar");
    assert(std::string(coop::steam::SteamAppName(SteamApp::DaysGone)) == "daysgone");
    std::puts("steam abi ok");
}

void TestSavePolicy() {
    using namespace coop::savepolicy;
    const std::wstring base = L"C:\\users\\steamuser\\AppData\\Local\\BendGame\\Saved\\7656\\SaveGames";
    assert(SaveGamesRelative(base + L"\\autosave04.sav") == std::wstring(L"autosave04.sav"));
    assert(SaveGamesRelative(L"c:/USERS/x/BendGame/SAVED/7656/savegames/sub/profile.sav") == std::wstring(L"sub\\profile.sav"));
    assert(SaveGamesRelative(base) == std::wstring());
    assert(SaveGamesRelative(base + L"\\") == std::wstring());
    assert(!SaveGamesRelative(L"C:\\BendGame\\Saved\\Config\\WindowsNoEditor\\Engine.ini"));
    assert(!SaveGamesRelative(L"C:\\BendGame\\Saved\\SaveGamesBackup\\a.sav"));
    assert(!SaveGamesRelative(L"C:\\Games\\SaveGames\\a.sav"));
    assert(SafeRelative(L"autosave01.sav") && SafeRelative(L"") && SafeRelative(L"a\\..b"));
    assert(!SafeRelative(L"..\\x.sav") && !SafeRelative(L"a\\..\\..\\x") && !SafeRelative(L"\\x") && !SafeRelative(L"C:x"));
    assert(SandboxPath(L"D:\\sbx", L"a.sav") == L"D:\\sbx\\a.sav" && SandboxPath(L"D:\\sbx", L"") == L"D:\\sbx");
    assert(!IsWriteOpen(0x80000000u, kOpenExisting));  // GENERIC_READ
    assert(IsWriteOpen(0x80000000u, kOpenAlways));
    assert(IsWriteOpen(kGenericWrite, kOpenExisting) && IsWriteOpen(kDelete, kOpenExisting));
    assert(IsWriteOpen(kWriteAttributes, kOpenExisting) && IsWriteOpen(kAppendData, kOpenAlways));
    assert(IsWriteOpen(0x80000000u, kCreateAlways) && IsWriteOpen(0x80000000u, kTruncateExisting));
    assert(NeedsCopyOnWrite(kOpenExisting) && NeedsCopyOnWrite(kOpenAlways));
    assert(!NeedsCopyOnWrite(kCreateAlways) && !NeedsCopyOnWrite(kTruncateExisting) && !NeedsCopyOnWrite(kCreateNew));
    assert(GuestMustLeaveUnprotected(true, true, false));
    assert(!GuestMustLeaveUnprotected(true, true, true));
    assert(!GuestMustLeaveUnprotected(false, true, false));  // HostSave=0: separate saves, no sandbox
    assert(!GuestMustLeaveUnprotected(true, false, false));  // host or solo
    std::puts("save policy ok");
}

std::string Hex(const coop::Sha256::Digest& digest) {
    std::string out;
    char buffer[3];
    for (auto byte : digest) {
        std::snprintf(buffer, sizeof buffer, "%02x", byte);
        out += buffer;
    }
    return out;
}

void TestSaveSync() {
    using namespace coop::savesync;
    assert(Hex(coop::Sha256::Of("", 0)) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    assert(Hex(coop::Sha256::Of("abc", 3)) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    std::string longer = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    assert(Hex(coop::Sha256::Of(longer.data(), longer.size())) ==
           "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    coop::Sha256 split;
    std::string million(1000000, 'a');
    for (size_t i = 0; i < million.size(); i += 777) split.Update(million.data() + i, std::min<size_t>(777, million.size() - i));
    assert(Hex(split.Finish()) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");

    for (auto name : {"autosave01.sav", "profile.sav", "slot-1_A.SAV", "console.sav", "com10.sav", "nul_.sav"}) assert(ValidName(name));
    for (auto name : {"", ".sav", "..\\x.sav", "a/b.sav", "a\\b.sav", ".hidden.sav", "x.txt", "a..sav", "C:x.sav",
                      "abcdefghijklmnopqrstuvwxyz12.sav", "nul.sav", "CON.sav", "com1.sav", "Lpt9.x.sav", "aux.backup.sav"})
        assert(!ValidName(name));

    std::vector<File> files{{"profile.sav", std::vector<uint8_t>(10114, 7)}, {"autosave01.sav", {}},
                            {"checkpoint.sav", std::vector<uint8_t>(3000)}};
    for (size_t i = 0; i < files[2].data.size(); ++i) files[2].data[i] = static_cast<uint8_t>(i * 31);
    auto bundle = BuildBundle(files);
    assert(!bundle.empty());
    std::vector<File> parsed;
    assert(ParseBundle(bundle, parsed) && parsed.size() == 3);
    for (size_t i = 0; i < files.size(); ++i) assert(parsed[i].name == files[i].name && parsed[i].data == files[i].data);
    auto tampered = bundle;
    tampered.back() ^= 1;
    assert(!ParseBundle(tampered, parsed) && parsed.empty());
    auto truncated = bundle;
    truncated.pop_back();
    assert(!ParseBundle(truncated, parsed));
    auto extended = bundle;
    extended.push_back(0);
    assert(!ParseBundle(extended, parsed));
    assert(BuildBundle({}).empty() && BuildBundle({{"../x.sav", {1}}}).empty());
    assert(BuildBundle({{"a.sav", {1}}, {"A.SAV", {2}}}).size() > 0);
    assert(!ParseBundle(BuildBundle({{"a.sav", {1}}, {"A.SAV", {2}}}), parsed)); // case-insensitive duplicate

    // Same bytes as tools/test_fake_peer.py BUNDLE_DIGEST, so the Python test peer stays compatible.
    auto shared = BuildBundle({{"profile.sav", {1, 2, 3}}, {"autosave01.sav", {}}});
    assert(shared.size() == 143 && Hex(coop::Sha256::Of(shared.data(), shared.size())) ==
                                       "0f03dc917d9011dc65edf488090f15183862dceb586457648ad1c0453a017163");

    auto digest = coop::Sha256::Of(bundle.data(), bundle.size());
    Receiver receiver;
    assert(!receiver.Offer(0, 10, digest.data()) && !receiver.Offer(5, 0, digest.data()));
    assert(!receiver.Offer(5, kMaxBundleBytes + 1, digest.data()));
    assert(receiver.Offer(9, static_cast<uint32_t>(bundle.size()), digest.data()));
    uint32_t chunks = ChunkCount(static_cast<uint32_t>(bundle.size()));
    assert(chunks == (bundle.size() + kChunkBytes - 1) / kChunkBytes);
    double now = 0;
    int rounds = 0, sent = 0;
    while (!receiver.Complete() && rounds < 1000) {
        for (uint32_t index : receiver.NextPull(now, 4)) {
            if (++sent % 3 == 0) continue; // drop every third chunk
            size_t offset = index * kChunkBytes, size = std::min(kChunkBytes, bundle.size() - offset);
            assert(receiver.Chunk(9, index, bundle.data() + offset, size));
            assert(!receiver.Chunk(9, index, bundle.data() + offset, size));
        }
        now += 0.1;
        ++rounds;
    }
    assert(receiver.Complete() && receiver.Verified() && receiver.Bundle() == bundle);
    assert(receiver.NextPull(now, 4).empty());
    assert(receiver.Offer(9, static_cast<uint32_t>(bundle.size()), digest.data()) && receiver.Complete());
    {
        std::vector<uint8_t> large(kChunkBytes * kPullWindowMax * kPullWindowMax, 7);
        auto sha = coop::Sha256::Of(large.data(), large.size());
        Receiver windowed;
        assert(windowed.Offer(4, static_cast<uint32_t>(large.size()), sha.data()));
        size_t requested = 0;
        for (int tick = 0; tick < 10; ++tick) requested += windowed.NextPull(0, 24).size();
        assert(requested == kPullWindowStart); // nothing arrives: the window stays full until the retry window passes
        assert(windowed.NextPull(0, 24).empty());
        assert(windowed.Chunk(4, 0, large.data(), kChunkBytes));
        assert(windowed.NextPull(0, 24).size() == 1); // each arrival frees one slot
        // Unanswered pulls halve the window once, and are retried within the smaller window.
        assert(windowed.NextPull(kPullRetrySeconds, 200).size() == kPullWindowStart / 2);
        assert(windowed.Window() == kPullWindowStart / 2);
        // Expired pulls from before the cut, not yet retried, do not halve it again.
        assert(windowed.NextPull(kPullRetrySeconds + 0.1, 200).empty() && windowed.Window() == kPullWindowStart / 2);
        // Arrivals grow it by about one chunk per window.
        for (uint32_t index = 1; index <= kPullWindowStart; ++index)
            assert(windowed.Chunk(4, index, large.data() + index * kChunkBytes, kChunkBytes));
        assert(windowed.Window() == kPullWindowStart / 2 + 1);
        // Retries that go unanswered again keep halving it, down to the floor.
        for (int round = 0; round < 40; ++round) windowed.NextPull(kPullRetrySeconds * (3 + round), 200);
        assert(windowed.Window() == kPullWindowMin);
        for (uint32_t index = kPullWindowStart + 1; index < large.size() / kChunkBytes; ++index)
            windowed.Chunk(4, index, large.data() + index * kChunkBytes, kChunkBytes);
        assert(windowed.Window() == kPullWindowMax);
    }
    Receiver wrong;
    assert(wrong.Offer(3, static_cast<uint32_t>(bundle.size()), digest.data()));
    assert(!wrong.Chunk(4, 0, bundle.data(), kChunkBytes));
    assert(!wrong.Chunk(3, 0, bundle.data(), kChunkBytes - 1));
    assert(!wrong.Chunk(3, chunks, bundle.data(), 1));
    for (uint32_t index = 0; index < chunks; ++index) {
        size_t offset = index * kChunkBytes, size = std::min(kChunkBytes, bundle.size() - offset);
        std::vector<uint8_t> piece(bundle.begin() + offset, bundle.begin() + offset + size);
        if (index == 1) piece[0] ^= 0xff;
        assert(wrong.Chunk(3, index, piece.data(), piece.size()));
    }
    assert(wrong.Complete() && !wrong.Verified());

    Header header = MakeHeader(kRequest, 77, 0), decoded{};
    assert(DecodeHeader(reinterpret_cast<const char*>(&header), sizeof header, decoded) && decoded.session == 77);
    header = MakeHeader(kOffer, 77, 0);
    assert(!DecodeHeader(reinterpret_cast<const char*>(&header), sizeof header, decoded));
    header = MakeHeader(kChunk, 0, 5);
    assert(!DecodeHeader(reinterpret_cast<const char*>(&header), sizeof header, decoded));
    header = MakeHeader(static_cast<Type>(9), 1, 5);
    assert(!DecodeHeader(reinterpret_cast<const char*>(&header), sizeof header, decoded));
    assert(!DecodeHeader(reinterpret_cast<const char*>(&header), sizeof header - 1, decoded));

    // During a story mission the host keeps serving and announcing its open-world snapshot, even after the
    // mission-start save made it stale; without one it shares the mission save.
    SnapshotState openWorld{true, true, true, 500};
    assert(HostServe(openWorld, true, false) == Serve::offer);
    assert(HostServe(openWorld, false, false) == Serve::build);
    assert(HostServe(openWorld, false, true) == Serve::wait);
    assert(PublishedSignature(openWorld, 0x1111, 0x2222, true) == 0x1111);
    assert(PublishedSignature(openWorld, 0x1111, 0x2222, false) == 0x2222);
    SnapshotState missionSave{true, false, false, 5};
    assert(HostServe(missionSave, true, false) == Serve::offer);
    assert(HostServe({true, false, false, 60}, true, false) == Serve::build);
    assert(PublishedSignature(missionSave, 0x1111, 0x2222, true) == 0x2222);
    assert(HostServe({}, true, false) == Serve::build);

    // Prebuilt in the open world only, once the save has settled, and again after each save there.
    assert(HostPrebuild({}, true, true, false, false, false, 5));
    assert(!HostPrebuild({}, true, true, false, false, false, 1));
    assert(!HostPrebuild({}, true, true, false, true, false, 5));
    assert(!HostPrebuild({}, true, true, true, false, false, 5));
    assert(!HostPrebuild({}, false, true, false, false, false, 5));
    assert(!HostPrebuild({}, true, true, false, false, true, 5));
    assert(!HostPrebuild({true, true, false, 900}, true, true, false, false, false, 900));
    assert(HostPrebuild({true, true, true, 900}, true, true, false, false, false, 5));
    assert(HostPrebuild(missionSave, true, true, false, false, false, 5));
    std::puts("save sync ok");
}

void TestSession() {
    using namespace coop::session;
    assert(NextJoinWarning(false, true, false, true));
    assert(NextJoinWarning(true, false, false, false));
    assert(!NextJoinWarning(true, true, false, false));
    assert(!NextJoinWarning(true, false, true, false));
    assert(!NextJoinWarning(false, false, true, true));
    EventLog log;
    log.Add("");
    assert(log.Serial() == 0);
    for (int i = 0; i < 40; ++i) log.Add("event " + std::to_string(i));
    assert(log.Serial() == 40);
    auto last = log.Last(2);
    assert(last.size() == 2 && last[0] == "event 38" && last[1] == "event 39");
    assert(log.Last(100).size() == EventLog::kCapacity);
    auto since = log.Since(37);
    assert(since.size() == 3 && since[0].serial == 38 && since[2].text == "event 39");
    assert(log.Since(40).empty());

    Visibility v = Visibility::Private;
    assert(SteamLobbyType(Visibility::Private) == 0 && SteamLobbyType(Visibility::Friends) == 1 &&
           SteamLobbyType(Visibility::Public) == 2);
    assert(NextVisibility(Visibility::Private) == Visibility::Friends);
    assert(NextVisibility(Visibility::Friends) == Visibility::Public);
    assert(NextVisibility(Visibility::Public) == Visibility::Private);
    assert(ParseVisibility("PUBLIC", v) && v == Visibility::Public);
    assert(ParseVisibility("friends", v) && v == Visibility::Friends);
    assert(ParseVisibility("invite", v) && v == Visibility::Private);
    assert(!ParseVisibility("everyone", v) && v == Visibility::Private);

    // Drop-in CO-OP menu. Title, no Steam: LAN only.
    auto actions = [](const std::vector<Row>& rows) {
        std::vector<Action> out;
        for (const auto& row : rows) out.push_back(row.action);
        return out;
    };
    using A = Action;
    View view;
    assert(actions(BuildRows(Page::Root, view)) ==
           (std::vector<A>{A::BrowseJoin, A::HostLan, A::OpenSettings, A::Back}));
    // Title with Steam: join or set who can join; hosting starts with gameplay.
    view.steamAvailable = true;
    auto root = BuildRows(Page::Root, view);
    assert(actions(root) == (std::vector<A>{A::BrowseJoin, A::CycleVisibility, A::OpenSettings, A::Back}));
    assert(root[1].label == "WHO CAN JOIN: FRIENDS");
    assert(SessionStatus(Page::Root, view) == "Load your game to host, or join a friend");
    // In gameplay before the own lobby exists.
    view.inGame = true;
    assert(SessionStatus(Page::Root, view) == "Starting your session...");
    // While the guest save sandbox is still active after playing on a host's save: no hosting.
    view.canHost = false;
    assert(SessionStatus(Page::Root, view) == "Return to the main menu to play your own save");
    assert(actions(BuildRows(Page::Root, view)) == (std::vector<A>{A::BrowseJoin, A::OpenSettings, A::Back}));
    view.inGame = false;
    assert(SessionStatus(Page::Root, view) == "Return to the main menu to play your own save");
    view.inGame = true;
    view.canHost = true;
    // Own lobby, nobody joined: invite, join someone else, or change who can join. Nothing to end.
    view.kind = Kind::Steam;
    view.visibility = Visibility::Friends;
    root = BuildRows(Page::Root, view);
    assert(actions(root) ==
           (std::vector<A>{A::Invite, A::BrowseJoin, A::CycleVisibility, A::OpenSettings, A::Back}));
    assert(root[2].label == "WHO CAN JOIN: FRIENDS");
    assert(SessionStatus(Page::Root, view) == "Hosting - waiting for a friend");
    view.busy = true;
    assert(actions(BuildRows(Page::Root, view)) ==
           (std::vector<A>{A::BrowseJoin, A::CycleVisibility, A::OpenSettings, A::Back}));
    view.busy = false;
    // A public search is not a lobby request: INVITE stays.
    view.searching = true;
    assert(BuildRows(Page::Root, view)[0].action == A::Invite);
    assert(SessionStatus(Page::Root, view) == "Hosting - waiting for a friend");
    view.searching = false;
    // A partner joined.
    view.connected = true;
    view.partner = "Boozer";
    root = BuildRows(Page::Root, view);
    assert(actions(root) ==
           (std::vector<A>{A::Teleport, A::CycleVisibility, A::Leave, A::OpenSettings, A::Back}));
    assert(root[2].label == "END SESSION");
    assert(SessionStatus(Page::Root, view) == "Playing with Boozer");
    // Back on the title menu with the lobby: START GAME continues the save.
    view.inGame = false;
    assert(BuildRows(Page::Root, view)[0].action == A::Start);
    // Guest in someone's game.
    view.inGame = true;
    view.host = false;
    root = BuildRows(Page::Root, view);
    assert(actions(root) == (std::vector<A>{A::Teleport, A::Leave, A::OpenSettings, A::Back}));
    assert(root[1].label == "LEAVE SESSION");
    view.connected = false;
    view.busy = true;
    assert(SessionStatus(Page::Root, view) == "Joining...");
    assert(actions(BuildRows(Page::Root, view)) == (std::vector<A>{A::Leave, A::OpenSettings, A::Back}));
    // Guest on the title menu: START GAME only once the host's save is ready (fallback for the automatic start).
    view.inGame = false;
    view.busy = false;
    view.startReady = false;
    assert(actions(BuildRows(Page::Root, view)) == (std::vector<A>{A::Leave, A::OpenSettings, A::Back}));
    view.startReady = true;
    assert(actions(BuildRows(Page::Root, view)) == (std::vector<A>{A::Start, A::Leave, A::OpenSettings, A::Back}));
    assert(SessionStatus(Page::Root, view) == "Connecting to the host...");
    // LAN.
    view = {};
    view.kind = Kind::LanHost;
    view.inGame = true;
    assert(actions(BuildRows(Page::Root, view)) ==
           (std::vector<A>{A::BrowseJoin, A::Leave, A::OpenSettings, A::Back}));
    assert(SessionStatus(Page::Root, view) == "Hosting on LAN - waiting for a friend");
    view.kind = Kind::LanJoin;
    view.host = false;
    assert(actions(BuildRows(Page::Root, view)) == (std::vector<A>{A::Leave, A::OpenSettings, A::Back}));

    // JOIN GAME lists Steam friends, then LAN hosts, with FIND PUBLIC GAMES kept on a full list.
    View join;
    join.steamAvailable = true;
    assert(actions(BuildRows(Page::Join, join)) == (std::vector<A>{A::BrowsePublic, A::Back}));
    assert(SessionStatus(Page::Join, join) == "No games found. Ask a friend to invite you.");
    join.friends = {"boozer"};
    join.lanHosts = {"Deck (192.168.1.5)"};
    auto list = BuildRows(Page::Join, join);
    assert(list.size() == 4 && list[0].label == "BOOZER" && list[0].action == A::JoinFriend &&
           list[1].label == "DECK (192.168.1.5)" && list[1].action == A::JoinLan && list[1].index == 0);
    for (int i = 0; i < 12; ++i) join.friends.push_back("friend" + std::to_string(i));
    list = BuildRows(Page::Join, join);
    assert(list.size() == kMaxListEntries + 1 && list[5].action == A::JoinFriend &&
           list[6].action == A::BrowsePublic && list[7].action == A::Back);
    join.steamAvailable = false;
    join.friends.clear();
    assert(actions(BuildRows(Page::Join, join)) == (std::vector<A>{A::JoinLan, A::Back}));
    View pub;
    pub.searching = true;
    assert(SessionStatus(Page::Public, pub) == "Searching...");
    pub.searching = false;
    pub.busy = true; // a lobby request does not mean searching
    assert(SessionStatus(Page::Public, pub) == "No public games found");
    pub.publicLobbies = {"a", "b"};
    assert(actions(BuildRows(Page::Public, pub)) == (std::vector<A>{A::JoinPublic, A::JoinPublic, A::Refresh, A::Back}));
    assert(Upper("d\xc3\xa9" "acon") == "D\xc3\xa9" "ACON");

    // Guest session end: goodbye or lost Steam host at once, a silent host after 15 s, an unanswered join after 20 s.
    GuestLink link{true, true, 100, 1, false, false};
    assert(CheckGuestLink(link) == GuestEnd::None);
    link.sincePacket = kHostGoneSeconds;
    assert(CheckGuestLink(link) == GuestEnd::HostGone);
    link.hostEnded = true;
    assert(CheckGuestLink(link) == GuestEnd::HostEnded);
    link = {true, false, kHostUnreachableSeconds - 1, 1e9, false, false};
    assert(CheckGuestLink(link) == GuestEnd::None);
    link.sinceJoin = kHostUnreachableSeconds;
    assert(CheckGuestLink(link) == GuestEnd::Unreachable);
    link.waitForHost = true; // Transport=udp keeps waiting; only a goodbye ends it
    assert(CheckGuestLink(link) == GuestEnd::None);
    link.hostEnded = true;
    assert(CheckGuestLink(link) == GuestEnd::HostEnded);
    link.guest = false;
    assert(CheckGuestLink(link) == GuestEnd::None);
    assert(!KeepGuestSession(GuestEnd::HostEnded, true, true));
    assert(KeepGuestSession(GuestEnd::HostEnded, true, false));
    assert(!KeepGuestSession(GuestEnd::HostEnded, false, false));
    assert(!KeepGuestSession(GuestEnd::Left, true, false));
    assert(!KeepGuestSession(GuestEnd::SaveFailed, true, false));
    assert(GuestEndText(GuestEnd::HostEnded, "Boozer", false, true) == "Boozer ended the session.");
    assert(GuestEndText(GuestEnd::HostEnded, "Boozer", true, true) ==
           "Boozer ended the session. Nothing you do on this copy of their save is kept. Returning to the main menu "
           "in 10 s, where your own save is available again.");
    assert(GuestEndText(GuestEnd::Left, "", true, false) ==
           "You left the host's session. Your own save is available again in a moment.");
    assert(GuestEndText(GuestEnd::HostGone, "", false, true) == "The host stopped responding; the session has ended.");
    assert(GuestEndText(GuestEnd::Unreachable, "Boozer", false, false) == "Couldn't reach Boozer.");
    assert(GuestEndText(GuestEnd::SaveFailed, "", true, true) ==
           "Host save failed; the session has ended. See TheysGone.log for details. The save sandbox stays active. "
           "Returning to the main menu in 10 s.");
    assert(GuestEndText(GuestEnd::SaveFailed, "", true, false) ==
           "Host save failed; the session has ended. See TheysGone.log for details. Your own save is available again in a moment.");
    assert(GuestEndText(GuestEnd::None, "Boozer", true, true).empty());

    // Friend lobbies: only the friend's own lobby with a free slot; unknown data keeps the friend listed.
    assert(ListFriendLobby(7, "", ""));
    assert(ListFriendLobby(7, "7", "0"));
    assert(!ListFriendLobby(7, "8", "0"));  // the friend is a guest in someone else's lobby
    assert(!ListFriendLobby(7, "7", "1"));  // already playing with someone
    assert(!ListFriendLobby(7, "", "1"));

    // Hosting is automatic only in gameplay, with Steam, outside any session and not on a borrowed save.
    AutoHostState host{true, false, true, true, false};
    assert(ShouldAutoHost(host));
    for (auto change : {&AutoHostState::steamAvailable, &AutoHostState::inGameplay, &AutoHostState::idle}) {
        auto off = host;
        off.*change = false;
        assert(!ShouldAutoHost(off));
    }
    for (auto change : {&AutoHostState::autoLan, &AutoHostState::sandboxed}) {
        auto on = host;
        on.*change = true;
        assert(!ShouldAutoHost(on));
    }

    // PLAYER SETTINGS: values live in the labels; friendly fire only while playing together.
    View player;
    player.settings.jacket = 1;
    player.settings.cap = false;
    auto settings = BuildRows(Page::Settings, player);
    assert(settings.size() == 6 && settings[0].label == "JACKET: CRIMSON" && settings[0].action == Action::CycleJacket);
    assert(settings[3].label == "CAP: OFF" && settings[4].label == "ALLOW A PASSENGER: ON");
    assert(settings[5].action == Action::Back);
    assert(std::string(PageTitle(Page::Settings, player)) == "PLAYER SETTINGS");
    player.inGame = true;
    player.kind = Kind::Steam; // own lobby, nobody joined: no friendly fire row
    assert(BuildRows(Page::Settings, player).size() == 6);
    player.connected = true;
    player.settings.friendlyFireArmed = true;
    settings = BuildRows(Page::Settings, player);
    assert(settings.size() == 7 && settings[5].label == "FRIENDLY FIRE: PRESS AGAIN TO ENABLE");
    player.settings.friendlyFire = true;
    assert(BuildRows(Page::Settings, player)[5].label == "FRIENDLY FIRE: ON - LETHAL");
    assert(std::string(PaletteName(6)) == "Violet" && std::string(PaletteName(7)) == "Invalid");
    for (const auto& page : {Page::Root, Page::Join, Page::Public, Page::Settings}) {
        View full;
        full.steamAvailable = true;
        for (int i = 0; i < 30; ++i) {
            full.friends.push_back("x");
            full.publicLobbies.push_back("x");
            full.lanHosts.push_back("x");
        }
        assert(BuildRows(page, full).size() <= kMaxRows);
    }

    View status;
    status.kind = Kind::LanHost;
    assert(std::string(PageTitle(Page::Root, status)) == "CO-OP");
    for (auto visibility : {Visibility::Private, Visibility::Friends, Visibility::Public}) {
        Visibility parsed;
        assert(ParseVisibility(VisibilityKey(visibility), parsed) && parsed == visibility);
    }
    status.notice = "Receiving host save 40%";
    assert(StatusText(Page::Root, status, {"Boozer disconnected"}) ==
           "Hosting on LAN - waiting for a friend\nReceiving host save 40%\nBoozer disconnected");
    assert(std::string(PageTitle(Page::Join, View{})) == "JOIN GAME");

    assert(TruncateUtf8("abc", 5) == "abc");
    assert(TruncateUtf8("ab\xc3\xa9", 3) == "ab");
    assert(TruncateUtf8("ab\xc3\xa9", 4) == "ab\xc3\xa9");

    Beacon beacon;
    beacon.port = 27777;
    beacon.session = 7;
    std::snprintf(beacon.name, sizeof beacon.name, "%s", "Deacon");
    char wire[sizeof beacon];
    std::memcpy(wire, &beacon, sizeof wire);
    Beacon decoded;
    assert(DecodeBeacon(wire, sizeof wire, decoded) && decoded.port == 27777 && std::string(decoded.name) == "Deacon");
    assert(!DecodeBeacon(wire, sizeof wire - 1, decoded));
    wire[0] ^= 1;
    assert(!DecodeBeacon(wire, sizeof wire, decoded));
    wire[0] ^= 1;
    std::memset(wire + offsetof(Beacon, name), 'x', sizeof beacon.name);
    assert(DecodeBeacon(wire, sizeof wire, decoded) && std::strlen(decoded.name) == sizeof decoded.name - 1);

    LanDirectory lanDir;
    lanDir.Heard(beacon, 0x0100007f, 1.0);
    lanDir.Heard(beacon, 0x0200007f, 2.0);
    assert(lanDir.Hosts().size() == 1 && lanDir.Hosts()[0].address == 0x0200007f);
    Beacon other = beacon;
    other.session = 8;
    other.name[0] = 0;
    lanDir.Heard(other, 0x0300007f, 3.0);
    assert(lanDir.Hosts().size() == 2 && lanDir.Hosts()[1].name == "Theys Gone");
    lanDir.Prune(6.5);
    assert(lanDir.Hosts().size() == 1 && lanDir.Hosts()[0].session == 8);
    other.open = 0;
    lanDir.Heard(other, 0x0300007f, 7.0);
    assert(lanDir.Hosts().empty());
    lanDir.Heard(other, 0x0300007f, 7.0);
    assert(lanDir.Hosts().empty());
    for (uint32_t i = 0; i < 20; ++i) {
        Beacon b = beacon;
        b.session = 100 + i;
        lanDir.Heard(b, i, 8.0);
    }
    assert(lanDir.Hosts().size() == LanDirectory::kLimit);
}

void TestResearchLifetime() {
    using namespace coop::research::detail;
    LifetimeProperty storage[2]{{7, 0, 4, 1}, {}};
    LifetimeProperties properties{storage, 1, 2};
    assert(RegisterLifetimeProperty(properties, 7, nullptr) == LifetimeRegistration::present);
    assert(properties.num == 1 && storage[0].condition == 4 && storage[0].notifyCondition == 1);
    assert(RegisterLifetimeProperty(properties, 22, nullptr) == LifetimeRegistration::added);
    assert(properties.num == 2 && properties.max == 2 && storage[1].index == 22);
    assert(storage[1].padding == 0 && storage[1].condition == 0 && storage[1].notifyCondition == 0);
    assert(RegisterLifetimeProperty(properties, 22, nullptr) == LifetimeRegistration::present);
    assert(properties.num == 2);
    auto fail = +[](void*, size_t, uint32_t) -> void* { return nullptr; };
    assert(RegisterLifetimeProperty(properties, 23, fail) == LifetimeRegistration::allocationFailed);
    assert(properties.data == storage && properties.num == 2 && properties.max == 2);

    for (auto invalid : {LifetimeProperties{storage, -1, 2}, LifetimeProperties{storage, 3, 2},
                         LifetimeProperties{storage, 0, -1}, LifetimeProperties{nullptr, 0, 1},
                         LifetimeProperties{storage, 0, 4097}}) {
        auto before = invalid;
        assert(RegisterLifetimeProperty(invalid, 22, fail) == LifetimeRegistration::invalid);
        assert(invalid.data == before.data && invalid.num == before.num && invalid.max == before.max);
    }
    std::vector<LifetimeProperty> full(4096, {1, 0, 0, 0});
    LifetimeProperties capped{full.data(), 4096, 4096};
    assert(RegisterLifetimeProperty(capped, 22, fail) == LifetimeRegistration::invalid);
    assert(capped.num == 4096 && capped.max == 4096);

    LifetimeProperties growing{};
    auto reallocate = +[](void* data, size_t bytes, uint32_t alignment) -> void* {
        assert(alignment == 0 && bytes % sizeof(LifetimeProperty) == 0);
        return std::realloc(data, bytes);
    };
    assert(RegisterLifetimeProperty(growing, 22, reallocate) == LifetimeRegistration::added);
    assert(growing.num == 1 && growing.max == 1 && growing.data[0].index == 22);
    assert(RegisterLifetimeProperty(growing, 65535, reallocate) == LifetimeRegistration::added);
    assert(growing.num == 2 && growing.max == 2 && growing.data[0].index == 22 && growing.data[1].index == 65535);
    std::free(growing.data);
}

void TestResearchParameterBounds() {
    using coop::research::detail::ParameterFits;
    assert(ParameterFits(0, 4, 4));
    assert(ParameterFits(4, 4, 8));
    assert(!ParameterFits(1, 4, 4));
    assert(!ParameterFits(-1, 1, 4));
    assert(!ParameterFits(0, 0, 4));
    assert(!ParameterFits(std::numeric_limits<int>::max(), 1, 4));
}

void TestResearchLoadingTraceTargets() {
    using coop::research::detail::LoadingTraceCandidate;
    using coop::research::detail::LoadingTraceKind;
    using coop::research::detail::LoadingTraceMatches;
    auto matches = [](const char* function, const char* cls) {
        return LoadingTraceMatches(LoadingTraceCandidate(function), cls);
    };
    assert(matches("Construct", "UI_LoadingScreenWidget_C"));
    assert(matches("ReceiveBeginPlay", "BendDefaultPlayerController_C"));
    assert(matches("ReceiveBeginPlay", "cin_main_menu_C"));
    assert(matches("ServerUpdateLevelVisibility", "BendDefaultPlayerController_C"));
    assert(matches("OnLoadingScreenOpened", "OW_MusicManager_C"));
    assert(matches("OnLoadingScreenOpened", "OW_Master_InteractiveMusic_C"));
    assert(!matches("Tick", "UI_LoadingScreenWidget_C"));
    assert(!matches("Construct", "UI_HudWidget_C"));
    assert(!matches("ReceiveBeginPlay", "SwarmerController_C"));
    assert(!matches("ServerUpdateLevelVisibility", "cin_main_menu_C"));
    assert(LoadingTraceCandidate("Tick") == LoadingTraceKind::none);
}

void TestConnectedLoadingScreenSuppression() {
    using coop::research::detail::SuppressConnectedLoadingScreen;
    assert(SuppressConnectedLoadingScreen(true, true, true, true));
    assert(!SuppressConnectedLoadingScreen(false, true, true, true));
    assert(!SuppressConnectedLoadingScreen(true, false, true, true));
    assert(!SuppressConnectedLoadingScreen(true, true, false, true));
    assert(!SuppressConnectedLoadingScreen(true, true, true, false));
}

void TestStreamingMerge() {
    using coop::streaming::TileRecord;
    auto rec = [](int32_t tile, int32_t lod) { TileRecord r; r.tile = tile; r.lod = lod; return r; };
    auto has = [](const std::vector<TileRecord>& list, int32_t tile, int32_t lod) {
        for (const auto& r : list)
            if (r.tile == tile) return r.lod == lod;
        return false;
    };
    auto count = [](const std::vector<TileRecord>& list, int32_t tile) {
        size_t n = 0;
        for (const auto& r : list) n += r.tile == tile;
        return n;
    };
    // Host sees 1 (full) and 2 (LOD 1); partner sees 2 (full) and 4; 3 and 5 are hidden for both.
    coop::streaming::Selection host{{rec(1, -1), rec(2, 1)}, {rec(3, -1), rec(4, -1), rec(5, -1)}};
    coop::streaming::Selection partner{{rec(2, -1), rec(4, 0)}, {rec(1, -1), rec(3, -1), rec(5, -1)}};
    coop::streaming::MergeStats stats;
    auto merged = coop::streaming::MergeSelections(host, partner, {}, &stats);
    assert(merged.visible.size() == 3);
    assert(has(merged.visible, 1, -1) && has(merged.visible, 2, -1) && has(merged.visible, 4, 0));
    assert(merged.hidden.size() == 2 && count(merged.hidden, 3) == 1 && count(merged.hidden, 5) == 1);
    assert(count(merged.hidden, 1) == 0 && count(merged.hidden, 4) == 0);
    assert(stats.added == 1 && stats.refined == 1 && stats.forced == 0);
    // Host order is preserved so the host's own tiles commit first.
    assert(merged.visible[0].tile == 1 && merged.visible[1].tile == 2 && merged.visible[2].tile == 4);

    // A one-shot variant tile hidden by either pass stays hidden even if the other pass wanted it.
    coop::streaming::Selection hostShot{{rec(7, -1)}, {}};
    coop::streaming::Selection partnerShot{{}, {rec(7, -1)}};
    merged = coop::streaming::MergeSelections(hostShot, partnerShot, {7}, &stats);
    assert(merged.visible.empty() && merged.hidden.size() == 1 && stats.forced == 1);
    // Without the flag, either focus keeps it visible.
    merged = coop::streaming::MergeSelections(hostShot, partnerShot, {}, &stats);
    assert(merged.visible.size() == 1 && merged.hidden.empty() && stats.forced == 0);

    // Identical selections merge to the host selection.
    merged = coop::streaming::MergeSelections(host, host, {}, &stats);
    assert(merged.visible.size() == host.visible.size() && merged.hidden.size() == host.hidden.size());
    assert(stats.added == 0 && stats.refined == 0);

    assert(coop::streaming::FocusNeedsRefresh(true, false, 0, 0, 1e6f));
    assert(coop::streaming::FocusNeedsRefresh(false, true, 0, 0, 1e6f));
    assert(!coop::streaming::FocusNeedsRefresh(false, false, 5000, 5000, 1e6f));
    assert(!coop::streaming::FocusNeedsRefresh(true, true, 500, 500, 1e6f));
    assert(coop::streaming::FocusNeedsRefresh(true, true, 1000, 0, 1e6f));
    assert(!coop::streaming::NextSeparated(false, 20000));
    assert(coop::streaming::NextSeparated(false, 26000));
    assert(coop::streaming::NextSeparated(true, 20000));
    assert(!coop::streaming::NextSeparated(true, 14000));
    float east = 0, north = 0;
    assert(coop::streaming::ParseOffsetMeters("-1200 350.5", east, north) && east == -1200 && north == 350.5f);
    assert(!coop::streaming::ParseOffsetMeters("1200", east, north));
    assert(!coop::streaming::ParseOffsetMeters("1 2 3", east, north));
    assert(!coop::streaming::ParseOffsetMeters("30000 0", east, north));
    assert(!coop::streaming::ParseOffsetMeters("nan 0", east, north));
}

void TestReadableRegionCache() {
    using coop::ReadableRegionCache;
    ReadableRegionCache cache;
    int calls = 0;
    // One committed region [0x100000, 0x140000); everything else unreadable.
    auto query = [&calls](uintptr_t address, ReadableRegionCache::Region& region) {
        ++calls;
        if (address < 0x100000 || address >= 0x140000) return false;
        region = {0x100000, 0x140000};
        return true;
    };
    assert(cache.Readable(0x100010, 8, 0, query) && calls == 1);
    assert(cache.Readable(0x100020, 64, 50, query) && calls == 1);         // same slot, cached
    assert(cache.Readable(0x130000, 8, 50, query) && calls == 2);          // other 64 KB slot queries once
    assert(cache.Readable(0x130100, 8, 60, query) && calls == 2);
    assert(!cache.Readable(0x13fff8, 16, 60, query));                      // crosses the region end
    assert(cache.Readable(0x100010, 8, ReadableRegionCache::kTtlMs, query) && calls == 4); // expired, re-queried
    // Unreadable answers are never remembered: memory committed later becomes readable at once.
    assert(!cache.Readable(0x200000, 8, 200, query) && calls == 5);
    assert(!cache.Readable(0x200000, 8, 200, query) && calls == 6);
    bool committed = false;
    auto later = [&committed](uintptr_t, ReadableRegionCache::Region& region) {
        if (!committed) return false;
        region = {0x200000, 0x210000};
        return true;
    };
    assert(!cache.Readable(0x200000, 8, 300, later));
    committed = true;
    assert(cache.Readable(0x200000, 8, 300, later));
    // Bounds checked before any query.
    int before = calls;
    assert(!cache.Readable(0, 8, 0, query));
    assert(!cache.Readable(0xffff, 1, 0, query));
    assert(!cache.Readable(ReadableRegionCache::kMaxAddress + 1, 1, 0, query));
    assert(!cache.Readable(0x100000, SIZE_MAX, 0, query));
    assert(calls == before);
    // A query whose region does not contain the address is rejected and not cached.
    auto wrong = [](uintptr_t, ReadableRegionCache::Region& region) {
        region = {0x500000, 0x510000};
        return true;
    };
    assert(!cache.Readable(0x400000, 8, 400, wrong));
    std::puts("readable region cache ok");
}

void TestWheelTimePolicy() {
    using namespace coop;
    WheelTimePolicy policy;
    assert(policy.Evaluate(false, true, 0) == WheelTimeAction::none);
    assert(policy.Evaluate(true, false, 0) == WheelTimeAction::none);
    assert(policy.Evaluate(true, true, -1) == WheelTimeAction::none);
    assert(policy.Evaluate(true, true, 0) == WheelTimeAction::suppress);
    assert(policy.Evaluate(true, true, 0) == WheelTimeAction::suppress);
    policy.Suppressed(0);
    assert(policy.Evaluate(true, true, 0) == WheelTimeAction::none);
    assert(policy.Evaluate(false, true, 0) == WheelTimeAction::restore);
    policy.Clear();
    assert(policy.Evaluate(false, true, 0) == WheelTimeAction::none);
    policy.Suppressed(1);
    assert(policy.Evaluate(true, true, 2) == WheelTimeAction::suppress);
    policy.Suppressed(2);
    assert(policy.Evaluate(false, false, 2) == WheelTimeAction::none);
    assert(policy.Evaluate(false, true, 2) == WheelTimeAction::none);
    policy.Suppressed(3);
    assert(policy.Evaluate(false, true, 4) == WheelTimeAction::none);
    assert(policy.Evaluate(false, true, 3) == WheelTimeAction::none);
    constexpr int32_t wrapped = std::numeric_limits<int32_t>::min();
    assert(policy.Evaluate(true, true, wrapped) == WheelTimeAction::suppress);
    policy.Suppressed(wrapped);
    assert(policy.Evaluate(false, true, wrapped) == WheelTimeAction::restore);
    for (bool connected : {false, true}) {
        for (bool local : {false, true}) {
            for (bool peer : {false, true}) {
                for (bool managed : {false, true}) {
                    auto target = MenuPauseTarget(connected, local, peer, managed);
                    assert(target.has_value() == ((connected && local) || managed));
                    if (target) assert(*target == (connected && local ? peer : local));
                }
            }
        }
    }
}

void TestRegroup() {
    using namespace coop::regroup;
    using Step = Tracker::Step;
    Tracker t;
    Point home{0, 0, 0}, camp{500000, 0, 1000}, guest{100, 0, 0};
    // Riding fast is not a jump.
    for (int i = 0; i <= 20; ++i) t.Observe({i * 3000.f, 0, 0}, true, true, i * 0.05);
    assert(!t.Pending());
    t.Reset();
    t.Observe(home, true, true, 0);
    t.Observe(camp, true, true, 1);
    assert(t.Pending() && t.Poll(guest, 1.5) == Step::wait);
    t.Observe({camp.x + 300, camp.y, camp.z}, true, true, 2);
    assert(t.Poll(guest, 2.6) == Step::follow && !t.Pending());
    assert(t.From().x == home.x && t.Poll(guest, 3) == Step::none);
    // A guest roaming far from where the host left stays where it is.
    t.Observe(home, true, true, 4);
    assert(t.Poll({camp.x, camp.y + kWith + 1000, camp.z}, 6) == Step::apart);
    // A guest that already travelled there stays put.
    t.Observe(camp, true, true, 10);
    assert(t.Poll({camp.x + 2000, camp.y, camp.z}, 12) == Step::together);
    // A second jump during the settle restarts it toward the newest destination.
    t.Observe(home, true, true, 20);
    t.Observe({0, 300000, 0}, true, true, 21);
    assert(t.Poll({camp.x, camp.y, camp.z}, 21.6) == Step::wait && t.Poll({camp.x, camp.y, camp.z}, 22.6) == Step::follow);
    assert(t.From().x == camp.x && t.Target().y == 300000);
    // Respawning after a death is not followed; the guest stays in its fight.
    t.Observe(home, true, false, 30);
    t.Observe(camp, true, true, 40);
    assert(!t.Pending() && t.Respawns() == 1);
    t.Observe(home, true, true, 80);
    assert(t.Pending());
    // Dying before the settle cancels the follow, and one that could not start in time expires.
    t.Observe(home, true, false, 81);
    assert(!t.Pending());
    t.Observe(camp, true, true, 200);
    assert(t.Poll(guest, 200 + kExpire + 1) == Step::expired && !t.Pending());
    // Losing the pawn (loading, title) forgets the old position, so the reappearance is not a jump.
    t.Observe(home, false, false, 300);
    t.Observe(camp, true, true, 301);
    assert(!t.Pending());
    std::puts("regroup ok");
}

void TestSleep() {
    using namespace coop::sleep;
    assert(HoursAhead(13.4f, 18.2f) > 4.7f && HoursAhead(13.4f, 18.2f) < 4.9f);
    // Across midnight, and never backwards or implausibly far.
    assert(HoursAhead(22.0f, 6.0f) > 7.9f && HoursAhead(22.0f, 6.0f) < 8.1f);
    assert(HoursAhead(18.0f, 13.0f) == 0.0f && HoursAhead(12.0f, 12.0f) == 0.0f);
    assert(HoursAhead(1.0f, 16.0f) == 0.0f);
    // A bed runs about 1.2 game hours per second; the day cycle about 0.01.
    assert(FastForwarding(13.17f, 13.79f, 0.5));
    assert(!FastForwarding(13.17f, 13.175f, 0.5));
    assert(FastForwarding(23.8f, 0.4f, 0.5));
    assert(!FastForwarding(13.79f, 13.17f, 0.5) && !FastForwarding(13.0f, 14.0f, 0.0));
    assert(NextDay(23.8f, 0.4f) && !NextDay(13.0f, 14.0f));
}

void TestTutorialSync() {
    using namespace coop;
    assert(TutorialBlocksPause(kTutorialMulti));
    assert(!TutorialBlocksPause(kTutorialSimple));
    assert(!TutorialBlocksPause(kTutorialClosed));
    TutorialSyncPacket packet{};
    packet.magic = kTutorialSyncMagic;
    packet.version = kTutorialSyncVersion;
    packet.kind = kTutorialMulti;
    packet.session = 4;
    packet.targetSession = 8;
    packet.sequence = 12;
    std::snprintf(packet.assetPath, sizeof packet.assetPath, "%s",
                  "/Game/Tutorials/Tutorial_HordeBehavior.Tutorial_HordeBehavior");
    TutorialSyncPacket decoded{};
    assert(DecodeTutorialSync(reinterpret_cast<const char*>(&packet), sizeof packet, decoded));
    assert(decoded.session == 4 && decoded.targetSession == 8 && decoded.sequence == 12);
    assert(decoded.kind == kTutorialMulti &&
           std::strcmp(decoded.assetPath, packet.assetPath) == 0);

    packet.sequence = 13;
    packet.kind = kTutorialSimple;
    std::snprintf(packet.assetPath, sizeof packet.assetPath, "%s", "/Game/Tutorials/T.T");
    assert(DecodeTutorialSync(reinterpret_cast<const char*>(&packet), sizeof packet, decoded));
    packet.kind = kTutorialClosed;
    packet.assetPath[0] = '\0';
    assert(DecodeTutorialSync(reinterpret_cast<const char*>(&packet), sizeof packet, decoded));
    packet.assetPath[0] = 'x';
    assert(!DecodeTutorialSync(reinterpret_cast<const char*>(&packet), sizeof packet, decoded));
    packet.assetPath[0] = '\0';
    packet.kind = 2;
    assert(!DecodeTutorialSync(reinterpret_cast<const char*>(&packet), sizeof packet, decoded));
    packet.kind = kTutorialMulti;
    std::snprintf(packet.assetPath, sizeof packet.assetPath, "%s", "/Game/T.T");
    packet.assetPath[0] = 'x';
    assert(!DecodeTutorialSync(reinterpret_cast<const char*>(&packet), sizeof packet, decoded));
    std::snprintf(packet.assetPath, sizeof packet.assetPath, "%s", "/Game/T.T");
    packet.session = 0;
    assert(!DecodeTutorialSync(reinterpret_cast<const char*>(&packet), sizeof packet, decoded));
    assert(NewerSequence(1, UINT32_MAX));
    assert(!NewerSequence(UINT32_MAX, 1));
    assert(!DecodeTutorialSync(reinterpret_cast<const char*>(&packet), sizeof packet - 1, decoded));
}

int main() {
    TestTutorialSync();
    TestSleep();
    TestRegroup();
    TestWheelTimePolicy();
    TestReadableRegionCache();
    TestStreamingMerge();
    TestResearchLifetime();
    TestResearchParameterBounds();
    TestResearchLoadingTraceTargets();
    TestConnectedLoadingScreenSuppression();
    TestSession();
    TestSavePolicy();
    TestSaveSync();
    TestPose();
    TestSteamAbi();
    TestCrowdPackets();
    TestEnemy();
    TestVehicle();
    TestGear();
    TestStory();
    TestMissionPolicy();
    TestAdoptedReloadLimit();
    TestStoryResyncDuringMission();
    TestObjectiveProgress();
    TestObjectiveText();
    TestCutscene();
    TestFNameNumber();
    TestEnemyHit();
    using coop::DebugCommand;
    for (auto text : {"", "God", "god", "god-on extra", "spawn", "DestroyAll", "begin\n", "spawn-pack; end"})
        assert(coop::ParseDebugCommand(text) == DebugCommand::unknown);
    assert(coop::ParseDebugCommand("god-on") == DebugCommand::godOn);
    assert(coop::ParseDebugCommand("god-off") == DebugCommand::godOff);
    assert(coop::ParseDebugCommand("spawn-single") == DebugCommand::spawnSingle);
    assert(coop::ParseDebugCommand("spawn-pack") == DebugCommand::spawnPack);
    assert(coop::ParseDebugCommand("begin") == DebugCommand::begin);
    assert(coop::ParseDebugCommand("end") == DebugCommand::end);
    assert(coop::ParseDebugCommand("cleanup") == DebugCommand::cleanup);
    assert(coop::ParseDebugCommand("probe-player") == DebugCommand::probePlayer);
    assert(coop::ParseDebugCommand("probe-enemy") == DebugCommand::probeEnemy);
    assert(coop::ParseDebugCommand("enemy-health-all-on") == DebugCommand::enemyHealthAllOn);
    assert(coop::ParseDebugCommand("kill-owned-enemy") == DebugCommand::killOwnedEnemy);
    assert(coop::ParseDebugCommand("move-owned-enemy") == DebugCommand::moveOwnedEnemy);
    assert(coop::ParseDebugCommand("time-shift") == DebugCommand::timeShift);
    assert(coop::ParseDebugCommand("weather-next") == DebugCommand::weatherNext);
    assert(coop::ParseDebugCommand("inspect") == DebugCommand::inspect);
    assert(coop::ParseDebugCommand("status") == DebugCommand::status);
    assert(coop::ParseDebugCommand("continue-title") == DebugCommand::continueTitle);
    assert(coop::ParseDebugCommand("ui-probe") == DebugCommand::uiProbe);
    assert(coop::ParseDebugCommand("dump-reflection") == DebugCommand::dumpReflection);
    assert(coop::ParseDebugCommand("dump-objects") == DebugCommand::dumpObjects);
    assert(coop::ParseDebugCommand("show-tutorial") == DebugCommand::showTutorial);
    assert(coop::ParseDebugCommand("show-simple-tutorial") == DebugCommand::showSimpleTutorial);
    assert(coop::ParseDebugCommand("skin-cache-state") == DebugCommand::skinCacheState);
    assert(coop::ParseDebugCommand("trace-on") == DebugCommand::traceOn);
    assert(coop::ParseDebugCommand("trace-off") == DebugCommand::traceOff);
    assert(coop::ParseDebugCommand("ride-test") == DebugCommand::rideTest);
    assert(coop::ParseDebugCommand("reload-save") == DebugCommand::reloadSave);
    assert(coop::ParseDebugCommand("story-probe") == DebugCommand::storyProbe);
    assert(coop::ParseDebugCommand("story-diverge") == DebugCommand::storyDiverge);
    assert(coop::ParseDebugCommand("stream-focus") == DebugCommand::streamFocus);
    assert(coop::ParseDebugCommand("move-by") == DebugCommand::moveBy);
    assert(coop::ParseDebugCommand("fast-travel") == DebugCommand::fastTravel);
    assert(coop::ParseDebugCommand("interact") == DebugCommand::interact);
    assert(coop::ParseDebugCommand("stream-probe") == DebugCommand::streamProbe);
    assert(coop::ParseDebugCommand("hit-enemy") == DebugCommand::hitEnemy);
    assert(coop::ParseDebugCommand("net-probe") == DebugCommand::netProbe);
    assert(coop::ParseDebugCommand("net-listen") == DebugCommand::netListen);
    assert(coop::ParseDebugCommand("net-connect") == DebugCommand::netConnect);
    assert(coop::ParseDebugCommand("net-possess") == DebugCommand::netPossess);
    assert(coop::ParseDebugCommand("net-takeover") == DebugCommand::netTakeover);
    assert(coop::ParseDebugCommand("net-disconnect") == DebugCommand::netDisconnect);
    assert(coop::ParseDebugCommand("net-diag") == DebugCommand::netDiag);
    assert(coop::ParseDebugCommand("net-auto") == DebugCommand::netAuto);
    assert(coop::ParseDebugCommand("net-nudge") == DebugCommand::netNudge);
    assert(coop::ParseDebugCommand("net-input") == DebugCommand::netInput);
    assert(coop::ParseDebugCommand("net-walk") == DebugCommand::netWalk);
    assert(coop::ParseDebugCommand("mission-watch-on") == DebugCommand::missionWatchOn);
    assert(coop::ParseDebugCommand("mission-watch-off") == DebugCommand::missionWatchOff);
    assert(coop::ParseDebugCommand("mission-state") == DebugCommand::missionState);
    assert(coop::ParseDebugCommand("minimap-probe") == DebugCommand::minimapProbe);
    assert(coop::ParseDebugCommand("look-companion") == DebugCommand::lookCompanion);
    assert(coop::ParseDebugCommand("level-probe") == DebugCommand::levelProbe);
    assert(coop::ParseDebugCommand("material-probe") == DebugCommand::materialProbe);
    assert(coop::ParseDebugCommand("vehicle-probe") == DebugCommand::vehicleProbe);
    assert(coop::ParseDebugCommand("vehicle-enter") == DebugCommand::vehicleEnter);
    assert(coop::ParseDebugCommand("spawn-actor") == DebugCommand::spawnActor);
    assert(coop::ParseDebugCommand("time-probe") == DebugCommand::timeProbe);
    assert(coop::ParseDebugCommand("anim-mirror-on") == DebugCommand::animMirrorOn);
    assert(coop::ParseDebugCommand("anim-mirror-bare") == DebugCommand::animMirrorBare);
    assert(coop::ParseDebugCommand("anim-mirror-nodes") == DebugCommand::animMirrorNodes);
    assert(coop::ParseDebugCommand("anim-mirror-pawn") == DebugCommand::animMirrorPawn);
    assert(coop::ParseDebugCommand("anim-mirror-off") == DebugCommand::animMirrorOff);
    assert(coop::ParseDebugCommand("asset-refs") == DebugCommand::assetRefs);
    assert(coop::ParseDebugCommand("crowd-probe") == DebugCommand::crowdProbe);
    assert(coop::ParseDebugCommand("spawn-types") == DebugCommand::spawnTypes);
    assert(coop::ParseDebugCommand("spawn-horde") == DebugCommand::spawnHorde);
    assert(coop::ParseDebugCommand("wake-horde") == DebugCommand::wakeHorde);
    assert(coop::ParseDebugCommand("close-tutorial") == DebugCommand::closeTutorial);
    assert(coop::ParseDebugCommand("snapshot") == DebugCommand::snapshot);
    assert(coop::ParseDebugCommand("join-lan") == DebugCommand::joinLan);
    assert(coop::ParseDebugCommand("teleport") == DebugCommand::teleport);
    assert(coop::ParseDebugCommand("main-menu") == DebugCommand::mainMenu);
    assert(coop::ParseDebugCommand("save-probe") == DebugCommand::saveProbe);
    {
        uint32_t address = 0;
        uint16_t port = 0;
        assert(coop::ParseLanAddress("127.0.0.1:27777", address, port) && port == 27777);
        auto bytes = reinterpret_cast<const uint8_t*>(&address);
        assert(bytes[0] == 127 && bytes[1] == 0 && bytes[2] == 0 && bytes[3] == 1);
        for (auto bad : {"", "127.0.0.1", "127.0.0.1:", "127.0.0:1", "256.0.0.1:1", "1.2.3.4:0", "1.2.3.4:65536",
                         "1.2.3.4:5:6", "1.2.3.4.5:6", "a.b.c.d:1", "1..3.4:5", "0001.2.3.4:5"})
            assert(!coop::ParseLanAddress(bad, address, port));
    }
    assert(coop::ParseDebugCommand("host-steam") == DebugCommand::hostSteam);
    assert(coop::ParseDebugCommand("join-steam") == DebugCommand::joinSteam);
    {
        uint64_t lobby = 0;
        assert(coop::ParseSteamLobbyId("109775241058543776", lobby) && lobby == 109775241058543776ull);
        for (auto bad : {"", "76561197999558802", "abc", "109775241058543776x", "-1", "184467440737095516160"})
            assert(!coop::ParseSteamLobbyId(bad, lobby));
    }
    assert(coop::ParseDebugCommand("mission-act") == DebugCommand::missionAct);
    assert(coop::ParseDebugCommand("mission-act x") == DebugCommand::unknown);
    coop::DebugRequestGate gate;
    gate.Initialize(42);
    assert(!gate.Accept(0) && !gate.Accept(42));
    assert(gate.Accept(43) && !gate.Accept(43));
    gate.Initialize(43);
    assert(!gate.Accept(43));
    assert(gate.Accept(44));
    for (int byte = 0; byte <= 255; ++byte) {
        for (int bit = 0; bit < 8; ++bit) {
            uint8_t mask = static_cast<uint8_t>(1 << bit);
            assert(coop::DebugDamageMask(byte, byte ^ mask) == mask);
            assert(coop::DebugMaskedFlag(byte, mask, false) == (byte & ~mask));
            assert(coop::DebugMaskedFlag(byte, mask, true) == (byte | mask));
        }
        assert(coop::DebugDamageMask(byte, byte) == 0);
        assert(coop::DebugDamageMask(byte, byte ^ 3) == 0);
    }
    static_assert(coop::kDebugPackSize <= coop::kDebugEnemyLimit);
    auto point = ue::AlignBoneToSocket({10, 20, 30}, {1, 2, 3}, 0);
    assert(point.x == 9 && point.y == 18 && point.z == 27);
    point = ue::AlignBoneToSocket({10, 20, 30}, {1, 2, 3}, 90);
    assert(std::fabs(point.x - 12) < 0.001f && std::fabs(point.y - 19) < 0.001f && point.z == 27);
    point = ue::AlignBoneToSocket({10, 20, 30}, {1, 2, 3}, -90);
    assert(std::fabs(point.x - 8) < 0.001f && std::fabs(point.y - 21) < 0.001f && point.z == 27);
    auto translated = ue::AlignBoneToSocket({110, -180, 330}, {1, 2, 3}, -90);
    assert(std::fabs(translated.x - point.x - 100) < 0.001f &&
           std::fabs(translated.y - point.y + 200) < 0.001f && translated.z == point.z + 300);
    static_assert(offsetof(coop::StatePacket, session) == 64);
    static_assert(offsetof(coop::StatePacket, attackId) == 80);
    static_assert(offsetof(coop::StatePacket, damage) == 88);
    static_assert(offsetof(coop::StatePacket, bikePos) == 92);
    static_assert(offsetof(coop::StatePacket, bikeRotation) == 104);
    static_assert(offsetof(coop::StatePacket, jacket) == 116);
    static_assert(offsetof(coop::StatePacket, attackKind) == 120);
    static_assert(offsetof(coop::StatePacket, health) == 124);
    static_assert(offsetof(coop::StatePacket, actions) == 128);
    static_assert(offsetof(coop::StatePacket, weaponType) == 129);
    static_assert(offsetof(coop::StatePacket, shotSequence) == 130);
    static_assert(offsetof(coop::StatePacket, worldTimeOfDay) == 134);
    static_assert(offsetof(coop::StatePacket, worldRelativeTime) == 138);
    static_assert(offsetof(coop::StatePacket, worldWeather) == 142);
    static_assert(offsetof(coop::StatePacket, worldTransitionRate) == 143);
    coop::StatePacket packet{};
    packet.magic = coop::kMagic;
    packet.version = coop::kProtocolVersion;
    packet.flags = coop::kHasPawn;
    packet.seq = 42;
    packet.pos[0] = -123.5f;
    std::memset(packet.name, 'x', sizeof packet.name);
    coop::StatePacket decoded{};
    auto data = reinterpret_cast<const char*>(&packet);
    assert(coop::DecodeState(data, sizeof packet, decoded));
    assert(decoded.seq == 42 && decoded.pos[0] == -123.5f && decoded.name[15] == 0);
    assert(!coop::DecodeState(data, sizeof packet - 1, decoded));
    assert(!coop::DecodeState(data, sizeof packet + 1, decoded));
    packet.magic = 0;
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    packet.magic = coop::kMagic;
    packet.pos[0] = 0;
    packet.jacket = 7;
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    packet.jacket = 6;
    packet.bikeRotation[2] = std::numeric_limits<float>::infinity();
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    packet.bikeRotation[2] = 45;
    packet.flags = coop::kPassenger | coop::kHasPawn;
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    packet.flags |= coop::kInVehicle;
    assert(coop::DecodeState(data, sizeof packet, decoded));
    packet.flags |= coop::kSeparated | coop::kSyncEnemies;
    assert(coop::DecodeState(data, sizeof packet, decoded) && (decoded.flags & coop::kSeparated));
    packet.flags |= coop::kMenuPause;
    assert(coop::DecodeState(data, sizeof packet, decoded) && (decoded.flags & coop::kMenuPause));
    packet.flags |= coop::kHostSave | coop::kObjectiveSync | coop::kFreeRoam;
    assert(coop::DecodeState(data, sizeof packet, decoded) && (decoded.flags & coop::kHostSave));
    packet.flags |= coop::kPawnEnemies;
    assert(coop::DecodeState(data, sizeof packet, decoded) && (decoded.flags & coop::kPawnEnemies));
    // A goodbye sets extra.kLeaving with no other flag; with any flag, or an unknown extra bit, it is malformed.
    packet.extra = coop::kLeaving;
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    auto savedFlags = packet.flags;
    packet.flags = 0;
    assert(coop::DecodeState(data, sizeof packet, decoded) && decoded.extra == coop::kLeaving);
    packet.extra = coop::kLeaving | coop::kFlashlight;
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    packet.extra = coop::kCrowdDisplay;
    assert(coop::DecodeState(data, sizeof packet, decoded) && (decoded.extra & coop::kCrowdDisplay));
    packet.extra = 1 << 4;
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    // A sleeping guest sends its own clock, never alongside the host's world state.
    packet.extra = coop::kSleeping;
    packet.worldTimeOfDay = 17.5f;
    assert(coop::DecodeState(data, sizeof packet, decoded) && decoded.worldTimeOfDay == 17.5f);
    packet.worldTimeOfDay = 25.0f;
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    packet.worldTimeOfDay = 17.5f;
    packet.flags = coop::kWorldState;
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    packet.worldTimeOfDay = 0;
    packet.flags = savedFlags;
    packet.extra = coop::kFlashlight;
    assert(coop::DecodeState(data, sizeof packet, decoded) && decoded.extra == coop::kFlashlight);
    packet.extra = 0;
    // The guest follows the host's session options; objective sync only rides on a shared host save.
    using coop::HostOptionFlags, coop::HostOptions;
    assert(HostOptionFlags({true, true, false}) == (coop::kHostSave | coop::kObjectiveSync));
    assert(HostOptionFlags({false, true, true}) == coop::kFreeRoam);
    auto options = HostOptions(coop::kHostSave | coop::kObjectiveSync | coop::kHasPawn);
    assert(options.hostSave && options.objectiveSync && !options.freeRoam);
    options = HostOptions(coop::kObjectiveSync);
    assert(!options.hostSave && !options.objectiveSync);
    packet.flags = coop::kPassenger | coop::kHasPawn | coop::kInVehicle;
    packet.attackKind = 2;
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    packet.session = 1; packet.targetSession = 2; packet.consent = 3; packet.targetConsent = 4;
    packet.attackId = 1; packet.damage = 25;
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    packet.flags |= coop::kFriendlyFire;
    assert(coop::DecodeState(data, sizeof packet, decoded));
    packet.damage = 1001;
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    packet = {};
    packet.magic = coop::kMagic;
    packet.version = coop::kProtocolVersion;
    packet.version = 10;
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    packet.version = coop::kProtocolVersion;
    packet.flags = coop::kHasPawn;
    packet.version++;
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    packet.version = coop::kProtocolVersion;
    packet.flags = coop::kPawnEnemies; // bit 15, the last free bit, since v13
    assert(coop::DecodeState(data, sizeof packet, decoded));
    packet.flags = coop::kHasPawn;
    packet.pos[0] = std::numeric_limits<float>::quiet_NaN();
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    packet.pos[0] = std::numeric_limits<float>::infinity();
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    packet.pos[0] = 1e9f;
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    packet.pos[0] = 0;
    packet.actions = 0x80;
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    packet.actions = 0;
    packet.weaponType = 4;
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    packet.weaponType = coop::kWeaponGun;
    packet.shotSequence = 99;
    packet.flags |= coop::kWorldState;
    packet.worldTimeOfDay = 21.5f;
    packet.worldRelativeTime = 0.75f;
    packet.worldWeather = 3;
    packet.worldTransitionRate = 2;
    assert(coop::DecodeState(data, sizeof packet, decoded));
    assert(decoded.weaponType == coop::kWeaponGun && decoded.shotSequence == 99);
    assert(decoded.worldTimeOfDay == 21.5f && decoded.worldRelativeTime == 0.75f);
    assert(decoded.worldWeather == 3 && decoded.worldTransitionRate == 2);
    packet.worldTimeOfDay = 25;
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    packet.worldTimeOfDay = 21.5f;
    packet.worldRelativeTime = -0.1f;
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    packet.worldRelativeTime = 0.75f;
    packet.worldTimeOfDay = std::numeric_limits<float>::quiet_NaN();
    assert(!coop::DecodeState(data, sizeof packet, decoded));
    assert(coop::NewerSequence(43, 42));
    assert(!coop::NewerSequence(42, 42));
    assert(!coop::NewerSequence(41, 42));
    assert(coop::NewerSequence(0, 0xffffffffu));
    assert(!coop::NewerSequence(0xffffffffu, 0));
    TestDamageChannel();
    TestMotionBuffer();
    TestFrameClock();
    std::puts("C++ protocol, combat, motion, frame-clock and debug-control tests passed");
}
