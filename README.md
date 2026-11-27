# GTAVXR G29Wheel DFP — force feedback fix for legacy Logitech wheels

Unofficial build of [**G29Wheel 1.2.0**](https://github.com/LVL-VR/GTAVXR/issues/15) for **GTAVXR**
(GTA V Legacy in VR) that makes **force feedback work on a Logitech Driving Force Pro** (and other
legacy DirectInput Logitech wheels) where the stock plugin creates the effects but you never feel them.

- Wheel, pedals and buttons already worked with the stock plugin. Only the FFB was dead.
- Verified on: GTAVXR 1.0.5 (Legacy, `GTAVXR_SourceBaseline.exe`), Virtual Desktop (VDXR),
  Quest 3, Logitech Driving Force Pro USB, Windows 11, RTX 4070.

## The bug

With the stock 1.2.0 the effects are created and `Start`ed (`ffb: spring=1 damper=1 constant=1 collision=1
bump=1`), yet nothing is felt. The plugin's own status line shows why:

```
ffb: autocenter=0 gain=7000 const=0x00000000 spring=0x00000000 damper=0x00000000
```

`0x0` is `DIEGES_NOTPLAYING`: inside the game the driver leaves the effects stopped. Outside the game
(same code, bench harness) they report `0x1` = `DIEGES_PLAYING` and the wheel physically pushes, so the
device and its driver are fine — the effects simply stop once the game is running, and 1.2.0 only touches
them when a value changes, so they never come back.

## The fix

In `updateFfb` (`src/g29wheel.cpp`), once a second:

1. re-assert `DIPROP_AUTOCENTER = OFF` and `DIPROP_FFGAIN`,
2. read back autocenter/gain and each effect's status,
3. **re-arm** (`Start(1, 0)`) any effect the driver left in `DIEGES_NOTPLAYING`;
4. if the re-arm itself fails because the driver **destroyed** the effect objects mid-session
   (`Start` returns `DIERR_OBJECTNOTFOUND`, `0x80040205`), release all five effects, re-acquire the device and
   **recreate** them. This is what happens after a couple of minutes of driving on a Driving Force Pro:
   the statuses go to `0x0` and can no longer be resumed, only rebuilt.

Plus a new ini switch `[ForceFeedback] RestartConstant=1`, which sends `DIEP_START` with every
`SetParameters` of the constant force effect — the classic requirement of the old Logitech DirectInput
drivers. The log only writes that line when something was re-armed, or once a minute.

Full diff against upstream 1.2.0 is four small hunks.

## D-pad (POV hat)

The plugin exposes the d-pad as four virtual buttons on top of the real ones:
`Button32` = up, `Button33` = right, `Button34` = down, `Button35` = left (diagonals set two of them).
They are supported but left **unmapped** in the shipped `G29Wheel.ini`; uncomment the examples in
`[Buttons]` to use them.

The button numbers in the ini are those of a **Logitech Driving Force Pro**, measured with a DirectInput
button probe (`btnprobe` in the source tree): `0` cross, `1` square, `2` circle, `3` triangle, `4` R1,
`5` L1, `6` R2, `7` L2, `8` select, `9` start, `10` R3, `11` L3, `12` shifter down, `13` shifter up.

Shipped map: cross look behind (79), square headlights (74), circle horn (86), L2 leave vehicle (75),
shifter down handbrake (76), d-pad right next radio (81), d-pad left previous radio (82).

## SendKeys

`[SendKeys]` injects a **keyboard key** with `SendInput` when a wheel button goes down, for mods that listen
to keys instead of game controls:

```ini
[SendKeys]
HoldMs=60
Button10=L      ; R3 -> L, start/stop the Uber Driver ride
```

Values: a single character (`L`), a hex scan code (`0x4C`) or `VK_` + hex (`VK_4C`). Keys are only injected
while the game window owns the foreground, so the plugin never types into other applications.
`Button32..35` work here too, so the d-pad can trigger keys.

## Install

1. Close GTAVXR.
2. Suite → **Mods → Add mod** → `G29Wheel-1.2.0-DFP.zip` from the [release](../../releases).
   Do **not** copy the `.asi` into the game folder by hand.
3. Make sure no other mod in the profile ships `G29Wheel.asi` (two of them break the session).
4. VR Menu → Settings → Vehicles → **Tracked steering = OFF**.
5. Get in a car and move the wheel or press a pedal: the wheel takes over that vehicle.

## Settings that matter on a Driving Force Pro

`G29Wheel.ini` (it reloads in about 0.5 s while playing):

```ini
[General]
Preset=LogitechG29
DeviceName=Driving Force     ; partial match of the Windows device name; the G29 default finds nothing on a DFP

[ForceFeedback]
AssertEachSecond=1           ; new: re-assert gain/autocenter and re-arm stopped effects
RestartConstant=1            ; new: DIEP_START on every constant-force update
Strength=70
```

Steering/throttle/brake axes of the DFP match the G29 preset (`lX`, `lY` inverted, `lRz`). If yours are
different, `G29Wheel.log` lists every device and axis it finds.

## Known limits (same as upstream)

- Automatic gearbox only. Manual Transmission / Gears cannot work on GTAVXR: it patches the retail
  executable by byte signature and the GTAVXR build is a from-source rebuild.
- Recenter from a wheel button needs a GTAVXR build that exports `GtavxrRequestRecenter1`; 1.0.5 does not.
- The camera re-anchors when the wheel hands control back to the VR controllers: host-side issue.

## Credits and license

- **G29Wheel 1.2.0** by *interapta* and *viniciusfont*, published in
  [LVL-VR/GTAVXR issue #15](https://github.com/LVL-VR/GTAVXR/issues/15). All the hard work is theirs.
- This repository only adds the force-feedback re-arm above.
- MIT, see [LICENSE.txt](LICENSE.txt) (kept from upstream). Unofficial, use at your own risk.
