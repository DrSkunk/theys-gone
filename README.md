![Theys Gone](https://raw.githubusercontent.com/DrSkunk/theys-gone/main/docs/theys_gone.avif)

[![CI](https://github.com/DrSkunk/theys-gone/actions/workflows/ci.yml/badge.svg)](https://github.com/DrSkunk/theys-gone/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/DrSkunk/theys-gone?include_prereleases&sort=semver)](https://github.com/DrSkunk/theys-gone/releases)
[![Nexus Mods](https://img.shields.io/badge/Nexus_Mods-Theys_Gone-orange)](https://www.nexusmods.com/daysgone/mods/1019)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

**Theys Gone** is an experimental two-player co-op mod for **Days Gone
(PC)**. It runs as an ASI plugin inside the game. The host's save is the one
that counts: the joining player loads it, fights the host's enemies and helps
the host progress. Host and join sessions through Steam or your local network.

> [!IMPORTANT]
> This is **not** full campaign co-op. Each player still runs their own copy of
> the game. The joining player starts from the host's save and is resynced when
> the host's story moves on, but missions, inventory and loot are not mirrored
> live. Back up saves: the experimental guest sandbox only hooks some
> game-executable file operations; pre-existing mapped views and pending
> writes may bypass it. LAN UDP is unauthenticated; use it only on a trusted
> network.

## Features and limitations

- See your partner's movement, animation, held items and motorcycle; ride as
  their passenger, find them on the map or teleport nearby.
- Play on the host's save, fight host-owned enemies and follow the host's time
  and weather. Friendly fire requires both players to opt in each session.
- Experimental, outside the main use case: free roam (`FreeRoam=1`, chosen by
  the host) lets distant players simulate enemies in their own regions. A fight in progress
  can remain with its owner when players split or regroup. Guest-owned enemies
  attacking the host after regrouping are still unverified.
- Objective sync shares completed objectives live. It is on by default but
  experimental (tested on one job); the host can turn it off with
  `MissionObjectiveSync=0`. Starting and completing jobs still requires
  host-save catch-up.
- One-PC paired tests have shown Boozer and his bike as display replicas,
  story passenger-seat and stealth policies, mission weather, flashback
  hiding, and shared menu pause. These do not establish coverage for all
  missions or separate PCs.

Live mission state, inventory, pickups, doors and camp NPCs are not shared.
> [!WARNING]
> In the last two-PC test with a natural swarm, it did not appear for the
> joining player at all, while its attacks still hurt them. Enemies are now
> shown a different way, which fixed this for test-spawned Swarmers; a
> natural swarm has not been retested yet, so invisible enemies are still
> possible.

Up to 16 nearby hostile and friendly companion pawns share the stream limit.
Natural hordes are not shown to the joining player at all: their members are
crowd objects the enemy stream does not carry yet. Enemy melee damage is
estimated; real aimed attacks
and ranged enemy damage need further testing. Projectiles and hit effects,
motorcycle physics, fuel, damage and upgrades are not synchronized. Your
partner uses your outfit model with their chosen colors.

The [co-op roadmap](https://github.com/DrSkunk/theys-gone/blob/main/docs/COOP-ROADMAP.md)
is the current status, test scope and priorities.

## Requirements

- Days Gone on **Steam, build 19221447** (Patch 1.13, July 2025, which
  includes the free *Remastered* update). The mod checks the executable and
  disables itself on any other build, for example after a game update or on
  the `Classic` (1.07) beta branch. The *Broken Road* DLC modes have not been
  tested.
- Windows, or Linux / Steam Deck with Proton. It has been tested under Proton
  on a desktop Linux PC and a Steam Deck. Native Windows has not been tested.
- [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader)
  (x64) to load the plugin.
- Two PCs with the same mod version. Connect over a trusted LAN or through
  Steam. Two-account Steam sessions have been tested between separate
  machines; Internet/NAT traversal has not been independently verified.

## Install

1. **Back up your saves.** They are in `%LOCALAPPDATA%\BendGame\Saved\` on
   Windows. Under Proton they are in
   `steamapps/compatdata/1259420/pfx/drive_c/users/steamuser/AppData/Local/BendGame/Saved/`.
2. Download `TheysGone-<version>.zip` from
   [Nexus Mods](https://www.nexusmods.com/daysgone/mods/1019) or
   [GitHub Releases](https://github.com/DrSkunk/theys-gone/releases).
   Use **Manual Download** on Nexus; Vortex installation is not supported.
3. Install Ultimate ASI Loader x64 as `version.dll` in the game's
   `BendGame/Binaries/Win64/` folder, next to `DaysGone.exe`. Skip this step if
   you already have an ASI loader there, and don't overwrite other mods.
4. Copy `TheysGone.asi` from the zip into that same folder. No configuration
   file is needed; all settings have built-in defaults.
5. **Optional:** copy the zip's `BendGame/Content/Paks/pakchunk99-TheysGone_Brand_P.pak`
   into the matching folder under your game installation. This replaces the
   title and main-menu logos with Theys Gone branding; the mod works without it.
6. **Linux / Steam Deck only:** Wine must load the proxy `version.dll`. In
   Steam, open the game's *Properties → Launch Options* and set:

   ```sh
   WINEDLLOVERRIDES="version=n,b" %command%
   ```

   If you already have launch options, add to them instead of replacing them.

To verify a download:

```sh
gh attestation verify TheysGone-<version>.zip --repo DrSkunk/theys-gone
```

The release also includes a `.sha256` checksum file.

## Set up a session

Co-op is drop-in: once you load your game, you are hosting, and **WHO CAN
JOIN** decides who may join you. Sessions hold **two players**. **CO-OP** is in
the game's title menu and pause menu, drawn with the game's own widgets:

| Row | What it does |
|---|---|
| **INVITE FRIEND** | Opens Steam's invite dialog for your game |
| **JOIN GAME** | Lists friends' games and LAN hosts; also **FIND PUBLIC GAMES** |
| **WHO CAN JOIN** | **FRIENDS** (default), **INVITE ONLY** or **PUBLIC**; saved to `TheysGone.ini` |
| **TELEPORT TO PARTNER** | While playing together |
| **LEAVE SESSION** / **END SESSION** | Guest leaves, or host ends it for both |
| **PLAYER SETTINGS** | Colors, cap, passenger and friendly fire; see below |

To play together:

1. **Host:** load your game. Steam friends can now join you; to choose who
   joins, set **WHO CAN JOIN** to **INVITE ONLY** and use pause →
   **CO-OP → INVITE FRIEND** or the Steam overlay.
2. **Guest:** accept the Steam invite, or choose **CO-OP → JOIN GAME** and pick
   the host, from the title menu or while playing. On the title menu the game
   starts onto the host's save as soon as it arrives; if it does not,
   **START GAME** does the same.

Joining someone closes your own session. While you play on a host's save,
your own session does not reopen until you are back on the main menu (see the
save sandbox below).

When a session ends, the guest gets one message saying why: the host ended
it, the host stopped responding (15 s without traffic), the host could not be
reached (20 s after joining), or the guest left. A guest on the host's save
then returns to the main menu after 10 s, because nothing done on that copy is
kept. A few seconds later the menu should offer your own save again; until then
CONTINUE and LOAD GAME wait. Recovery with different host and guest saves was
exercised on one PC over LAN: the guest's guarded files stayed unchanged and
its prior story progress returned. Other save contents and separate-PC
recovery still need testing. Back up saves before playing. You can join again
from your own game later.
While on the host's save, use **CO-OP → LEAVE SESSION** and allow the automatic
return rather than the pause menu's native **QUIT TO MAIN MENU**. The native
return path with different host and guest saves has not been verified.

### LAN

With Steam running, LAN players use the same steps: Steam routes local traffic
directly. Without Steam, choose **HOST LAN GAME** on one PC; the other PC
finds it under **JOIN GAME**.

For automatic LAN hosting/joining instead of choosing in the menu, create a
text file named `TheysGone.ini` next to `TheysGone.asi` (or edit it if
**PLAYER SETTINGS** already created one), set `Transport=udp` and configure:

**Host:** leave `PeerHost` empty.

```ini
[Coop]
Port=27777
Transport=udp
PeerHost=
PlayerName=Host
```

**Joining player:** set `PeerHost` to the host's LAN IP address or hostname.

```ini
[Coop]
Port=27777
Transport=udp
PeerHost=192.168.1.50
PeerPort=27777
PlayerName=Partner
```

- Allow inbound **UDP 27777** (or your `Port`) through the host's firewall,
  for example on Linux with ufw:
  `sudo ufw allow from 192.168.1.0/24 to any port 27777 proto udp`.
  **Never** forward this port to the Internet: the protocol has no encryption
  or authentication.
- With the host's `HostSave=1` and an active guest sandbox, the host's save
  transfers automatically; see below.
- When a host ends a borrowed-save session, an automatic LAN guest leaves the
  session so its sandbox can release; rejoin manually to reconnect. This path
  has not yet been live-tested.
- Settings are read when the game starts. Restart after editing
  `TheysGone.ini`;
  switching sessions from CO-OP does not require a restart.

#### Playing on the host's save

With `HostSave=1` (the default), the host's save is the one that counts.
This is the host's choice; the joining player follows it automatically:

1. The host loads their game. A snapshot of their saves is sent to the guest.
2. The joining player connects from the title or pause menu. If the save
   guard starts successfully, guest save writes go to a throw-away sandbox
   (`TheysGone-guest-saves`), reset each time it is activated.
3. The host's save is downloaded (a few seconds for about 7 MB on a LAN) and
   loaded. If the joining player is already in the game, it reloads in place.
   They spawn next to the host.
4. Each time the host saves, the host's story state (jobs and missions) is
   compared. If the joining player's story differs, they download the new save
   and are reloaded onto it. Catch-up is deferred while the host is running a
   story mission and waits for a later host save.

Before activating, the guard attempts read-sharing locks on existing local
save files. If it cannot acquire them, the join is blocked. These locks do not
establish complete save protection; keep backups.

> [!WARNING]
> If the sandbox cannot start, the joining player leaves the session at once
> and sees *Join blocked: the save sandbox failed*; their real saves are not
> used for co-op. This has passed one lab test on a single PC; keep backing up
> saves and check `TheysGone.log` for
> `save guard: guest save sandbox active` after joining. If the host's save
> fails verification or installation, the join is cancelled; an in-game guest
> attempts to return to the title with its sandbox active until it is safe to
> release. If the game says your saves cannot be prepared for the main menu,
> quit to desktop before retrying. With the latest guard changes, a fake-host
> lab test recovered the guest's own save; recovery with a different host's
> save, Steam and two PCs is unverified.

With the sandbox active, guest progress is disposable, including after the
host leaves, until the guest is back on the main menu. To play on separate saves
instead, the host sets `HostSave=0` in its `TheysGone.ini`. A cached snapshot
can lag a recent host save, so check progress after a transfer. A guest that
joins during a host story mission gets the host's save from before the mission
and catches up at the host's first save after it.

When the host fast travels, a guest within 400 m of the host travels along
and arrives beside it with its bike (`FollowTravel=1`, one-PC lab only). A
guest farther away gets a notice and can press F7; a long teleport waits
beside the host until the ground there has loaded, which took up to 48 s in
the lab. Either player can sleep: a bed or bedroll moves the clock to
the next dawn or dusk for both players (one-PC lab only). During a host
mission, a guest's sleep does not move the host's clock.

### Steam sessions (experimental)

> [!WARNING]
> Two-account Steam sessions reached gameplay on separate machines, but
> host-save transfer, invite acceptance and newer gameplay paths over Steam
> remain unverified. Internet/NAT traversal has not been independently verified.

Steam mode uses Steam Networking, so it does not require manual port
forwarding. Steam provides authenticated, encrypted transport and can use
NAT traversal or relaying. Actual Internet-path behavior has not been
independently verified. Leave `Transport=menu` (the default):

```ini
[Coop]
Transport=menu
PlayerName=
Visibility=friends
```

- Each player in gameplay owns a two-slot Steam lobby that Steam friends can
  join, unless **WHO CAN JOIN** or `Visibility` says otherwise. An invite-only
  lobby is hidden from the JOIN GAME list; accepting a Steam invite has not
  been verified in a two-PC test yet.
- **START GAME** on the title menu invokes the game's normal Continue action
  on this PC. It does not remotely start the other player's game.
- Steam persona names are used by default. Joins, departures and errors
  appear as one line in the CO-OP menu and as native HUD notifications during
  gameplay.

#### Spacewar (optional, untested)

By default the mod uses the game's own Steam connection, so lobbies belong to
Days Gone. `SteamApp=spacewar` instead runs the lobby under Spacewar (app 480),
Valve's public test app, through a second copy of the Steam API. It is meant
for a copy of the game that runs without its own Steam connection, for
example one started outside Steam. Spacewar lobbies are separate from Days
Gone lobbies. The executable must still be the supported build.

1. Add `SteamApp=spacewar` under `[Coop]` in `TheysGone.ini` next to the .asi
   (create the file if it does not exist), and keep the Steam client running.
2. On first use the mod copies the game's `steam_api64.dll` next to the game
   executable as `steam_spacewar.dll`. If the game has no `steam_api64.dll`, or
   the folder is not writable, place a copy of one (from any Steamworks game)
   there under that name yourself; a file you put there is always used as-is.
   Delete `steam_spacewar.dll` to undo.

Both players must use the same `SteamApp`: Spacewar players only see Spacewar
lobbies. This mode has not been tested in a paired session yet.

Only traffic from the other lobby member is accepted. `Port` and `PeerHost`
do not control Steam connections. Epic Online Services is not implemented.
The lobby owner is the host: their save, story and (in standard mode) enemies
are authoritative.

## Controls

| Action | Keyboard / mouse | Gamepad (XInput) |
|---|---|---|
| Player settings | CO-OP → **PLAYER SETTINGS** in the title or pause menu | Same |
| Join or leave the partner's bike | F9 | View/Back + X |
| Teleport next to the partner | F7 (`TeleportKey`), or pause menu → CO-OP → TELEPORT TO PARTNER | Pause menu → CO-OP → TELEPORT TO PARTNER |

The game window must be focused for the shortcuts. Session hosting/joining
and player settings are in the native title/pause **CO-OP** menu.

While a partner is connected, the weapon/crafting wheel stays usable but its
slow-motion request is removed without intentionally changing focus or combat
slow motion.
Normal weapon-wheel slowdown returns when playing alone, including when a
partner disconnects while the wheel is still open. This is experimental:
paired testing on one PC passed; separate-PC and actual focus/combat overlap
are still untested.

While connected, opening the native pause menu, map or inventory keeps
gameplay running unless **both players** have one of these menus open.
Closing either player's menu resumes gameplay. When the partner disconnects,
normal single-player pausing returns. The weapon wheel does not count as a
pause request. Both players need the same mod
version. In one lab test a tutorial paused only the host; other scripted
pauses remain unverified.

On a **Steam Deck**, the mod reads XInput, not Steam Input actions. If the
View/Back + X shortcut does nothing, pick the *Gamepad With Joystick Trackpad*
template under *Controller Settings → Current Layout → Templates*.

### Player settings

Open **CO-OP → PLAYER SETTINGS** in the title or pause menu (the row is on the
CO-OP page and in the lobby, above **BACK**). Each row shows its current value;
select it (Enter, A or click) to cycle to the next one:

- **JACKET**, **TROUSERS**, **CAP COLOR**: Original, Crimson, Ocean, Forest,
  Sand, Charcoal or Violet. Your partner sees your colors.
- **CAP**: ON/OFF.
- **ALLOW A PASSENGER**: ON/OFF, whether your partner may ride on your bike.
- **FRIENDLY FIRE** (pause menu, only while a partner is connected): select once to see
  *PRESS AGAIN TO ENABLE*, again for *ON - LETHAL*; one press turns it off.

Changes are saved automatically to `TheysGone.ini` next to the .asi, which is
created if needed, except friendly fire: it is never saved, and both players
must enable it each session. The CO-OP status text shows the friendly-fire
state, save-transfer status and errors. Motorcycles and the host's enemies are
always synced.

This page replaced the former F8 overlay. One lab test on a single PC covered
it in the pause menu; the title-menu page and gamepad use are untested.

### Passenger riding

The driver needs **ALLOW A PASSENGER: ON** in **PLAYER SETTINGS**. The driver
gets on their bike and stops. The passenger walks up
to it and holds the game's own interact button on the **Ride with
&lt;partner&gt;** prompt (F9 also works). The passenger is attached to the bike
as a visual rider, and it isn't the game's own two-seat vehicle code, so there
is no mount animation. Saving is blocked while riding. In the latest two-PC
test the passenger could still attack, the held weapon looked misplaced, and
the **Get off** prompt did not show; press F9 or View + X to dismount. An exit is refused when there is no safe ground to
stand on.

During story missions where a character rides on the driver's bike (Lisa,
Sarah, Boozer) or the driver rides on theirs, the seat is kept for the story:
the prompt does not appear, and a partner already riding is let off. Which
missions do this comes from the mission catalog; only `OBR` has been tested.

## Configuration reference

No configuration is needed. **PLAYER SETTINGS** saves your preferences to
`TheysGone.ini` next to the .asi; the file is optional, and INIs from older
versions still work.

The host decides the session options and the joining player follows them
automatically: `HostSave` (the host's shared save, default `1`; `0` for
separate saves), `MissionObjectiveSync` (default `1`, experimental, requires
`HostSave=1`) and `FreeRoam` (default `0`, experimental). Other keys, such as
`PartnerMarker=0` to hide the partner's minimap and world-map marker, are
per-player. Both players need the same mod release and, if changed, the same
`SteamApp`. See [advanced settings](docs/DEVELOPMENT.md#advanced-settings)
for every key.

## Troubleshooting

The plugin writes `TheysGone.log` next to itself. Review and redact player
names, account IDs, IP addresses and local paths before sharing it. A healthy
start looks like this:

```text
Theys Gone … starting (protocol v16)
ProcessEvent hook installed
GNames via pointer at rva 0x…, … names
network: UDP port 27777 open
peer Partner (…) connected
avatar: spawned …
```

| Symptom | Likely cause |
|---|---|
| No log file | The ASI loader isn't loading. Check `version.dll` and, on Proton, the `WINEDLLOVERRIDES` launch option |
| `FATAL: unsupported DaysGone.exe` | Wrong game version. The mod disables itself; wait for an updated release |
| `Join blocked: the save sandbox failed` | The guest left the session to protect its saves. Check the `save guard:` lines in the log, or ask the host to set `HostSave=0` for separate saves |
| Never connects | Wrong `PeerHost`/port, firewall, a mod version mismatch, or a player hasn't loaded a save |
| Connected but no partner visible | You are far apart (try F7), or the partner just loaded and the avatar is being rebuilt (wait about 5 seconds) |

Any `FATAL` line means the mod switched itself off and the game keeps running
normally.

## Uninstall

Close the game and delete `TheysGone.asi`, `TheysGone.ini` (if present) and the
`TheysGone*.log`/`.txt` files. Remove `version.dll`, and the launch option,
only if no other mod uses the ASI loader.
Delete `BendGame/Content/Paks/pakchunk99-TheysGone_Brand_P.pak` to restore
the original logos. If you enabled Spacewar, delete `steam_spacewar.dll` too.

Upgrading: both players must run the same release. Releases that change the
network protocol cannot connect to older ones; the changelog marks these as
breaking changes.

Upgrading from the older *Days Gone Together* builds: delete the old
`DaysGoneTogether.*` files first. Settings are not migrated, and old builds
cannot connect to Theys Gone.

## How it was built

The mod is a C++20 DLL that hooks Unreal Engine 4's `UObject::ProcessEvent`
and uses reflection to drive the game. The optional branding pak loads
alongside the original game files. See
[how it works](https://github.com/DrSkunk/theys-gone/blob/main/docs/HOW-IT-WORKS.md)
for the design and reverse engineering.

**Use of AI:** most of this project was developed with AI coding assistants
(GitHub Copilot and large language models). That covers code, the static and
runtime analysis of the game, tests and documentation. A human chose the
goals, reviewed the results and tested the mod in the real game. AI output
can contain mistakes: check claims against the code and your own tests, and
report anything wrong.

## Development

Building, testing and releases are covered in the
[development guide](https://github.com/DrSkunk/theys-gone/blob/main/docs/DEVELOPMENT.md).
Contributions are welcome; see
[CONTRIBUTING.md](https://github.com/DrSkunk/theys-gone/blob/main/CONTRIBUTING.md).

The save file research and the save editor (CLI and browser) live in the
separate [days-gone-save-editor](https://github.com/drskunk/days-gone-save-editor)
repository.

## Legal

Days Gone is © Sony Interactive Entertainment, developed by Bend Studio. This
is an unofficial fan project, not affiliated with or endorsed by Sony or Bend
Studio. You need your own copy of the game. The branding pak contains modified
logo textures; underlying game artwork remains the property of its owners.

The mod's code is licensed under the [MIT License](LICENSE); that license does
not grant rights to underlying game artwork.
