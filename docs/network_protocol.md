# Network protocol v1 (drive_ui <-> drive_daemon)

This is the single source of truth for the link between the desktop UI (C#, on the laptop) and `drive_daemon` (C++, on the Raspberry Pi or on the same PC). The STM32 serial protocol (13-byte frames) is a separate thing and stays inside driveCom. The UI never sees it.

```
drive_ui (C#)  --TCP, JSON lines-->  drive_daemon (C++)  --UART, 13-byte frames-->  STM32
```

## Transport

- TCP, default port **5000**. The daemon listens on all interfaces. There is no authentication in v1, so use it on a trusted LAN only.
- Every message is **one JSON object on one line**, ended by `\n`. UTF-8. A line must not be longer than 4096 bytes.
- Messages are **flat**: values are strings, numbers or booleans. No nested objects or arrays in v1.
- Every message has a `"type"` field. Unknown fields are ignored. An unknown type gets an `event` with level `warn`.
- Only **one client** may be connected at a time. A second client receives one `error` message and is disconnected.
- Disable Nagle on both ends (`TCP_NODELAY`), so small messages are not delayed.

## Messages from the client to the daemon

| type | fields | meaning |
|---|---|---|
| `hello` | `version` (number, must be 1), `client` (string) | First message. The daemon answers with `hello_ack`. Anything else before `hello` is ignored, except `estop`. |
| `setpoint` | `seq` (number), `enable` (bool), `speed` (number, -100 to 100), optional `mode` (`"duty"` or `"current"`, default `"duty"`); in current mode `current` (number, mA, -2500 to 2500) replaces `speed`, and optional `res_mohm` (number, motor winding resistance in milliohm, default 10000) | The wanted drive state. **Send it repeatedly, about 20 times a second**, even when nothing changes. It is also the heartbeat. See "Current control" below for the current mode. |
| `estop` | none | Disable the drive immediately and latch. Works at any time. |
| `ping` | `t` (number) | Latency probe. The daemon echoes `t` in `pong`. |
| `profile_start` | `id` (number, 1 or more), `segments` (string) | Play a timed speed profile, see below. The daemon answers with `profile_ack`. |
| `profile_abort` | none | End the running profile. The speed goes to 0 and the drive stays enabled. |

`seq` increases by 1 with every setpoint (wraps at 2^32). The daemon ignores a setpoint whose `seq` is not newer than the last accepted one in the same connection.

## Messages from the daemon to the client

| type | fields | meaning |
|---|---|---|
| `hello_ack` | `version`, `drive` (`"sim"` or `"serial"`), `watchdog_ms`, `status_hz` | Handshake answer. |
| `status` | `link` (bool), `enabled` (bool), `latched` (bool), `target` (number), `mode` (`"duty"` or `"current"`), `target_current` (number), `speed` (number), `current_valid` (bool), `current_ma` (number), `voltage_mv` (number), `encoder_valid` (bool), `encoder_counts` (number), `encoder_cps` (number), `t_ms` (number), `profile` (bool), `profile_id` (number), `profile_t_ms` (number), `profile_len_ms` (number), `seq` (number) | Sent `status_hz` times a second (default 20) after the handshake. `link` is false when the daemon cannot talk to the STM32. `latched` is true while enable requests are ignored (see the safety rules). `target` is the duty cycle (percent) the daemon asks the drive for, `speed` is the duty cycle (percent) the drive reports as applied. `mode` is the mode the client chose with its last setpoint (it also shows while the drive is off) and `target_current` the wanted current in mA in current mode (0 in duty mode or while off); in current mode `target` is 0 and `speed` is the duty cycle the drive's current loop uses at that moment. `t_ms` is the time of the last completed drive cycle, in milliseconds since the daemon started (use it as the time axis; equal values mean the same cycle was sent twice; it is 0 until the first cycle has finished). `seq` is the last accepted setpoint. `profile` is true while a profile plays; `profile_id` is the id of the running (or last) profile, `profile_t_ms` the time since it started and `profile_len_ms` its length. `encoder_counts` is the motor position in encoder counts (4 per encoder pulse) since the STM32 started, and `encoder_cps` the speed in counts per second, measured by the STM32 over 10 ms; both are signed. Converting them to revolutions or rpm needs the counts per output revolution of the motor, which the client knows, not the daemon. `encoder_valid` is false when the STM32 has no working encoder or its firmware has no encoder support; the two numbers then mean nothing. |
| `event` | `level` (`info`, `warn`, `error`), `text` | Something happened: watchdog, estop, link lost or restored. |
| `pong` | `t` | Echo of the ping. |
| `profile_ack` | `id`, `ok` (bool), `reason` (string) | Answer to `profile_start`. When `ok` is false nothing started and `reason` says why. |
| `error` | `text` | Fatal protocol problem. The daemon closes the connection after it. |

## Timed profiles

`segments` is a list of segments separated by `;`, played one after the other, for example `step:40:2;sine:50:0.5:0:6;ramp:40:0:2;pause:1`:

| segment | meaning |
|---|---|
| `step:LEVEL:SECONDS` | hold LEVEL percent |
| `ramp:FROM:TO:SECONDS` | straight line from FROM to TO |
| `sine:AMPLITUDE:HERTZ:OFFSET:SECONDS` | OFFSET + AMPLITUDE * sin(2 pi f t), t counted from the start of the segment |
| `pause:SECONDS` | 0 percent |

Speeds are percent (-100 to 100). Limits: at most 32 segments, every segment at least 0.05 s, the whole profile at most 300 s, sine at most 5 Hz (the daemon sets the speed every 50 ms, so a sine above about 2 Hz is coarse). After the last segment the speed is 0 and the drive stays enabled.

While a profile plays the daemon sets the speed itself and ignores the `speed` of the setpoints, but the client must keep sending setpoints with `enable=true`: they are still the heartbeat. The profile ends at once, with speed 0, on `profile_abort`, `estop`, a watchdog stop, a client disconnect, a setpoint with `enable=false` or a lost link to the STM32 (each of these but the first also disables the drive, as the safety rules say). A profile can only start when the drive is enabled, not latched, the link is up and no other profile is running. An event tells when a profile started, finished or was aborted.

## Current control

With `"mode":"current"` the STM32 holds a motor current instead of a duty cycle. The loop runs in the firmware (about every 5 ms, on the INA219 switched to its fast 4 ms averaging), so it keeps working between the daemon's 50 ms cycles. `current` is signed: the sign is the direction, 0 coasts. The INA219 sits on the supply side and measures the size of the current only, so the loop works on magnitudes and takes the direction from the sign of the setpoint.

`res_mohm` is the winding resistance of the motor. It only sets how fast the loop reacts: the loop works out how much duty one ampere of error is worth from it (duty = I R / V). A value too low makes the loop slow, too high makes it oscillate; within a factor of about 3 either way it is fine, and the default 10 ohm is acceptable for most small motors. Send it with every setpoint (the daemon forwards it with every command).

The mode can be switched at any moment with the next setpoint; the firmware continues from the present duty cycle, so nothing jumps. Safety is the same as in duty mode (watchdog, estop, disconnect, latch). Extra rules:

- The firmware stops the loop and coasts the motor when it gets no current command for 1 s, or when the current sensor fails three times in a row. After a sensor failure it refuses current mode until a duty or disable command arrives, and the daemon logs a warning event.
- A drive with old firmware (no current control) refuses the command; the daemon logs an event and the drive stays off.
- Profiles need the duty cycle mode. `profile_start` is refused in current mode, and while a profile plays the mode and values of setpoints are ignored.
- The setpoint is limited to 2500 mA (the DRV8871 limits itself at about 2.7 A). Values outside the range are ignored with a warning event, like a speed outside -100 to 100.

On the serial link current mode is a COMMAND frame with 8 bytes, see `include/serial/protocol.h`. The duty cycle command keeps its 4 bytes.

## Safety rules (the most important part)

1. **Watchdog.** If the daemon gets no valid `setpoint` for `watchdog_ms` (default 500) while the drive is enabled, it disables the drive and sends an `event` with level `warn`. A dead Wi-Fi link therefore stops the motors even if TCP does not notice for minutes.
2. **Disconnect.** When the client disconnects for any reason, the daemon disables the drive.
3. **Latch and explicit re-arm.** The daemon starts latched, and it latches again after a watchdog stop, an `estop` or a client disconnect. While latched, a setpoint with `"enable": true` is **ignored** (one `warn` event is sent). A setpoint with `"enable": false` clears the latch, and only after that does `"enable": true` work again. So a client must always start with `enable=false`, and a UI that sees `latched: true` should switch its own Enable off, which re-arms the daemon. A stale enable can never restart the motors after a dropout.
4. **The daemon keeps resending the command to the STM32** every cycle (about 50 ms). A later firmware watchdog can rely on this.
5. **Range check.** A setpoint with `speed` outside -100 to 100 is rejected with a `warn` event. It does not change the drive.
6. **Control loops never run over this link.** The UI sends targets and shows measurements. Any fast loop (balancing) belongs on the STM32 or on the Pi.

## Versioning

`version` is 1. A change that breaks old clients raises the number. The daemon answers a `hello` with another version with an `error` and closes the connection. New optional fields do not need a new version.

## Example session

```
> {"type":"hello","version":1,"client":"drive_ui"}
< {"type":"hello_ack","version":1,"drive":"sim","watchdog_ms":500,"status_hz":20}
> {"type":"setpoint","seq":1,"enable":false,"speed":0}
> {"type":"setpoint","seq":2,"enable":true,"speed":40}
< {"type":"status","link":true,"enabled":true,"latched":false,"target":40,"speed":40,"current_valid":true,"current_ma":350,"voltage_mv":12000,"t_ms":4350,"seq":2}
> {"type":"ping","t":1234}
< {"type":"pong","t":1234}
> {"type":"estop"}
< {"type":"event","level":"warn","text":"Emergency stop"}
< {"type":"status","link":true,"enabled":false,"latched":true,"target":0,"speed":0,"current_valid":true,"current_ma":0,"voltage_mv":12000,"t_ms":9100,"seq":2}
```

## Daemon command line

```
drive_daemon [--sim | --serial <port>] [--port 5000] [--watchdog-ms 500]
```

Without `--serial` the daemon uses the simulated drive. The serial port is a daemon setting, not something the UI sets.
