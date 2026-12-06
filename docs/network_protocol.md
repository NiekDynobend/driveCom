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
| `setpoint` | `seq` (number), `enable` (bool), `speed` (number, -100 to 100) | The wanted drive state. **Send it repeatedly, about 20 times a second**, even when nothing changes. It is also the heartbeat. |
| `estop` | none | Disable the drive immediately and latch. Works at any time. |
| `ping` | `t` (number) | Latency probe. The daemon echoes `t` in `pong`. |

`seq` increases by 1 with every setpoint (wraps at 2^32). The daemon ignores a setpoint whose `seq` is not newer than the last accepted one in the same connection.

## Messages from the daemon to the client

| type | fields | meaning |
|---|---|---|
| `hello_ack` | `version`, `drive` (`"sim"` or `"serial"`), `watchdog_ms`, `status_hz` | Handshake answer. |
| `status` | `link` (bool), `enabled` (bool), `latched` (bool), `target` (number), `speed` (number), `current_valid` (bool), `current_ma` (number), `voltage_mv` (number), `seq` (number) | Sent `status_hz` times a second (default 20) after the handshake. `link` is false when the daemon cannot talk to the STM32. `latched` is true while enable requests are ignored (see the safety rules). `target` is what the daemon asks the drive for, `speed` is what the drive reports as applied. `seq` is the last accepted setpoint. |
| `event` | `level` (`info`, `warn`, `error`), `text` | Something happened: watchdog, estop, link lost or restored. |
| `pong` | `t` | Echo of the ping. |
| `error` | `text` | Fatal protocol problem. The daemon closes the connection after it. |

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
< {"type":"status","link":true,"enabled":true,"latched":false,"target":40,"speed":40,"current_valid":true,"current_ma":350,"voltage_mv":12000,"seq":2}
> {"type":"ping","t":1234}
< {"type":"pong","t":1234}
> {"type":"estop"}
< {"type":"event","level":"warn","text":"Emergency stop"}
< {"type":"status","link":true,"enabled":false,"latched":true,"target":0,"speed":0,"current_valid":true,"current_ma":0,"voltage_mv":12000,"seq":2}
```

## Daemon command line

```
drive_daemon [--sim | --serial <port>] [--port 5000] [--watchdog-ms 500]
```

Without `--serial` the daemon uses the simulated drive. The serial port is a daemon setting, not something the UI sets.
