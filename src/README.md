# G29Wheel 1.2.0 for GTAVXR

Unofficial Script Host plugin: drive in GTAVXR (GTA V Legacy VR) with a DirectInput steering wheel and pedals. Written for a Logitech G29, with presets for the Logitech PRO Racing Wheel and the Thrustmaster T300RS.

It reads the wheel with DirectInput and sends steering, throttle, brake, handbrake and buttons to the game with `SET_CONTROL_VALUE_NEXT_FRAME` through the GTAVXR Script Host. Force feedback (cornering weight, soft lock, impacts and road feel) runs through DirectInput.

## What's new in 1.2.0

- **Dynamic force feedback** (`[ForceFeedback] Model=1`, default): the wheel's weight follows the car's lateral acceleration, measured from the change of `GET_ENTITY_VELOCITY` between frames. It gets heavier with speed and lock, goes light when the front tyres give up (understeer), and is weightless in the air. This part uses script natives only. `Model=0` restores the 1.1.x speed-scaled spring.
- **Road feel:** a tug towards the side where a front wheel hits a kerb or pothole (`RoadDetailStrength`), and a short knock on bumps, kerbs and speed bumps (`BumpStrength`, `BumpSensitivity`). 0 turns each off. These **read** the wheels' suspension from game memory; see "Memory access" below.
- **Soft lock:** a firm stop where the car's steering runs out (`SteeringLockDegrees`), instead of 180° of dead travel on a 900° wheel.
- **Impacts:** a short knock in the wheel on collisions and hard landings (`CollisionStrength`, `CollisionMinG`).
- **Tyres and engine:** a burst front tyre makes the steering lighter, a stopped engine (no power steering) heavier.
- If the wheel pulls into a corner instead of back to the centre, set `InvertForce=1`.
- The 2-second `drive:` log line now ends with `ffb[force=.. damper=.. lat=..G]`, followed by a `physics:` line with each wheel's suspension, load and steering angle (`[Physics] Probe=1`, needs `LogDiagnostics=1`).

## What's new in 1.1.x (since 1.0.1)

- **Presets:** `[General] Preset=LogitechG29 | LogitechPro | ThrustmasterT300RS`. Change that one line. The PRO and T300RS presets come from user reports and are **not yet confirmed on real hardware**.
- **Analog handbrake axis** (`[Handbrake]`), for example the PRO's handbrake.
- **Driving while aiming** (`[Experimental] DriveWhileAiming=1`, on by default): steering and pedals keep working while you aim from the driver's seat. See "Memory patch" below.
- **Idle hand-back raised to 30 s** (`IdleReleaseSeconds`), plus `AlwaysActive=1` to keep the wheel in charge.
- **No stutter with the wheel unplugged (1.1.1):** while no wheel is attached, the search for it runs in the background instead of blocking the game for about 0.1 s every 3 s.
- **Recenter from a wheel button or key** (`RecenterButton=`, `RecenterKey=`): only works with a GTAVXR build that exports `GtavxrRequestRecenter1`. **The official GTAVXR 1.0.5 does not.** With it, pressing the button only writes `recenter: ... GtavxrRequestRecenter1 missing` to the log, and nothing else happens. The change has been offered to the GTAVXR author.

## Requirements

- GTA V Legacy, **GTAVXR 1.0.5**, launched from the GTAVXR Suite.
- A DirectInput wheel. Plug it in and power it before pressing Play.
- Turn **VR Menu → Settings → Vehicles → Tracked steering** off, so the hands don't fight the wheel.

## Install

1. Suite → **Mods → Add mod** → choose this zip, or the extracted `G29Wheel-1.2.0` folder.
2. In your profile's **Mods** tab, **disable any older G29 Wheel first**. Two enabled mods that both ship `G29Wheel.asi` stop the session. Then enable the new one and press **Play**.
3. Sit in the driver's seat and move the wheel or press a pedal: the plugin takes over that vehicle.

Don't copy `G29Wheel.asi` into the GTA V folder by hand. During a VR session the Suite moves aside every `.asi` it did not place itself. Only **Add mod** stores the copy that runs in the GTAVXR Script Host: this `.asi` imports the standard `ScriptHookV.dll` name, and the Suite rewrites it to `GTAVXRHost.dll`.

## Settings

`G29Wheel.ini`. After the first session the Suite keeps the copy that counts in `%LOCALAPPDATA%\GTAVXR\Suite\profiles\<profile id>\asi\G29Wheel.ini`. Edits are picked up within about 0.5 s while playing.

- **Another wheel:** set `Preset=`. A key written in the ini always wins over the preset (the preset-controlled keys are commented out in the default file). Button numbers in `[Buttons]` match a G29, and other wheels number them differently.
- `G29Wheel.log` (same folder) lists every device and axis found and, every 2 s while driving, what the wheel sent and what the game received.

## Memory access

**Reads (road feel, 1.2.0):** `RoadDetailStrength`, `BumpStrength` and the `physics:` log line read each wheel's suspension compression, load and steering angle from the game's vehicle data. The field offsets are not hard-coded: when the script starts, the plugin searches the game's code for the instructions that access those fields and takes each offset from the instruction (`physics: offsets found ...` in the log; `0` means not found, and that value is then not used). Every read is guarded, so a bad pointer only makes that read fail. Nothing is written. Offsets can be overridden in `[Physics]` if the log shows a wrong one.

**Write (DriveWhileAiming):** while you aim from the driver's seat, GTAVXR 1.0.5 recomputes throttle/brake/handbrake from physical bindings only and overwrites values sent by script. To keep wheel input, the plugin **redirects one call (5 bytes) in the GTAVXR 1.0.5 game executable in memory**, after checking three exact byte signatures. On any other executable it logs `aim_drive_fix: signature mismatch ... disabled safely` and does nothing. The original bytes are restored when the option is turned off or the plugin unloads. Files on disk are never modified. Set `DriveWhileAiming=0` to avoid it entirely. This is the only write. Everything else uses script natives only.

## Limits

- Automatic gearbox only. Steering goes through the game's own speed-dependent steering, so it is not 1:1.
- Helicopters, planes and trains are left to the VR controllers.
- Don't enable Manual Transmission (Gears.asi) in the same profile.
- 1.1.1 was tested with a Logitech G29 on GTAVXR 1.0.5, Quest 3 over Virtual Desktop (VDXR). 1.2.0 has had one short drive with a Logitech G920 on GTAVXR 1.0.5. Force feedback is not yet tested on the PRO or T300RS; if the wheel pulls into corners, set `InvertForce=1`.

## Source and license

Source, unit tests and the build script are in `G29Wheel-1.2.0-source.zip` (Visual Studio 2022, x64). MIT license (`LICENSE.txt`). Developed with the help of AI coding assistants. Unofficial, use at your own risk.
