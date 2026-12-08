# Plan: Mesh app (Meshtastic on the Heltec V4 or RAK4631)

Status: plan only. Not being built yet (Ian, Dec 8).

## Goal
The knob as a screen and controller for a Meshtastic radio: read messages, see who's around,
send quick replies with the knob, buzz on new messages.

## How it connects
Meshtastic's phone API over BLE. The knob is a BLE central (NimBLE is already enabled in
`sdkconfig.defaults`).
- Service `6ba1b218-15a8-461f-9fa8-5dcae273eafd`
  - ToRadio `f75c76d2-129e-4dad-a1dd-7866124401e7` (write one `ToRadio` protobuf per write)
  - FromRadio `2c55e69e-4993-11ed-b878-0242ac120002` (read one `FromRadio` per read until empty)
  - FromNum `ed9da18c-a800-4f66-a670-aa7547e34453` (notify: "there is more to read")
- Start-up: connect, MTU 512, subscribe FromNum, write `ToRadio{want_config_id = random}` (field 3),
  drain FromRadio: `my_info` (3), `node_info` (4), `channel` (10), ... until
  `config_complete_id` (7) echoes the id. After that, `packet` (2) carries messages.
- Text messages are `MeshPacket.decoded` with portnum `TEXT_MESSAGE_APP`. Sending: `ToRadio.packet`
  (field 1) with `to = 0xFFFFFFFF` (broadcast) or a node number.
- Protobufs: generate C with nanopb from `meshtastic/protobufs` (`mesh.proto`, `portnums.proto`,
  and what they import), only the messages above, with field size options to keep it small.
- Pairing: the radio asks for a 6-digit PIN (shown on the Heltec's OLED, or fixed in its config).
  The knob takes it with the dial, one digit at a time; NimBLE stores the bond so it's asked once.

## Limits to design around
- **One BLE client per radio.** While the knob is connected, the Meshtastic phone app can't use
  that radio. Plan: knob on the Heltec (Ian's "display/interaction device"), phone on the RAK, or
  a "Disconnect" button on the knob to hand the radio back to the phone.
- On ESP32 Meshtastic nodes, turning on the node's Wi-Fi turns its Bluetooth off, so the Heltec
  stays in BLE mode for this.
- Battery: keeping a BLE link costs little; scanning costs more. Scan only when the app opens or
  the link drops.

## Knob app (when built)
- Needs `KNOB_NEEDS_BLE`. Settings in NVS `mesh`: the paired radio's address.
- Screens: conversation list (turn to scroll, tap to open), conversation (last messages, turn to
  pick a canned reply: "OK", "On my way", "Where are you?", "Yes", "No", plus Ian's own list),
  nodes (name, last heard, SNR, battery, hops).
- **Launcher change needed:** a "keep running in background" option, so the BLE link and the
  new-message buzz work while another app (Sonos) is on screen. Proposed: a `background` flag
  plus `start()`/`stop()` hooks in `knob_app_t`, and a small badge on the ring icon for unread.

## Open questions for Ian
- [ ] Which radio does the knob pair with: Heltec V4 (as said) or the RAK? Phone keeps the other?
- [ ] Your canned replies.
- [ ] Show a simple position/distance list for nodes with GPS? (No map tiles on the knob.)
