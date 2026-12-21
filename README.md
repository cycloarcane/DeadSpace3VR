# DeadSpace3VR

DS3VR is a VR mod for the PC version of **Dead Space 3**, in the spirit of chortdev's DS2PCVR for Dead Space 2.
It's a drop-in `d3d9.dll`: head tracking, real stereo, first person, the gun in your hand and your health on
your arm. Works with SteamVR on Windows, and on Linux through Proton with SteamVR or WiVRn + xrizer.

**Alpha.** Playable, but rough in places. Expect to tune `vr.ini`.

![Recorded in the headset: grabbing a med pack, shooting with the hand-held plasma cutter, freezing a necromorph in stasis and finishing it off](docs/fight.gif)

![The gun held in the right hand, its ammo counter floating above it, and a necromorph frozen in stasis down a corridor](docs/stasis-corridor.jpg)

*Both recorded in the headset: the plasma cutter in your hand with its 3D ammo counter, and a necromorph caught in stasis.*

- **Real stereo:** the game renders each frame twice, once per eye, with your head pose and the headset's
  field of view.
- **First person:** the camera sits in Isaac's head and his body is hidden, except for forearms that follow your
  controllers.
- **Gun in your hand:** the weapon follows the right controller and shots go where its laser points. Both hands
  are your own (`arm_left_gun = 2` puts the left hand back on the gun, like the original game).
- **Kinesis and stasis from your left hand:** point the left hand and grab or freeze while the gun stays in your
  right hand.
- **Health and stasis on your left forearm**, styled after the RIG spine, with an oxygen bar in vacuum.
- **Upgrade benches** use the game's own bench camera, so the bench menu sits in front of you.
- **Gestures from DS2PCVR:** left grip by your temple opens the RIG, on your right chest uses a med pack, at
  the centre of your chest recharges stasis.
- **Isaac turns with you:** he faces wherever you look, forward on the stick is always where you're looking, and
  popups appear in front of you. The view recentres itself when gameplay starts and when you recentre the
  headset.
- **Gravity that changes:** when the ship rolls and you run along its windows, or you float in zero G, first
  person follows Isaac's own up, so forward stays forward.
- **Cutscenes in first person** from Isaac's eyes, with the game animating his hands.
- **Inventory and database in front of you,** navigable with the sticks and grips (see Controls).
- **VR settings in the pause menu:** pause, then click the left stick to choose seated or standing play, Isaac's eye
  height, walk direction, where kinesis and stasis aim from, and the wrist meter style. Saved to `vr.ini`.
- **Skiff and turrets:** your eyes sit at Isaac's head while he's seated.
- **Hacking stations** use the game's own hacking camera, like the benches.
- **Menus and loading screens** on a floating screen; in-game messages and popups scaled to stay readable.
- **Live tuning:** `vr.ini` is re-read every second, so changes apply without restarting.

## No game files in this repo

