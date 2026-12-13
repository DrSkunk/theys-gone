import math
from pathlib import Path
import re
import socket
import struct
import subprocess
import sys
import unittest

import fake_peer


BUNDLE_DIGEST = '0f03dc917d9011dc65edf488090f15183862dceb586457648ad1c0453a017163'  # also in test_protocol.cpp


class SaveTransferTest(unittest.TestCase):
    def test_bundle_matches_plugin_layout(self):
        import hashlib
        bundle = fake_peer.build_save_bundle([('profile.sav', b'\x01\x02\x03'), ('autosave01.sav', b'')])
        self.assertEqual(hashlib.sha256(bundle).hexdigest(), BUNDLE_DIGEST)
        self.assertEqual(fake_peer.parse_save_bundle(bundle), [('profile.sav', b'\x01\x02\x03'), ('autosave01.sav', b'')])
        with self.assertRaises(ValueError):
            fake_peer.parse_save_bundle(bundle[:-1] + b'\x00')

    def test_names(self):
        for name in ('autosave01.sav', 'slot-1_A.SAV', 'console.sav', 'com10.sav'):
            self.assertTrue(fake_peer.valid_save_name(name))
        for name in ('.sav', '../x.sav', 'a/b.sav', '.h.sav', 'x.txt', 'a..sav', 'abcdefghijklmnopqrstuvwxyz12.sav',
                     'nul.sav', 'CON.sav', 'com1.sav', 'aux.backup.sav'):
            self.assertFalse(fake_peer.valid_save_name(name), name)

    def test_lossy_transfer(self):
        files = [('profile.sav', bytes(range(256)) * 40), ('checkpoint.sav', b'x' * 5000)]
        server, fetcher = fake_peer.SaveServer(files, session=11), fake_peer.SaveFetcher(session=22)
        now, sent = 0.0, 0
        for _ in range(500):
            for packet in fetcher.poll(now):
                for reply in server.handle(packet, 22):
                    sent += 1
                    if sent % 4:
                        fetcher.handle(reply, 11)
            if fetcher.files is not None:
                break
            now += 0.1
        self.assertEqual(fetcher.files, files)
        self.assertEqual(server.handle(fake_peer.save_header(fake_peer.SAVE_REQUEST, 99, 0), 22), [])


