# Changelog

## [0.7.0](https://github.com/DrSkunk/theys-gone/compare/v0.6.0...v0.7.0) (2026-12-15)


### ⚠ BREAKING CHANGES

* materials datagram version 2 and the new default enemy display need the same mod version on both PCs.
* enemy event datagram version 2; both players need the same build.
* the state protocol is now version 16; peers on older versions cannot join.
* guest sleep passes time for both players (protocol v15)
* co-op sync for flashlights, story, catch-up and fast-travel regroup
* drop-in Steam hosting and a clean guest session end (protocol v14)
* protocol v13; state flag bit 15 is now kPawnEnemies, so v12 peers cannot connect.
* F8 and View/Back + Y no longer open a settings overlay; use CO-OP > PLAYER SETTINGS.
* protocol v12 cannot connect to v11 releases.

### Features

* co-op sync for flashlights, story, catch-up and fast-travel regroup ([2075faa](https://github.com/DrSkunk/theys-gone/commit/2075faa8ea8772349ff8f5df7b1c01a914f35fee))
* **debug:** host and join Steam lobbies from debug commands ([7cc501d](https://github.com/DrSkunk/theys-gone/commit/7cc501d67c3e851c733b3115579d2a152bd14887))
* drop-in Steam hosting and a clean guest session end (protocol v14) ([2d065fd](https://github.com/DrSkunk/theys-gone/commit/2d065fdd004589df206f96d6c6ad036b2467306c))
* guest sleep passes time for both players (protocol v15) ([c10234c](https://github.com/DrSkunk/theys-gone/commit/c10234cea797b89216abf71daf355c272de37a31))
* host decides session options; ship without an INI (protocol v12) ([dddd44a](https://github.com/DrSkunk/theys-gone/commit/dddd44a90cf3fb06f9c1350ad5b029ef9ac05585))
* **lab:** add opt-in Windows exit diagnostics ([9dffe8d](https://github.com/DrSkunk/theys-gone/commit/9dffe8dd1d158748cf6fb2e83f056fd46ce33292))
* **lab:** add the native-join scenario ([ed0e09a](https://github.com/DrSkunk/theys-gone/commit/ed0e09a0801cfa234cd23654ec19f281c9cf9d54))
* **lab:** scripted two-game co-op scenarios with PASS/FAIL results ([5d4cb78](https://github.com/DrSkunk/theys-gone/commit/5d4cb78affb55b34e84d86615fe4802f73862d62))
* **lab:** sleep and standin scenarios ([30f4f03](https://github.com/DrSkunk/theys-gone/commit/30f4f03738306da057ccdb4ff634234e5fc81e65))
* move player settings into the native CO-OP menu ([accc66e](https://github.com/DrSkunk/theys-gone/commit/accc66e78015184b19138123b568ea5968cfd67e))
* **research:** add anim-mirror probe for animation-input sync ([8bfeaf3](https://github.com/DrSkunk/theys-gone/commit/8bfeaf35a2a1f2c666a7d1587e08ea19b94972eb))
* **research:** add node and pawn modes to the anim-mirror probe ([a170972](https://github.com/DrSkunk/theys-gone/commit/a170972b5669cf57c037e37a0d4922560ab65cd9))
* **research:** add scripted counter attempts to the anim-mirror probe ([15de591](https://github.com/DrSkunk/theys-gone/commit/15de5918f20777da8e9c4b02104cedc07558d1cb))
* **research:** allow debug sessions during missions with DebugInMissions ([2243520](https://github.com/DrSkunk/theys-gone/commit/2243520ef687ddc81c1fc19657e12b60048d9efc))
* **research:** gate stand-in counter notifies on the attack's target ([7d79680](https://github.com/DrSkunk/theys-gone/commit/7d7968060fb832e8e0ea92115c6ca977dfc39689))
* **research:** handle native join teardown ([b09bb7a](https://github.com/DrSkunk/theys-gone/commit/b09bb7a6da9b901f731aae122859f89e0fcfa3b2))
* **research:** inspect guest skin cache state ([ea2c171](https://github.com/DrSkunk/theys-gone/commit/ea2c1715b2e34785dacb12f28fbfcfd37e43a5ba))
* **research:** measure stand-in damage in the anim-mirror probe ([864f7ef](https://github.com/DrSkunk/theys-gone/commit/864f7efd62c973f9d87593e455c3ad202a32a2e4))
* **research:** probe horde actor POI steering ([4d5346b](https://github.com/DrSkunk/theys-gone/commit/4d5346bc5130e68cd2a5cf73dd77c38d21be9bc7))
* **research:** probe native crowd manager placement ([1724a35](https://github.com/DrSkunk/theys-gone/commit/1724a35cc95f510fcffb3bae814549a31d6c72c4))
* **research:** probe reversible horde POI steering ([82f85f8](https://github.com/DrSkunk/theys-gone/commit/82f85f871d2e22fd7fc28815a5fc7e6c584fc285))
* **research:** read woken horde members with wake-horde members and promote ([1b2d493](https://github.com/DrSkunk/theys-gone/commit/1b2d493637be05cf1a839a1bcb57b80ff56297be))
* **research:** replay enemy attacks and grapples as slot montages ([9aa39e1](https://github.com/DrSkunk/theys-gone/commit/9aa39e18a3cdc041a2adb2b8a2665d3cfd8f3be1))
* **research:** set a woken horde member on fire with wake-horde burn ([262cd6d](https://github.com/DrSkunk/theys-gone/commit/262cd6d2999fa7df68f1efe116981bacc433a5be))
* **research:** spawn natural enemies with spawn-types and spawn-horde ([3a92d36](https://github.com/DrSkunk/theys-gone/commit/3a92d3655cf67f04cafad571050910f109cb8588))
* **research:** split the movement request into its own probe option ([c20165f](https://github.com/DrSkunk/theys-gone/commit/c20165f8049977449a4c227cc34711fccdcb686f))
* **research:** stream up to 64 enemies as stand-ins ([ea58d4a](https://github.com/DrSkunk/theys-gone/commit/ea58d4a022042d57d8a3172914fee5cfc8c63347))
* **research:** trace and mute the stand-in's anim notifies ([5d40810](https://github.com/DrSkunk/theys-gone/commit/5d408104f3a1a291ec117c8a333cee8c6c461e14))
* **research:** trace hits, death and loops in the anim-mirror probe; list manual checks ([d1de6ee](https://github.com/DrSkunk/theys-gone/commit/d1de6ee97e8f3623a96363ea1ea6dde3958a2d1d))
* **research:** wake a world horde through its hibernate generator ([26bce36](https://github.com/DrSkunk/theys-gone/commit/26bce3660ba405723f5272e930e713736a9c7047))
* **research:** wake-horde and close-tutorial debug commands ([293c130](https://github.com/DrSkunk/theys-gone/commit/293c1301b0337327b701380fc522aefe32650908))
* **save:** block a guest whose save sandbox cannot start ([3b9cacd](https://github.com/DrSkunk/theys-gone/commit/3b9cacd70067e46186dfd225f6271caf6ff3aba2))
* send enemy looks and materials for every enemy ([876e596](https://github.com/DrSkunk/theys-gone/commit/876e5962a7c933387c50079a10d7c6d76ffb320d))
* show enemies as pawn stand-ins behind [Research] PawnEnemies ([fa997a8](https://github.com/DrSkunk/theys-gone/commit/fa997a8cc3a98f62649901673266b7abbda72020))
* show enemies as pawn stand-ins by default and send their colours ([6ac9348](https://github.com/DrSkunk/theys-gone/commit/6ac934845e7cba81bef5259938a661c5aa4da20e))
* show the host's objective and a cutscene notice on the guest's HUD ([e8d0242](https://github.com/DrSkunk/theys-gone/commit/e8d024250d6e02ac47cfc4e0242430543bb3b6b4))
* synchronize tutorials and add a research horde display ([cc71601](https://github.com/DrSkunk/theys-gone/commit/cc716012c70472f9b91b222a30e973b67ad27cbd))
* **tools:** add two-PC test tooling ([0516a09](https://github.com/DrSkunk/theys-gone/commit/0516a09ae10c75627e761918c5df73631626c29d))


### Bug Fixes

* adapt the save pull window to the link ([a1d3975](https://github.com/DrSkunk/theys-gone/commit/a1d397529af65ba3ed3ab9649b7e50ae6bd5d865))
* **debug:** measure crowd components at their own location in crowd-probe ([55aee62](https://github.com/DrSkunk/theys-gone/commit/55aee62dc655516fbde9ef6c81c647cab2999468))
* **enemies:** gate damage on streamed targets ([74309ae](https://github.com/DrSkunk/theys-gone/commit/74309ae6f25f33bd62c707070f127015ddc99a72))
* **enemies:** wait for assets to finish loading before use ([a3ca447](https://github.com/DrSkunk/theys-gone/commit/a3ca4475e6fc060a10a0f383214b7ba5995bbf85))
* hide sandbox sources after handle renames ([c5cb328](https://github.com/DrSkunk/theys-gone/commit/c5cb3285499ef60424c1aeecdb2157235e11bb3d))
* keep the job manager lookup instead of scanning every story sample ([4809915](https://github.com/DrSkunk/theys-gone/commit/4809915925e67e98f7639ea3fc5ff4fa656eaa4e))
* **lab:** fail fast on the startup stall instead of waiting 600 s ([e618d65](https://github.com/DrSkunk/theys-gone/commit/e618d65080ecde62fe182fe5836a68a0dd9c6ea5))
* **lab:** give each sandboxed game its own Steam user ([3a91a42](https://github.com/DrSkunk/theys-gone/commit/3a91a424086c3b41ea1447ff7206aced460d328f))
* **lab:** keep each game's log across restarts ([327423c](https://github.com/DrSkunk/theys-gone/commit/327423c1b9b67c3629c51ee4b71a7a607d003df6))
* **lab:** reach LAN hosts from sandboxed guests through the pasta gateway ([64cfcbc](https://github.com/DrSkunk/theys-gone/commit/64cfcbcf12405284552b17f57a046abb6f8213b6))
* **lab:** refuse scenarios while another game is running ([46fbcc0](https://github.com/DrSkunk/theys-gone/commit/46fbcc0b0f21fd4d7b1f489bd74eefcdbc8c7ea8))
* **lab:** report recorded shutdown crashes ([4bdb2d2](https://github.com/DrSkunk/theys-gone/commit/4bdb2d2e0bd9bef9bbcba0bbdfd8bbb2ad472bf9))
* **lab:** retain clones without verified clean exit ([cdda8ff](https://github.com/DrSkunk/theys-gone/commit/cdda8ff60e46d3e20321e6303f717c0c20fbe1ea))
* match FName numbers in FindClass and FindChild; correct stand-in findings ([85a3d06](https://github.com/DrSkunk/theys-gone/commit/85a3d06b54d5aca6597bd3f34d0e97a0133ed57d))
* match FName numbers in FindObject; add asset-refs ([f1c7c2f](https://github.com/DrSkunk/theys-gone/commit/f1c7c2f84dc4d42941cca29c18507333cf709ee5))
* pace save transfer pulls so Steam's send queue does not overflow ([bb9d14a](https://github.com/DrSkunk/theys-gone/commit/bb9d14a220b1cec252057281201d6e514648c438))
* preserve deleted sandbox names on failed operations ([d5a9e20](https://github.com/DrSkunk/theys-gone/commit/d5a9e206234e4a7ef4183dea2c8767e9cb368fba))
* protect guest saves and expand co-op lab coverage ([53bf3e1](https://github.com/DrSkunk/theys-gone/commit/53bf3e1dbcba413efeab576471663ceab625d164))
* protect guest saves during session recovery ([975843b](https://github.com/DrSkunk/theys-gone/commit/975843b4d9eef7afea7ed1a72a87098bfc7af2fe))
* recognise pooled pawns by their pool flags, not a missing controller ([90c12ce](https://github.com/DrSkunk/theys-gone/commit/90c12ce68d9edb1ecc35e61b1f5818af90dd2ab0))
* **research:** accept the root-set bit check and slow settled corpse poses ([7823bae](https://github.com/DrSkunk/theys-gone/commit/7823baea805598ad3c1a17e3ccb4f41566608a04))
* **research:** disable unsafe horde POI probes ([3761ae4](https://github.com/DrSkunk/theys-gone/commit/3761ae4ea16b1c3fe009f44ee40bcea658a7b651))
* **research:** drop poses for acknowledged stand-ins and show corpses from poses ([099697d](https://github.com/DrSkunk/theys-gone/commit/099697d330944217a43fae4602227e41243271bf))
* **research:** find stand-in weapons from the pawn instead of scanning ([3bf62a3](https://github.com/DrSkunk/theys-gone/commit/3bf62a3a1e6e07fcea033fe1260cd843ee24ddee))
* **research:** hold loaded attack sequences and try the latent loader ([756ff2a](https://github.com/DrSkunk/theys-gone/commit/756ff2af1b8b614f42e6b49d5080a1d58e36c1fb))
* **research:** keep sending poses for corpses beyond the nearest 16 ([3743b4f](https://github.com/DrSkunk/theys-gone/commit/3743b4f6455cfa5dd9dc486b110e98c5ea171749))
* **research:** keep the new pool rule behind PawnEnemies ([ead6352](https://github.com/DrSkunk/theys-gone/commit/ead63525c2a3bd7b0babc4191e5c8a49b86e5e58))
* **research:** log horde group members in wake-horde scan ([86ee04e](https://github.com/DrSkunk/theys-gone/commit/86ee04e1b24458334d7b84caed207c4fe5d21189))
* **research:** preserve local streaming during listener tests ([947c0c5](https://github.com/DrSkunk/theys-gone/commit/947c0c5c93d53f57bb7608574e58d0a2623aa81a))
* **research:** share one weapon scan among stand-ins spawned together ([f5663b5](https://github.com/DrSkunk/theys-gone/commit/f5663b5af4f9b9965adc4655c930ee5c600f5f88))
* show promoted horde pawns and stop unseen crowd hits reaching the guest ([725099c](https://github.com/DrSkunk/theys-gone/commit/725099c3a70abbc554e5865c825a5e443a8f7c58))
* **test:** register lab modules before loading on Python 3.12 ([db7dbeb](https://github.com/DrSkunk/theys-gone/commit/db7dbeb886617938678b3f2460f9c590d729f8aa))
* **ui:** close the pause menu for teleport and name START GAME ([441863b](https://github.com/DrSkunk/theys-gone/commit/441863be105592a1be50be823b9e7e05cd93a579))
* **ui:** redraw the title highlight and show the leave notice ([c332293](https://github.com/DrSkunk/theys-gone/commit/c33229328d5cd70f0e6391b23f06ec3a80f30069))


### Documentation

* add a status page published with GitHub Pages ([c5f886b](https://github.com/DrSkunk/theys-gone/commit/c5f886bf7ea4d080cf0b52408984e937bad39122))
* add native replication spike to roadmap ([8ccc8e5](https://github.com/DrSkunk/theys-gone/commit/8ccc8e53dee2dc6877e7ac4f736f2aa0b1e717f3))
* add start points, done criteria and a test ladder ([5451e0b](https://github.com/DrSkunk/theys-gone/commit/5451e0bdbc3ea52cdfc6d441e0e16e369b50549e))
* add thread sample of the lab startup hang ([f6a3d4e](https://github.com/DrSkunk/theys-gone/commit/f6a3d4e4fa6c712369319cc90d134a47505a04fe))
* adopt coop-anything's verify-then-claim QA method ([8f84bbe](https://github.com/DrSkunk/theys-gone/commit/8f84bbe25c6e81996ab5d0f078842f45c040a634))
* allow dedicated test PCs through twopc prep and restore ([ed1c0c8](https://github.com/DrSkunk/theys-gone/commit/ed1c0c803377262bd9b8a1ad97b35ded316c9355))
* consolidate co-op status and roadmap ([#24](https://github.com/DrSkunk/theys-gone/issues/24)) ([93f0b7a](https://github.com/DrSkunk/theys-gone/commit/93f0b7ae4085ec8fb5625cbad5f06647bec0f1cc))
* correct the story catch-up QA level to two-PC ([86564ad](https://github.com/DrSkunk/theys-gone/commit/86564ad2fc9f9be75fa355f32851c16804fef674))
* document the two-PC tooling and anonymize the Steam run ([bec1295](https://github.com/DrSkunk/theys-gone/commit/bec12950480f5cb4debd3105b002ada51016b798))
* focus on joining the host's save and remove stale content ([cc0400b](https://github.com/DrSkunk/theys-gone/commit/cc0400b887dc05bc7f03c76c00d97cdc20500818))
* map crowd manager control surface ([876747e](https://github.com/DrSkunk/theys-gone/commit/876747e05b8db51a7e082f25abb2653d1889ed3c))
* mark the branding pak install step optional ([aab1a20](https://github.com/DrSkunk/theys-gone/commit/aab1a205c0fa4e7c9c05db0b5e0e513d49245c04))
* match the README's sample UDP log line ([f92dd4f](https://github.com/DrSkunk/theys-gone/commit/f92dd4fb1e24aae9afbee2a3d6ec8da345b9c71f))
* name the archives of the sequence-loading runs ([9658f06](https://github.com/DrSkunk/theys-gone/commit/9658f06bc4db518e242dbb73bd024cf562ac9430))
* record crash recovery and dressed stand-ins on two PCs ([afbcbf0](https://github.com/DrSkunk/theys-gone/commit/afbcbf00bb0168712218f7093bf6d8e8334749a7))
* record host crash inspection limits ([e1f6913](https://github.com/DrSkunk/theys-gone/commit/e1f6913d320305f981b808586aacc970af70b631))
* record latest one-PC co-op regressions ([db268e3](https://github.com/DrSkunk/theys-gone/commit/db268e306ccc0d27d59967ac3d3e3df079bb6abd))
* record native Steam join results ([ac3266f](https://github.com/DrSkunk/theys-gone/commit/ac3266f1f097c5e967d70bef11d4abe4a8675704))
* record Proton exit supervisor controls ([ebb3558](https://github.com/DrSkunk/theys-gone/commit/ebb35589459d980d93693020b92569b51260fc57))
* record shared sleep, mutation twins and the stand-in attack fix ([f288147](https://github.com/DrSkunk/theys-gone/commit/f2881474e1aacab7e8e1b2756c806798b2aeab5f))
* record sleep, teleport and tutorial-pause lab findings ([280c3e7](https://github.com/DrSkunk/theys-gone/commit/280c3e778a0238e1382374713ce0f9f5fcbd1992))
* record split-verdict coop run and reset roadmap ([860851f](https://github.com/DrSkunk/theys-gone/commit/860851f10eea0a9b6b6a5ffe85e0414914ce75a2))
* record split-verdict coop runs, host fault and startup hang ([0e6067e](https://github.com/DrSkunk/theys-gone/commit/0e6067e02518ce40aaca3f27c7f32cfa141de675))
* record Steam drop-in/out, crash recovery and save pacing evidence ([eda3485](https://github.com/DrSkunk/theys-gone/commit/eda3485190745d633fce89c1df4d2753d73ba2a7))
* record successful story recovery run ([d4b0ecf](https://github.com/DrSkunk/theys-gone/commit/d4b0ecfc2d105aa843a90512cc885f2428597d32))
* record supervised co-op revalidation ([c5bee5f](https://github.com/DrSkunk/theys-gone/commit/c5bee5fd4e43c82280048f803b13bbb925c8e0db))
* record supervised horde revalidation ([73bcde8](https://github.com/DrSkunk/theys-gone/commit/73bcde8bc3c35cd1960b6de261b00e78b2d6de13))
* record the 2026-11-06 lab run of the join block and native settings ([b5a4f4e](https://github.com/DrSkunk/theys-gone/commit/b5a4f4e608f6d7908827e57745a185de5dfc358f))
* record the first two-PC Steam baseline of the core loop ([6068e74](https://github.com/DrSkunk/theys-gone/commit/6068e74f573a00487fb7929bba68bb7848a8c234))
* record the host objective and cutscene notice on two PCs ([2b4d590](https://github.com/DrSkunk/theys-gone/commit/2b4d5907587013f765820b551225fb7be55ae7fd))
* record the host restore after the two-PC stand-in run ([b182bcf](https://github.com/DrSkunk/theys-gone/commit/b182bcf1c3f3c2472e5ce440807b93146393a2f9))
* record the lab co-op runs, fast-travel regroup and status updates ([c7464ce](https://github.com/DrSkunk/theys-gone/commit/c7464ced6740b836f18a10988936e398dcd17e56))
* record the title-menu settings, F9 and leave-notice lab runs ([54d1fe9](https://github.com/DrSkunk/theys-gone/commit/54d1fe9b85d58de367145e6bc3a7ddc6fa4e9446))
* record the two-PC stand-in run past 16 enemies ([6735e04](https://github.com/DrSkunk/theys-gone/commit/6735e04a1a5687c52870f51cd9a2ef01137dbb07))
* record the two-PC Steam run and reprioritize the roadmap ([f9be096](https://github.com/DrSkunk/theys-gone/commit/f9be09699d7525ac24e886bd371b6d7edae6491b))
* record the woken-horde runs in the lab and on two PCs ([dccba0f](https://github.com/DrSkunk/theys-gone/commit/dccba0fbac2e1dbc313eb1a0faad5a91dc9b00f4))
* record tutorial, horde display and passenger evidence ([51fc89f](https://github.com/DrSkunk/theys-gone/commit/51fc89ff3122328c1bd3c57e40c3ded577a90c75))
* **research:** record guarded companion follow-up ([61773e1](https://github.com/DrSkunk/theys-gone/commit/61773e1a253275db1599c04121c4a8dc320f402c))
* **research:** record the aborted two-PC baseline setup ([d829c2d](https://github.com/DrSkunk/theys-gone/commit/d829c2db3c93107e2b3746b9b960e905166215f4))
* reset roadmap to status and plan ([ddd68e4](https://github.com/DrSkunk/theys-gone/commit/ddd68e4a7880a25b1652f84aa820f211ab6e5efb))
* rewrite roadmap around mod-owned sync and record December runs ([cc692ed](https://github.com/DrSkunk/theys-gone/commit/cc692edc762d7c18793846fa32fa432590e7fae7))
* **roadmap:** adopt native replication as the long-term direction ([85d43bb](https://github.com/DrSkunk/theys-gone/commit/85d43bbbc833196b9224bd36586a2855b317118c))
* **roadmap:** note the two-PC stand-in run ([d469c12](https://github.com/DrSkunk/theys-gone/commit/d469c12be90c0c17c0cfeb9861128599614fb083))
* **roadmap:** scope forwarding a guest's counter to the host enemy ([55f6d4a](https://github.com/DrSkunk/theys-gone/commit/55f6d4aecf51670f2257d80e430d37fff0b4d188))
* state the co-op focus in AGENTS.md ([1d6addf](https://github.com/DrSkunk/theys-gone/commit/1d6addfc16aac61b0d7ce90370afb4807171322f))
* **twopc:** report Steam shader pre-caching in status ([69a3f78](https://github.com/DrSkunk/theys-gone/commit/69a3f787cf958235796922c3934c3e81cb340184))
* update protocol version references to v13 ([1825492](https://github.com/DrSkunk/theys-gone/commit/1825492ad6dd495aa17f73dc6b59f0c38c6b26db))

## [0.6.0](https://github.com/DrSkunk/theys-gone/compare/v0.5.1...v0.6.0) (2026-10-31)


### ⚠ BREAKING CHANGES

* coordinate co-op menu pause and weapon-wheel timing ([#23](https://github.com/DrSkunk/theys-gone/issues/23))
* protocol v10 (state packet gains storyMission) and DMEN v2; both players need this release.

### Features

* coordinate co-op menu pause and weapon-wheel timing ([#23](https://github.com/DrSkunk/theys-gone/issues/23)) ([90a03af](https://github.com/DrSkunk/theys-gone/commit/90a03af131c6b6b6674f49ce71675f577f9047b1))
* **enemies:** companion replicas wear the host's materials ([#20](https://github.com/DrSkunk/theys-gone/issues/20)) ([34fc543](https://github.com/DrSkunk/theys-gone/commit/34fc543fd6d8ff2a53ae58940ac3ab499d811ac7))
* guest follows the host's missions from the open world (protocol v10) ([#19](https://github.com/DrSkunk/theys-gone/issues/19)) ([07e7573](https://github.com/DrSkunk/theys-gone/commit/07e75737e18fd3010a2df6eba472bed280c6979a))
* **steam:** optional Spacewar (app 480) lobbies ([#16](https://github.com/DrSkunk/theys-gone/issues/16)) ([417ad05](https://github.com/DrSkunk/theys-gone/commit/417ad055c2060b50d8d6fa9fedde6116fb82af60))
* story mission map and passenger seat rule for co-op ([#11](https://github.com/DrSkunk/theys-gone/issues/11)) ([138199c](https://github.com/DrSkunk/theys-gone/commit/138199c4f53b5c790c83fbb6207e2820b7a1743e))
* **vehicles:** show vehicles near the host, such as Boozer's bike ([#21](https://github.com/DrSkunk/theys-gone/issues/21)) ([cf8cc8a](https://github.com/DrSkunk/theys-gone/commit/cf8cc8a6517cfc6dc86b268a1983f475febcc90a))


### Bug Fixes

* cap adopted-save reloads; mission progress log; lab fixes ([#18](https://github.com/DrSkunk/theys-gone/issues/18)) ([af18bac](https://github.com/DrSkunk/theys-gone/commit/af18bacd498d29fa1f4835453a411499c4c90fe0))
* stop the partner stand-in from alerting enemies in stealth missions ([#14](https://github.com/DrSkunk/theys-gone/issues/14)) ([49944c5](https://github.com/DrSkunk/theys-gone/commit/49944c54f1997cf3b5f750019b2d0f0023b9204c))


### Performance

* cache VirtualQuery results and GNames misses; hide the ride prompt instead of respawning it ([#15](https://github.com/DrSkunk/theys-gone/issues/15)) ([1e7607f](https://github.com/DrSkunk/theys-gone/commit/1e7607fdc67e5b7d3e9a1862ab3d16eb747e495b))
* **coop:** stop scanning for the controller every tick without one ([#17](https://github.com/DrSkunk/theys-gone/issues/17)) ([8bc7935](https://github.com/DrSkunk/theys-gone/commit/8bc7935c2d6f582c51ec5320c8083336b44136b1))


### Documentation

* clarify co-op roadmap ([#22](https://github.com/DrSkunk/theys-gone/issues/22)) ([64579e5](https://github.com/DrSkunk/theys-gone/commit/64579e58dbdf886b9c5a66180e3e50d07d6531cf))

## [0.5.1](https://github.com/DrSkunk/theys-gone/compare/v0.5.0...v0.5.1) (2026-10-27)


### Documentation

* document objective sync, protocol upgrades and the branding pak ([4d9ef8c](https://github.com/DrSkunk/theys-gone/commit/4d9ef8cf0e00104a8fcad7176b095bf4ef5c500d))

## [0.5.0](https://github.com/DrSkunk/theys-gone/compare/v0.4.0...v0.5.0) (2026-10-27)


### ⚠ BREAKING CHANGES

* the protocol version is now 9; both players must update.

### Features

* free roam with gradual enemy ownership handoff (protocol v9) ([dd32bac](https://github.com/DrSkunk/theys-gone/commit/dd32bac8e61ae411f5886dc5a5aff2e308185c62))
* **research:** engine replication experiment over SteamNetDriver ([d901d94](https://github.com/DrSkunk/theys-gone/commit/d901d948e32614cf7afe6be125ea206d114754bf))
* **research:** late-adoption menu rebuild, game remote tooling, QA notes ([d6782c3](https://github.com/DrSkunk/theys-gone/commit/d6782c3f62dbc85e1d33984a41098b8409c9ab12))
* **research:** live mission lab to observe and drive job transitions ([4573be9](https://github.com/DrSkunk/theys-gone/commit/4573be933cf316ed44ec0a90eee679888eade45b))
* ship Theys Gone title and main-menu branding pak ([0ce7d0e](https://github.com/DrSkunk/theys-gone/commit/0ce7d0eeff34d325f352aeb8eeaf636ecfcc8b97))
* **story:** sync persisted objective progress with sequenced packets ([1a0b15a](https://github.com/DrSkunk/theys-gone/commit/1a0b15a456105dc487283a100da57b4d2a1c5449))


### Bug Fixes

* **overlay:** stop Present recursion when other overlays hook the swap chain ([1d98857](https://github.com/DrSkunk/theys-gone/commit/1d988576d8ff9daa91471107ee220ce6d01d4e9f))


### Documentation

* add AGENTS.md with project state, commands and contributor rules ([3ad5997](https://github.com/DrSkunk/theys-gone/commit/3ad59979d465bcbeae655a4abbc0cf13b811de57))

## [0.4.0](https://github.com/DrSkunk/theys-gone/compare/v0.3.0...v0.4.0) (2026-10-21)


### ⚠ BREAKING CHANGES

* GuestSaveGuard and ShareSave are removed; use HostSave.

### Features

* host-first save and story sync, native ride prompt, research tools ([16773d9](https://github.com/DrSkunk/theys-gone/commit/16773d9ce79e254a0b7ee272aaf03524e4d882b3))
* share host enemies with the guest, both ways ([f999df7](https://github.com/DrSkunk/theys-gone/commit/f999df74a2b0d48b3ae5e1024ca9e0b63c30a086))

## [0.3.0](https://github.com/DrSkunk/theys-gone/compare/v0.2.0...v0.3.0) (2026-10-21)


### ⚠ BREAKING CHANGES

* the plugin is now TheysGone.asi with TheysGone.ini and TheysGone.log; the old DaysGoneTogether.ini is not read. The LAN beacon magic is now "TGGB" and the Steam lobby key is "tgg", so older builds cannot find or join Theys Gone sessions.
* cut pose bandwidth with pose format v2 (protocol v6)

### Features

* cut pose bandwidth with pose format v2 (protocol v6) ([43519d1](https://github.com/DrSkunk/theys-gone/commit/43519d1bbfd8179bdc9a9277de173d4aa9231fcc))
* experimental host-to-guest save transfer ([2ca4b59](https://github.com/DrSkunk/theys-gone/commit/2ca4b59f0e61ae423e1dc78c2491f817dba37a03))
* experimental Steam lobby and networking transport ([0fb4904](https://github.com/DrSkunk/theys-gone/commit/0fb4904cebf2653fd841c068c223584a8d55da32))
* mission/save discovery trace and experimental guest save sandbox ([5ee270d](https://github.com/DrSkunk/theys-gone/commit/5ee270d6e3f7b33b4ae06820fee1648c18ee4d52))
* native CO-OP title/pause menus with Steam and LAN sessions ([febbf9a](https://github.com/DrSkunk/theys-gone/commit/febbf9a772014a4711295ca39ab2aa30c2b30521))
* rename the mod to Theys Gone ([d4eb330](https://github.com/DrSkunk/theys-gone/commit/d4eb33042cef5e6c12995f2c1559e0ffd78edfe0))


### Bug Fixes

* add .DS_Store to .gitignore ([b7dd821](https://github.com/DrSkunk/theys-gone/commit/b7dd821e8ed2174f14136e35032c438b0c94e649))
* clean CO-OP session events and HUD log placement ([84325b1](https://github.com/DrSkunk/theys-gone/commit/84325b1ab8a9ee240c0f4d159a604bc17e8e5ebe))


### Documentation

* sync Nexus copy and tested transport status ([3a96fef](https://github.com/DrSkunk/theys-gone/commit/3a96fef47781272835a8b01a019c39f41d12e601))

## [0.2.0](https://github.com/DrSkunk/days-gone-together/compare/v0.1.0...v0.2.0) (2026-10-19)


### ⚠ BREAKING CHANGES

* the files are now DaysGoneTogether.asi and DaysGoneTogether.ini (log: DaysGoneTogether.log). Delete the old DaysGoneCoop.* files from BendGame/Binaries/Win64 and copy your settings into the new INI.

### Features

* rename the mod to Days Gone Together ([b504bcb](https://github.com/DrSkunk/days-gone-together/commit/b504bcbfb7e9b70f9565ea01b5efbcb749005514))

## 0.1.0 (2026-10-19)


### Features

* embed the release version in the plugin and package release archives ([03f9a70](https://github.com/DrSkunk/days-gone-together/commit/03f9a700dd0e4a7ca9c9983efaf418de05993567))


### Documentation

* rewrite documentation as a public guide and add MIT license ([1a9135d](https://github.com/DrSkunk/days-gone-together/commit/1a9135d0080b0c4002ca45a337abbe095d9bd073))