Dead Space 3 and its assets belong to Electronic Arts. This repository contains only original code, and the
release adds two third-party runtimes (DXVK and Valve's OpenVR loader) under their own licences. You need your
own copy of the game.

## Requirements

- Dead Space 3 (PC, Steam)
- A Vulkan-capable GPU (the mod renders through DXVK)
- **Windows:** SteamVR with any headset (Quest via Steam Link works)
- **Linux:** Proton, plus SteamVR or WiVRn + xrizer

## Install

### Windows

1. Download `DS3VR-Setup-<version>.exe` from [Releases](../../releases) and run it. Windows may warn that it's
   unsigned: *More info → Run anyway*.
2. It finds Dead Space 3 through Steam (or asks where it is), installs the mod, sets the game to your display's
   highest resolution and turns on the classic aiming position the mod needs.
3. Start SteamVR, then launch the game from Steam.

To remove it, run `Uninstall DS3VR.bat` in the game folder. The zip in Releases has the same files and an
`install.bat` if you'd rather install by hand.

### Linux (Proton)

Copy `d3d9.dll`, `openvr_api.dll`, `vr.ini` and `fp.on` from the release zip into the game folder and make a
`trace` folder next to them (`d3d9_dxvk.dll` isn't needed; Proton's own DXVK is used):

```sh
cd ~/.local/share/Steam/steamapps/common/Dead\ Space\ 3
unzip -o ~/Downloads/ds3vr-*-windows.zip d3d9.dll openvr_api.dll vr.ini fp.on
mkdir -p trace
```

Steam launch options:

```
PROTON_USE_WOW64=1 PRESSURE_VESSEL_IMPORT_OPENXR_1_RUNTIMES=1 %command%
```

- `PROTON_USE_WOW64=1` is needed for xrizer with a 32-bit game. Without it Proton loads the 32-bit xrizer,
  which has no 32-bit WiVRn client to talk to.
- `PRESSURE_VESSEL_IMPORT_OPENXR_1_RUNTIMES=1` lets the Steam runtime container see the host's OpenXR runtime.

Then in the game's options, set a high resolution and turn on **Classic aiming position**.

For a Quest without SteamVR: install WiVRn and xrizer, make xrizer the OpenVR runtime, start WiVRn and connect
the headset **before** launching the game. If the game starts but the headset stays black, the WiVRn session
went stale: `systemctl --user restart wivrn`, reconnect, relaunch.

If walls and other fine textures look smeared, that's the video stream, not the game: raise the bitrate and
resolution in the WiVRn app's settings on the headset, and use 5 GHz Wi-Fi close to the router or a PC hotspot.

## Support

If DS3VR made Dead Space 3 scarier for you and you'd like to say thanks, you can
[buy me a coffee on Ko-fi](https://ko-fi.com/roanc).

## Controls

| Input | Action |
|---|---|
| Right grip | Raise the weapon |
| Right trigger | Fire (melee with the weapon lowered) |
| A | Action / pick up. Mash it when a necromorph grabs you |
| B | Secondary fire / stomp (back in menus). Quick heal: left grip on your right chest |
| X | Reload |
| Y | Tap: RIG. Hold: stasis recharge |
| Left trigger | Kinesis (right trigger throws) |
| Left grip | Stasis |
| Left stick | Move. Click: crouch, hold: run |
| Right stick | Turn. Click: stomp. Hold click: locator. Hold click + tilt: weapon select |
| Both stick clicks | Tap: pause. Hold 1 s: recenter |
| Left stick click (while paused) | Open / close the VR settings panel |

While the inventory or database is open: either stick moves between items, left / right grip switch tabs,
A selects, B or a tap of Y closes it.

**Gun calibration:** on a fresh install the gun may aim at the floor for the first few seconds. Raise the weapon
(right grip) and point the controller straight ahead for half a second and it lines up. This happens once (and after
a recenter); it's saved to `vr_calib.bin` and reused after that.

## Settings

Everything lives in `vr.ini` next to the game, with a comment on each line. The ones you'll most likely touch:

| Setting | What it does |
|---|---|
| `fp_height`, `fp_forward` | Eye position relative to Isaac |
| `aim_pitch` | Angle between the controller and the aim ray |
| `arm_hand_up`, `gun_up`, `gun_forward` | Where the hands and the gun sit |
| `flat_size`, `ui_size` | Size of the floating screen and of in-game messages |
| `hud_size` | Size of the forearm gauges |
| `stasis_aim` | 3 = kinesis and stasis aim with the left hand, 0 = they follow the gun's laser |
| `head_move` | 1 = the left stick moves where you look, 0 = where Isaac faces |
| `bench_cam` | 0 = stay in first person at upgrade benches |
| `play_mode` | 0 = seated (recentre sets the eye height), 1 = standing (your real height against `stand_eye`) |
| `stand_eye` | your real standing eye height from the floor in metres; set it from the VR settings panel |
| `seat_neck` | Skiff and turrets: 0 = standing height, 1 = Isaac's head, 2 = the game's own camera position |
| `game_cam_ctx` | Control modes that keep the game's own camera (hex ids; default 8 = upgrade bench, f = hacking station) |
| `menu_fwd` | Main menus: metres to move the view toward the screens (they dim with distance) |
| `menu_hide_copy` | 0 = show the flat screen copy the game puts on the menu monitor during sub-menu changes |
| `alt_on_b` | 0 = B is back / quick heal in play too |
| `swap_kinesis` | 0 = left grip kinesis and left trigger stasis (the old layout) |
| `kin_yaw` | 1 = while you hold kinesis, Isaac turns toward your left hand so targets follow it left / right |
| `body_follow` | 0 = Isaac only turns with the right stick (then hold both stick clicks to recenter) |
| `arm_left_gun` | 0 = left hand follows its controller, 1 = on the gun while aiming, 2 = always on the gun |
| `auto_recenter` | 0 = only recenter with both stick clicks |
| `cutscene_cam` | 0 = no first-person cutscenes |
| `menu_yaw`, `menu_face`, `menu_dist`, `menu_pitch` | Where the inventory hologram sits: around you, facing, distance, tilt |

## Known issues

- Cutscenes are detected by Isaac's animated body moving away from his gameplay position, so a short one where he
  barely moves stays in normal first person with your own hands.
- The helmet can show for a moment when it first appears, before it's hidden.
- Moving the game's own RIG meter onto the arm (`rig_mesh = 3`) is unfinished. The drawn gauges are the default.

## Help wanted: the real RIG on the forearm

The gauges on the arm right now are drawn by the mod. What I'm really after is the suit's own RIG health bar and
stasis meter on the forearm, the way DS2PCVR does it, and I'm struggling to get it there. What I know so far:

- The health bar is a 42-vertex mesh and the stasis meter a 24-vertex one (`ps993` / `ps992` in a frame trace).
- Isaac is skinned on the CPU. Hiding his body collapses those meshes too, so the bones they hang on have to be
  left alone (`rig_keep_bones` in `vr.ini`) before their draw is moved onto the arm (`rig_mesh = 1`).
- With that, both meters do show up on the arm, but not in the right place, size or orientation yet.

If you know the Visceral engine, or how the meter is bound to the spine, issues and pull requests are very welcome.

## How it works

| Piece | What it does |
|---|---|
| `proxy/ds3trace.c` | The `d3d9.dll` proxy: forwards to DXVK, hooks the device, and pulls in everything below |
| `proxy/headpose.c`, `proxy/stereo.c` | Puts the game camera at each eye and runs the frame render once per eye |
| `proxy/vr.c`, `proxy/vrsubmit.c` | OpenVR: poses, and per-eye submission through DXVK's D3D9 Vulkan interop |
| `proxy/vrinput.c` | Touch controllers to a virtual XInput pad, plus the body gestures |
| `proxy/handaim.c` | Drives the game's aim from the controller and places the free gun |
| `proxy/arms.c` | Hides Isaac and runs two-bone IK on the forearms toward the controllers |
| `proxy/wristhud.c` | Health and stasis gauges on the forearm |
| `tools/installer/` | The one-click Windows installer |
| `package/` | The default `vr.ini` and the install scripts that go in the release zip |

Building needs clang and lld (no Windows SDK):

```sh
proxy/build.sh             # -> proxy/build/trace/d3d9.dll
tools/installer/build.sh   # -> dist/DS3VR-Setup-<version>.exe
```

The installer packs `dist/pkg`: the files from `package/`, the built `d3d9.dll`, DXVK's 32-bit `d3d9.dll`
renamed to `d3d9_dxvk.dll`, and the 32-bit `openvr_api.dll`.

## Credits

- **chortdev** for [DS2PCVR](https://github.com/chortdev/DeadSpace2VR) ([Patreon](https://www.patreon.com/chortdev)). Its design (free gun, wrist HUD, body gestures,
  controller layout) is what this mod follows. No code is shared.
- **TheyCallMeTim13**, whose Dead Space 3 Cheat Engine table pointed to the health and stasis values.
- [DXVK](https://github.com/doitsujin/dxvk) (zlib) and [OpenVR](https://github.com/ValveSoftware/openvr)
  (BSD-3-Clause), shipped in the release.
- [WiVRn](https://github.com/WiVRn/WiVRn) and [xrizer](https://github.com/Supreeeme/xrizer), which make
  Quest PC VR on Linux possible.
- Dead Space 3 © Electronic Arts. This is a non-commercial fan project with no affiliation to EA. It needs a
  legitimate copy of the game.

## Licence

GPL-3.0 for the code in this repository (see `LICENSE`): you can use, change and share it, as long as what you
share stays open source under the same licence. DXVK and OpenVR in the release keep their own licences.