class ProtocolTest(unittest.TestCase):
    def test_wire_size_matches_plugin(self):
        self.assertEqual(fake_peer.SIZE, 146)

    def test_menu_pause_and_protocol_version(self):
        header = Path(__file__).parents[1] / 'src/coop/protocol.hpp'
        match = re.search(r'kProtocolVersion\s*=\s*(\d+)', header.read_text())
        self.assertEqual(fake_peer.VERSION, int(match.group(1)))
        data = fake_peer.encode(1, 0, (0, 0, 0), 0, 0, (0, 0, 0), 'x',
                                flags=fake_peer.HAS_PAWN | fake_peer.MENU_PAUSE)
        self.assertTrue(fake_peer.decode(data)['flags'] & fake_peer.MENU_PAUSE)
        old = data[:4] + struct.pack('<H', 11) + data[6:]
        self.assertIsNone(fake_peer.decode(old))
        host = data[:6] + struct.pack('<H', fake_peer.HOST_SAVE | fake_peer.OBJECTIVE_SYNC) + data[8:]
        self.assertTrue(fake_peer.decode(host)['flags'] & fake_peer.HOST_SAVE)
        pawns = data[:6] + struct.pack('<H', fake_peer.PAWN_ENEMIES) + data[8:]
        self.assertTrue(fake_peer.decode(pawns)['flags'] & fake_peer.PAWN_ENEMIES)
        crowd = data[:-1] + bytes([fake_peer.CROWD_DISPLAY])
        self.assertTrue(fake_peer.decode(crowd)['extra'] & fake_peer.CROWD_DISPLAY)

    def test_round_trip(self):
        data = fake_peer.encode(7, 1234, (1.0, -2.0, 3.5), 90.0, -5.0, (10.0, 0.0, -1.0), 'Boozer')
        state = fake_peer.decode(data)
        self.assertEqual(state['seq'], 7)
        self.assertEqual(state['pos'], (1.0, -2.0, 3.5))
        self.assertEqual(state['vel'], (10.0, 0.0, -1.0))
        self.assertEqual(state['name'], 'Boozer')
        self.assertEqual(state['flags'], fake_peer.HAS_PAWN)

    def test_little_endian_layout(self):
        data = fake_peer.encode(1, 2, (0.0, 0.0, 0.0), 0.0, 0.0, (0.0, 0.0, 0.0), 'x')
        self.assertEqual(data[:4], b'DGCO')
        self.assertEqual(struct.unpack_from('<H', data, 4)[0], fake_peer.VERSION)

    def test_enemy_datagrams(self):
        path = b'/Game/Characters/Freaker/Swarmer/parts_combo/swarmer_horde_c.swarmer_horde_c'
        info = struct.pack(fake_peer.ENEMY_INFO, fake_peer.ENEMY_INFO_MAGIC, fake_peer.ENEMY_INFO_VERSION, 1, 0, 7, 3,
                           path, b'', b'', b'')
        self.assertEqual(fake_peer.decode_enemy_datagram(info), ('info', 3, [path.decode()]))
        friendly = struct.pack(fake_peer.ENEMY_INFO, fake_peer.ENEMY_INFO_MAGIC, fake_peer.ENEMY_INFO_VERSION, 1,
                               fake_peer.ENEMY_INFO_FRIENDLY, 7, 3, path, b'', b'', b'')
        self.assertEqual(fake_peer.decode_enemy_datagram(friendly), ('info', 3, [path.decode()]))
        old = struct.pack(fake_peer.ENEMY_INFO, fake_peer.ENEMY_INFO_MAGIC, 1, 1, 0, 7, 3, path, b'', b'', b'')
        self.assertIsNone(fake_peer.decode_enemy_datagram(old))
        header = struct.pack(fake_peer.POSE_HEADER, fake_peer.POSE_MAGIC, fake_peer.POSE_VERSION,
                             fake_peer.POSE_ENEMY, 2, 7, 500, 3, 0, 1, 1, 1.0, 2.0, 3.0, 90.0, 50.0)
        full = struct.pack('<IB3h3h', 11, fake_peer.POSE_HAS_TRANSLATION, 0, 0, 0, 1, 2, 3)
        rotation = struct.pack('<IB3h', 12, 1, 0, 0, 0)
        self.assertEqual(fake_peer.decode_enemy_datagram(header + full + rotation),
                         ('pose', 3, 2, (1.0, 2.0, 3.0), True))
        self.assertIsNone(fake_peer.decode_enemy_datagram(header + full + rotation[:-1]))
        self.assertIsNone(fake_peer.decode_enemy_datagram(header + full + rotation + b'\0'))
        self.assertIsNone(fake_peer.decode_enemy_datagram(header + full + struct.pack('<IB3h', 12, 8, 0, 0, 0)))
        body = header[:6] + bytes([0]) + header[7:]
        self.assertIsNone(fake_peer.decode_enemy_datagram(body + full + rotation))
        old = header[:4] + struct.pack('<H', 1) + header[6:]
        self.assertIsNone(fake_peer.decode_enemy_datagram(old + full + rotation))

    def test_gear_datagrams(self):
        self.assertEqual(struct.calcsize(fake_peer.GEAR), 240)
        path = b'/Game/Weapons/Pistol/pistol_a.pistol_a'
        data = struct.pack(fake_peer.GEAR, fake_peer.GEAR_MAGIC, 1, 1, 0, 7, 0, 0, 0, 0, 1, 1, 2, 3, 1, 1, 1,
                           b'weapon_r', path)
        self.assertEqual(fake_peer.decode_gear_datagram(data), ('skeletal', 'weapon_r', path.decode()))
        self.assertIsNone(fake_peer.decode_gear_datagram(data[:-1]))
        self.assertIsNone(fake_peer.decode_gear_datagram(data[:6] + bytes([3]) + data[7:]))

    def test_rejects_foreign_packets(self):
        self.assertIsNone(fake_peer.decode(b'\0' * 64))
        self.assertIsNone(fake_peer.decode(b'DGCO'))

    def test_circle_speed(self):
        _, _, vel = fake_peer.circle_state((0, 0, 0), 3.0, 400.0, 300.0)
        self.assertAlmostEqual(math.hypot(vel[0], vel[1]), 300.0, places=3)

    def test_rejects_nonfinite(self):
        for bad in (float('nan'), float('inf'), 1e9):
            data = fake_peer.encode(1, 0, (bad, 0, 0), 0, 0, (0, 0, 0), 'x')
            self.assertIsNone(fake_peer.decode(data))

    def test_sequence_wrap(self):
        data = fake_peer.encode(0x100000000, 0, (0, 0, 0), 0, 0, (0, 0, 0), 'x')
        self.assertEqual(fake_peer.decode(data)['seq'], 0)

    def test_v4_extension_round_trip(self):
        data = fake_peer.encode(1, 2, (1, 2, 3), 0, 0, (0, 0, 0), 'x', flags=255,
                                session=11, target_session=22, consent=3, target_consent=4,
                                attack_id=5, attack_ack=6, damage=25, attack_kind=2,
                                bike_pos=(100, -200, 300), bike_rotation=(10, 20, -30),
                                jacket=6, trousers=5, cap_color=4, cap=0, health=75,
                                actions=7, weapon_type=2, shot_sequence=99,
                                world_time_of_day=21.5, world_relative_time=0.75,
                                world_weather=3, world_transition_rate=2)
        state = fake_peer.decode(data)
        self.assertEqual(state['bike_pos'], (100, -200, 300))
        self.assertEqual(state['bike_rotation'], (10, 20, -30))
        self.assertEqual(state['attack_id'], 5)
        self.assertEqual(state['target_consent'], 4)
        self.assertEqual(state['jacket'], 6)
        self.assertEqual(struct.unpack_from('<6I', data, 64), (11, 22, 3, 4, 5, 6))
        self.assertEqual(struct.unpack_from('<4BIf', data, 116), (6, 5, 4, 0, 2, 75))
        self.assertEqual(state['actions'], 7)
        self.assertEqual(state['weapon_type'], 2)
        self.assertEqual(state['shot_sequence'], 99)
        self.assertEqual(state['world_time_of_day'], 21.5)
        self.assertEqual(state['world_relative_time'], 0.75)
        self.assertEqual((state['world_weather'], state['world_transition_rate']), (3, 2))
        data = fake_peer.encode(2, 3, (1, 2, 3), 0, 0, (0, 0, 0), 'x',
                                flags=fake_peer.HAS_PAWN | fake_peer.WORLD_STATE,
                                world_time_of_day=6.25, world_weather=4)
        state = fake_peer.decode(data)
        self.assertEqual(state['flags'] & fake_peer.WORLD_STATE, fake_peer.WORLD_STATE)
        self.assertEqual(state['world_time_of_day'], 6.25)
        self.assertEqual(state['world_weather'], 4)

    def test_v4_rejects_invalid_extensions(self):
        cases = ({'jacket': 7}, {'trousers': 7}, {'cap_color': 7}, {'cap': 2},
                 {'damage': -1}, {'damage': 1001}, {'damage': 1}, {'attack_id': 1},
                 {'attack_kind': 3}, {'attack_kind': 2}, {'health': -1}, {'health': 100001},
                 {'bike_pos': (float('nan'), 0, 0)}, {'bike_rotation': (0, 0, float('inf'))},
                 {'flags': 8}, {'flags': 9}, {'flags': 2}, {'actions': 8}, {'weapon_type': 4},
                 {'world_time_of_day': float('nan')}, {'world_relative_time': float('inf')},
                 {'flags': fake_peer.HAS_PAWN | fake_peer.WORLD_STATE, 'world_time_of_day': 24.1},
                 {'flags': fake_peer.HAS_PAWN | fake_peer.WORLD_STATE, 'world_relative_time': -0.1},
                 {'flags': fake_peer.HAS_PAWN | fake_peer.WORLD_STATE, 'world_relative_time': 1.1})
        for extension in cases:
            with self.subTest(extension=extension):
                self.assertIsNone(fake_peer.decode(fake_peer.encode(1, 0, (0, 0, 0), 0, 0, (0, 0, 0), 'x', **extension)))

    def test_v4_attack_requires_every_consent_field(self):
        attack = dict(flags=17, session=11, target_session=22, consent=3, target_consent=4,
                      attack_id=5, attack_kind=2, damage=25)
        for missing in ('session', 'target_session', 'consent', 'target_consent', 'attack_id', 'flags', 'damage'):
            with self.subTest(missing=missing):
                invalid = attack | {missing: 0}
                self.assertIsNone(fake_peer.decode(fake_peer.encode(1, 0, (0, 0, 0), 0, 0, (0, 0, 0), 'x', **invalid)))

    def test_follow_approaches_and_stops(self):
        target = (2000.0, 0.0, 50.0)
        ghost, vel = fake_peer.follow_step((0.0, 0.0, 0.0), target, 0.1, 700.0)
        self.assertAlmostEqual(math.hypot(vel[0], vel[1]), 700.0)
        self.assertAlmostEqual(ghost[0], 70.0)
        self.assertEqual(ghost[2], 50.0)
        _, vel = fake_peer.follow_step((1800.0, 0.0, 0.0), target, 0.1, 700.0)
        self.assertEqual(vel, (0.0, 0.0, 0.0))
        ghost, _ = fake_peer.follow_step((0.0, 0.0, 0.0), (99999.0, 0.0, 0.0), 0.1, 700.0)
        self.assertLess(math.dist(ghost, (99999.0, 0.0, 0.0)), 300.0)

    def test_follow_spot_is_front_right(self):
        # Mesh yaw -90 means the character faces +X; right is +Y in Unreal.
        spot = fake_peer.follow_spot((0.0, 0.0, 10.0), -90.0)
        self.assertAlmostEqual(spot[0], 250.0)
        self.assertAlmostEqual(spot[1], 200.0)
        self.assertEqual(spot[2], 10.0)
        spot = fake_peer.follow_spot((0.0, 0.0, 0.0), 0.0)
        self.assertAlmostEqual(spot[0], -200.0)
        self.assertAlmostEqual(spot[1], 250.0)

    def test_host_mode_handshake(self):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as game:
            game.bind(('127.0.0.1', 0))
            game.settimeout(3)
            process = subprocess.Popen(
                [sys.executable, str(Path(fake_peer.__file__)), '--game',
                 f'127.0.0.1:{game.getsockname()[1]}', '--port', '0', '--duration', '1'],
                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
            try:
                packet, peer = game.recvfrom(512)
                self.assertEqual(fake_peer.decode(packet)['flags'], 0)
                game.sendto(fake_peer.encode(1, 0, (100, 200, 300), 0, 0, (0, 0, 0), 'Game'), peer)
                for _ in range(30):
                    packet, _ = game.recvfrom(512)
                    state = fake_peer.decode(packet)
                    if state['flags'] & fake_peer.HAS_PAWN:
                        self.assertEqual(state['pos'][2], 300)
                        break
                else:
                    self.fail('peer never sent a pawn after receiving the game state')
                for session, sequence in ((77, 9), (77, 9), (77, 8), (88, 1)):
                    game.sendto(fake_peer.encode_story(session, 2, 0x12345678, 0x87654321,
                                                       3, 4, 40, sequence), peer)
                for session, sequence in ((77, 12), (77, 12), (77, 11), (88, 1)):
                    game.sendto(fake_peer.encode_objective_progress(session, sequence, 'IND-JobData', 'IND3'), peer)
                stdout, stderr = process.communicate(timeout=3)
                self.assertEqual(process.returncode, 0, stdout + stderr)
                self.assertEqual(stdout.count('story session=77 sequence=9'), 1, stdout)
                self.assertNotIn('story session=77 sequence=8', stdout)
                self.assertIn('story session=88 sequence=1', stdout)
                self.assertEqual(stdout.count('objective session=77 sequence=12'), 1, stdout)
                self.assertNotIn('objective session=77 sequence=11', stdout)
                self.assertIn('objective session=88 sequence=1', stdout)
            finally:
                if process.poll() is None:
                    process.kill()
                process.communicate()


class StoryProtocolTest(unittest.TestCase):
    def test_story_version_matches_plugin(self):
        header = Path(__file__).resolve().parents[1] / 'src' / 'coop' / 'story.hpp'
        match = re.search(r'\bkStoryVersion\s*=\s*(\d+)\s*;', header.read_text(encoding='utf-8'))
        self.assertIsNotNone(match)
        self.assertEqual(fake_peer.STORY_VERSION, int(match.group(1)))

    def test_wire_format_and_round_trip(self):
        packet = fake_peer.encode_story(11, 2, 0x12345678, 0x87654321, 3, 4, 40, 9)
        self.assertEqual(fake_peer.STORY_SIZE, 32)
        self.assertEqual(packet[:4], b'DMST')
        self.assertEqual(fake_peer.decode_story_datagram(packet), {
            'episode': 2, 'session': 11, 'saved_signature': 0x12345678,
            'live_signature': 0x87654321, 'save_serial': 3, 'completed': 4,
            'unlocked': 40, 'sequence': 9,
        })

    def test_rejects_malformed_story_packets(self):
        packet = fake_peer.encode_story(11, 2, 1, 2, 3, 4, 5, 6)
        self.assertIsNone(fake_peer.decode_story_datagram(packet[:-1]))
        for offset, format_, value in ((0, '<I', 0), (4, '<H', 1), (7, '<B', 1),
                                       (8, '<I', 0), (24, '<H', 6), (28, '<I', 0)):
            with self.subTest(offset=offset):
                invalid = bytearray(packet)
                struct.pack_into(format_, invalid, offset, value)
                self.assertIsNone(fake_peer.decode_story_datagram(invalid))

    def test_observer_rejects_stale_sequences_and_accepts_new_sessions(self):
        observer = fake_peer.StoryObserver()
        packet = lambda session, sequence: fake_peer.encode_story(session, 2, 1, 2, 3, 4, 5, sequence)
        self.assertEqual(observer.accept(packet(11, 0xFFFFFFFE))['sequence'], 0xFFFFFFFE)
        self.assertIsNone(observer.accept(packet(11, 0xFFFFFFFE)))
        self.assertIsNone(observer.accept(packet(11, 0xFFFFFFFD)))
        self.assertEqual(observer.accept(packet(11, 1))['sequence'], 1)
        self.assertIsNone(observer.accept(packet(11, 0x80000001)))
        self.assertEqual(observer.accept(packet(12, 1))['session'], 12)


class ObjectiveProgressProtocolTest(unittest.TestCase):
    def test_wire_format_and_round_trip(self):
        packet = fake_peer.encode_objective_progress(11, 9, 'IND-JobData', 'IND3')
        self.assertEqual(fake_peer.OBJECTIVE_PROGRESS_SIZE, 112)
        self.assertEqual(packet[:4], b'DMOB')
        self.assertEqual(fake_peer.decode_objective_progress_datagram(packet), {
            'session': 11, 'sequence': 9, 'state': 2,
            'job_name': 'IND-JobData', 'objective_id': 'IND3',
        })

    def test_rejects_malformed_objective_packets(self):
        packet = fake_peer.encode_objective_progress(11, 9, 'IND-JobData', 'IND3')
        self.assertIsNone(fake_peer.decode_objective_progress_datagram(packet[:-1]))
        for offset, format_, value in ((0, '<I', 0), (4, '<H', 2), (6, '<B', 1), (7, '<B', 1),
                                       (8, '<I', 0), (12, '<I', 0)):
            with self.subTest(offset=offset):
                invalid = bytearray(packet)
                struct.pack_into(format_, invalid, offset, value)
                self.assertIsNone(fake_peer.decode_objective_progress_datagram(invalid))
        for offset, value in ((16, b'/' + packet[17:]), (64, b'A' * 48)):
            with self.subTest(offset=offset):
                invalid = bytearray(packet)
                invalid[offset:offset + 48] = value
                self.assertIsNone(fake_peer.decode_objective_progress_datagram(invalid))

    def test_observer_rejects_stale_sequences_and_accepts_new_sessions(self):
        observer = fake_peer.ObjectiveProgressObserver()
        packet = lambda session, sequence: fake_peer.encode_objective_progress(
            session, sequence, 'IND-JobData', 'IND3')
        self.assertEqual(observer.accept(packet(11, 0xFFFFFFFE))['sequence'], 0xFFFFFFFE)
        self.assertIsNone(observer.accept(packet(11, 0xFFFFFFFE)))
        self.assertIsNone(observer.accept(packet(11, 0xFFFFFFFD)))
        self.assertEqual(observer.accept(packet(11, 1))['sequence'], 1)
        self.assertIsNone(observer.accept(packet(11, 0x80000001)))
        self.assertEqual(observer.accept(packet(12, 1))['session'], 12)


if __name__ == '__main__':
    unittest.main()
