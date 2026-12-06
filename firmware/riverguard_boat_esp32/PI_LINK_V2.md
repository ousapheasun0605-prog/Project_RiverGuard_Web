# Pi → ESP32 link v2 and PICK mode (2026-11-30)

The Raspberry Pi runs the trash detector (`RiverGuard_ML/pi/riverguard_pi`, model r2n_416). It sends where the
trash is to the ESP32 over the ESP32-S3 **native USB** port. The ESP32 decides what the motors do. The Pi only
suggests a direction. **Not tested on hardware yet**: the logic was checked in a host simulation (22 checks), and the
Python and firmware sides were tested against each other. It has not been compiled for the ESP32 or run on the bench.

## Message (Pi → ESP32), one JSON line, 10 per second

```json
{"v":2,"seq":812,"st":"ok","brg":-12.4,"age":240,"tid":7,"sz":0.085,"cf":0.71}
```

| Field | Meaning |
|---|---|
| `v` | protocol version. The firmware accepts only `PI_PROTO_V` (2). Old v1 messages are ignored |
| `seq` | +1 per message. A repeated seq is not a heartbeat. A lower seq = the Pi program restarted (accepted) |
| `st` | `ok` target below · `none` no target · `blocked` lens covered (giant box) · `cam` camera problem · `stop` Pi program is stopping |
| `brg` | degrees from the camera axis, **+ = right**. `null` unless `st` = `ok` |
| `age` | ms from frame capture to sending. Grows while the detector is slow or stuck |
| `tid` | target id. Changes when the Pi switches to another object. -1 = none |
| `sz` | box width / frame width. **Not a distance** |
| `cf` | detector confidence, uncalibrated. The Pi already filters at `min_conf` |

The rate is fixed (a separate thread), so the heartbeat does not depend on detector speed. On exit, the Pi sends `stop`
twice. The longest possible line is ~95 characters, and the firmware buffer is 256.

ESP32 → Pi: one line per second, `{"src":"boat","mode":"PICK","act":...,"hdg":...,"pi":"ok","pi_rx":...,...}`, stored
with each frame in the Pi's `detections.jsonl`. The firmware's plain-text debug lines are ignored by the Pi.

## PICK mode (firmware)

Start with the command `pick` (Serial, the ESP32 Wi-Fi page, or MQTT once the web backend allows it). Refused when
there are no Pi messages or the battery is low.
Leave with `stop` (→ IDLE), `drive` (→ MANUAL), `go`, `rth`, `calh`/`cals`: **every other command wins over the Pi.**

Each control step (20 Hz):
1. HOLD if PICK has run `MAX_PICK_MIN`, or the boat is farther than `PICK_MAX_DIST_M` from home A (only when home is set and there is a GPS fix).
   Low battery → RETURN_HOME if possible, else HOLD.
2. `st` = `stop` → HOLD at once. No new message for `PI_TIMEOUT_MS` (500 ms) → motors off. Still none after
   `PICK_LOST_HOLD_MS` (5 s) → HOLD (send `pick` again to restart).
3. `ok` and frame age ≤ `PI_MAX_AGE_MS` (800 ms) → steer: `err = brg × PI_BEARING_SIGN + CAM_YAW_OFFSET`, corrected
   with the compass for the turning done since the frame was captured (when the compass is calibrated).
   Throttle `PICK_PCT` (20 %), turn `KP_PICK × err` capped at `PICK_PCT`, turn in place when `|err|` > `PICK_SPIN_ERR`.
4. `none` right after a big target (`sz` ≥ `PICK_COAST_SIZE`) → go straight for `PICK_COAST_MS` (1.5 s) to scoop
   it into the net (it has gone under the bow, out of view). After that → motors off, wait.
5. `blocked`, `cam`, or a target that is too old → motors off.

Status JSON (dashboard + 4G) has the new fields `pi` (off / none / ok / lost), `pst`, `pbrg`, `page`, `perr`.

## Before the water: bench test (props OFF, boat on a stand)

1. Flash, open the Serial Monitor: the debug line shows `Pi:none`. Type `pick` → "No Pi link".
2. Connect the Pi, start `./start_riverguard.sh config_camera_r2n.yaml` with `esp32_link.mode: serial` and the port
   `/dev/serial/by-id/usb-Espressif...`. The Wi-Fi page shows Pi link `ok`, about 10 messages per second.
3. `pick`. Bottle on the LEFT of the camera → the LEFT motor slower (boat turns left). On the RIGHT → the right motor slower.
   Wrong way round → `PI_BEARING_SIGN -1` (camera mirrored) or `TURN_SIGN` (also check a GPS trip turn).
4. No bottle → motors stop. Hand over the lens → `blocked`, motors stop.
5. Ctrl+C on the Pi → HOLD at once ("Pi detector stopped"). Pull the USB cable → motors off within 0.5 s, HOLD after 5 s.
6. During PICK: `drive` from the page → MANUAL. `stop` → IDLE. Both must always work.
7. Then in water: slow, close to shore, someone ready to send `stop`, with the detector recording.

## Still open

- **Pins and values in `config.h` are reconstructed** (lines marked CHECK). Compare them with the KiCad schematic / the original config.h.
- **The web backend rejects `pick`** (`buildCommandText` in `Backend/src/services/boat.service.js`). It needs `case "pick":`
  next to `stop`/`go`, plus a button on the Control page. The ESP32 Wi-Fi page already has one.
- **`PI_BEARING_SIGN`, `CAM_YAW_OFFSET`, `KP_PICK`, `PICK_PCT` are first guesses.** Tune them on the bench and in calm water.
- The old test sketch `RiverGuard_ML/pi/esp32_link_test/esp32_link_test.ino` speaks v1 and no longer matches.
- The MQTT broker is public (anyone can send commands). Use a private broker before field use.

## Old simple Pi lines also accepted (2026-12-03)

The firmware also understands the lines from `pi_trash_follow.py`: `T,<offset -100..100>,<box area %>`, `N`, `G`, `S`.
They are turned into the same message as v2 (`brg = offset × PI_V1_HFOV / 200`, `sz = √(area/100)`, age `PI_V1_AGE_MS`),
so PICK, the 500 ms timeout, coasting into the net and the sonar override work the same. `G` starts PICK only from IDLE/HOLD
(waits up to 10 s for the first `T`/`N` line). `S` → HOLD.
