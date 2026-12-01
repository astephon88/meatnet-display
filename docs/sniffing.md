# Measuring a live MeatNet network

The MeatNet spec is a draft, so pushing, pacing and relaying are measured
on a real network rather than guessed. There are two tools:

- **`meatnet-trace`** (this host, no extra hardware): a listen-only node. It
  links to Gauges and Engines and logs everything they send to a linked node.
- **An nRF52840 USB dongle running Nordic's nRF Sniffer for Bluetooth LE**:
  watches other devices' connections at the radio level (Engine→Gauge,
  phone→Gauge, our board→Gauge). A normal adapter such as this host's Intel
  AX201 can't do this.

## 1. `meatnet-trace`

```sh
env PATH=/usr/bin:/bin cmake --build build-sys -j          # builds linux/meatnet-trace
./build-sys/linux/meatnet-trace --out e1.jsonl G000001CA8 E000002067
./build-sys/linux/meatnet-trace --out e2.jsonl --topology   # also asks each node who it links
tools/trace_report.py e1.jsonl            # --frames lists every frame
```

- **It writes nothing** except, with `--topology`, one Read Node List and one
  Read Network Topology per node. In particular it sends no association,
  heartbeats or relays, so everything logged is what a node sends unprompted.
- **One `rx` line per notification.** Several frames on one line shared a
  notification. In the report, "0 frames" means a frame that continues in the
  next notification.
- **Free the Gauge's connection slots first.** Clear the board's upstream
  links or power it off; the Gauge accepts only a few connections. Don't run
  the Linux `meatnet` unit at the same time.
- **Interval limit.** BlueZ here can't use intervals above about 50 ms. Nodes
  use 500 ms with each other, so per-notification packing may differ from a
  real node link. Message cadence shouldn't.

## 2. nRF Sniffer (nRF52840 dongle)

One-time setup. Version numbers change, so follow Nordic's current "nRF
Sniffer for Bluetooth LE" user guide for the details.

1. Download nRF Sniffer for Bluetooth LE from Nordic.
2. Program the dongle with the sniffer firmware for the nRF52840 dongle:
   nRF Connect for Desktop → Programmer. Press the dongle's side button to
   enter its bootloader.
3. Install Wireshark and tshark (`sudo apt install wireshark tshark`), and
   add yourself to the `wireshark` and `dialout` groups.
4. Copy the package's `extcap/` files into `~/.config/wireshark/extcap/`, and
   install its Python requirements (`pip install -r requirements.txt`).
5. `tshark -D` should now list an `nRF Sniffer for Bluetooth LE` interface.
   Check the field names with `tshark -G fields | grep -E '^F.*(nordic_ble|btle\.data_header)'`;
   `tools/sniff_report.py` expects `nordic_ble.direction`,
   `nordic_ble.event_counter` and `btle.data_header.*`.

Capturing one connection:

- **Pick the device to follow** (the Gauge, by its address or name) in
  Wireshark's nRF Sniffer toolbar. A started capture can also be saved from
  the GUI.
- **The sniffer must see the connection being made** (CONNECT_IND), so start
  capturing first, then cause a reconnect:
  - power-cycle the Engine to catch Engine→Gauge,
  - force-stop and reopen the app to catch phone→Gauge,
  - toggle the board's Gauge link to catch board→Gauge.
- MeatNet links aren't encrypted (nobody pairs), so ATT payloads are readable.
- Save the capture as pcapng and run `tools/sniff_report.py capture.pcapng`
  (`--frames` lists every MeatNet frame).

What the report gives, per connection and direction:
- connection parameters,
- ATT write command vs write request vs notification, and payload sizes,
- MeatNet frames per write,
- frame types with intervals,
- data packets per connection event,
- retransmissions,
- **stalls**: more than 1 s of retransmitting, which is what a peer not
  taking writes looks like, with the frames sent just before.

## Experiments

| | Setup | Question |
|---|---|---|
| E1 | board off; `meatnet-trace` on the Gauge and Engine, 30 min, app open part of the time | What does each node send a linked node: heartbeat interval, statuses, packing, relays? |
| E2 | `meatnet-trace --topology` | Which links exist between the Engine, the Gauge and the probe? |
| E3 | sniffer on Engine→Gauge, 30 min with the app | Does the Engine relay to the Gauge? What, how often, how packed, and with which write type? Does the Gauge ever stall? |
| E4 | sniffer on phone→Gauge, including a Gauge log read | The same for the app. |
| E5 | sniffer on board→Gauge, with relays (on since 2026-12-01) | What differs from E3? Does anything still upset the Gauge? |

Findings go into CLAUDE.md's lessons, with the measured numbers.
