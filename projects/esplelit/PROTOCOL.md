# Wireless protocol (shared by espresso controller and grinder)

Goal: either device works alone, and they cooperate when both are on the network.
A phone browser is the "app"; no install needed. A native app or Home Assistant
can use the same API later.

## Discovery and transport
- Both devices join home Wi-Fi (STA). If no Wi-Fi is configured or it fails for
  60 s, they start a setup AP (`espLELIT-setup`, `grinder-setup`) with a captive page.
- mDNS hostnames `esplelit.local` and `grinder.local`, plus service
  `_espresso-lab._tcp` with TXT `dev=lelit` / `dev=grinder`, `v=1`.
- HTTP on port 80: REST under `/api/…`, WebSocket at `/ws`, UI at `/`.
- All JSON. Temperatures °C, pressure bar, time ms, grind position in the
  grinder's own unit (see below).

## WebSocket envelope
```json
{"v":1, "dev":"lelit", "type":"state", "data":{ ... }}
```
`type` is one of `state` (periodic snapshot, ~4 Hz while active, 1 Hz idle),
`event` (one-off: shot_start, shot_end, fault, grinder_arrived), `cmd`
(client → device), `ack` (`{"id":…, "ok":true|false, "err":"…"}`).
Commands carry an `id` chosen by the client so acks can be matched.

## Espresso controller (`dev: "lelit"`)
State `data`:
```json
{"state":"READY","temp":93.1,"setpoint":93.0,"heat":0.18,"pressure":0.0,
 "shot_ms":0,"steam":false,"fault":null,"bean":"house-blend","uptime":1234,
 "heater":"pid|stock","brew_temp":92.4,"offset":3.0,"offset_suggested":3.2,"offset_shots":4}
```
Commands (WebSocket `cmd` or REST):
| cmd | REST | data |
|---|---|---|
| `power` | `POST /api/power` | `{"on":true}` |
| `setpoint` | `POST /api/setpoint` | `{"brew":93.0}` or `{"steam":140}` |
| `select_bean` | `POST /api/beans/select` | `{"name":"house-blend"}` |
| `reset_fault` | `POST /api/fault/reset` | `{}` |
| `autotune` | `POST /api/autotune` | `{"start":true}` |
| `apply_offset` | `POST /api/offset/apply` | `{}` (use the learned brew offset) |
Other REST: `GET /api/state`, `GET/PUT /api/settings`, `GET/PUT /api/beans`.

Bean recipe:
```json
{"name":"house-blend","brew_temp":93.0,"dose_g":18.0,"yield_g":36.0,"dose_s":9.5,
 "preinfuse_s":0,"grind":{"position":1.25,"preset":"espresso-1"}}
```
`grind.position` (knob turns) is what gets sent; `grind.preset` is a label.

## Grinder (`dev: "grinder"`)
Owned by the grinder project (`projects/grinder-memory/`); summary of what the
espresso side relies on:
- **Unit:** `position` is a float in **knob turns** from a user-calibrated
  burr-touch zero, positive = coarser.
- `GET /api/state` → `{"position":1.25,"target":1.25,"homed":true,"busy":false,
  "error":null,"presets":[{"id":"espresso-1","name":"Espresso 1","position":1.25}]}`
  (`homed` = zero is calibrated and position is trusted).
- `POST /api/grind/goto` `{"position":1.25}` or `{"preset":"espresso-1"}`.
  Returns **409** if not homed.
- `POST /api/grind/stop`, `POST /api/grind/zero`.
- `GET/POST /api/presets`, `DELETE /api/presets/{id}`.
- WebSocket events: `arrived`, `stalled`, `limit`, `hand_moved`.

The espresso recipe stores the **raw position** (authoritative) plus the preset
id as a label, so a recipe still works if presets are renamed.

### Grinder dosing (grinder project, PR 7)
A relay across the PL53's grind switch (keepalive-held, stock switch still works).
- `grind` args `{"preset":"id"}` | `{"seconds":9.5}` | `{"grams":18}`, optional
  `{"position":1.25}` (moves first, then grinds). With a preset the grinder uses
  its stored position and dose (`dose_g` if a scale is present, else `dose_s`).
- `grind_stop`, `tare`. `save_preset` also takes `dose_s`, `dose_g`.
- State adds `dose: {grinding, waiting, mode:"time"|"weight"|"", target,
  elapsed_s, scale, weight_g}` (250 ms pushes while grinding).
- Events: `dose_done`, `dose_stopped`, `dose_aborted` (value = seconds),
  `dose_weight` (value = settled grams).
Bean recipes store `grind.position`, `dose_s` and `dose_g`; the knob sends
`grind` with explicit values from the active bean.

## Knob remote (`projects/knob/`)
The Waveshare knob is a client only: it opens a WebSocket to each device and
sends `cmd` messages, with `data: {"cmd": "...", "args": {...}}` on both devices.
- Espresso: `setpoint`, `power`, `select_bean`, `reset_fault`; reads beans with
  `GET /api/beans`, saves a grind to a recipe with `PUT /api/beans`.
- Grinder (confirmed by the grinder project): `nudge {"delta":0.02}` (signed turns,
  coalesced and clamped by the grinder, needs homed), `goto {position|preset}`,
  `save_preset {id,name}`, `delete_preset`, `stop`, `jog`, `zero`, `home`, `state`.
  Acks: `{"type":"ack","data":{"id":N,"ok":bool,"err":null|"not_homed"|...}}`.
  Events include `arrived`, `stalled`, `limit`, `hand_moved`, `homed`, `stopped`.

## Security
Local network only. Optional shared PIN in settings; when set, every request must
carry header `X-Pin` (WebSocket: `?pin=` on connect). No cloud.
