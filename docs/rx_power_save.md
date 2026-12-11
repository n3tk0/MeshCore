# Receive power save: `radio.rxps`

Ported from Dutch-MeshCore (dmc-dev a12967fe, MIT). Their `cpu.freq` knob was not taken.

An optional setting that cuts the radio's idle current on repeaters, room servers and companions. It is **off by
default**: a node that never sets it behaves exactly as before. On a solar Xiao nRF52840 + Wio SX1262
repeater the radio listening all the time (~5-6 mA) is the largest constant load once the CPU sleeps.

## `radio.rxps`: receive duty cycle

```
get radio.rxps
set radio.rxps off|1|2|3
```

Supported radios: **SX1262, SX1268, LLCC68 and LR2021** (the chip's own RX
duty-cycle mode; the LR2021, e.g. the SenseCAP MeshTracker X1, is not tried on
hardware yet). Other radios (SX127x, LR1110/LR1121, STM32WL, ESP-NOW) reply
`unsupported`. The setting takes effect immediately, is stored in
`/prefs.json` (`radio.rxps`), and is applied again at boot.

Instead of listening all the time, the radio listens for a short window,
sleeps, and repeats. A sender's preamble is long enough that at least one
listen window always falls inside it. When the radio hears a preamble it stays
awake and receives the packet normally.

### The guard math

`P` = the sender's preamble in symbols. MeshCore (v1.16 and later) sends 32
symbols at SF5-8 and 16 at SF9-12. `m` = the number of symbols the radio needs
to hear to detect a preamble. The level sets `m`:

| level | m (SF7-12) | m (SF5/6) | idea |
|---|---|---|---|
| 1 | 12 | 16 | extra margin |
| 2 | 8 | 12 | the Semtech minimum preamble length |
| 3 | 6 | 10 | the minimum a LoRaWAN receive window listens for |

Two rules decide the timing:

1. **Capture.** Worst case, the preamble starts just too late in one listen
   window to be detected there. The next window must still fall inside it with
   `m` symbols to spare, so the whole time the radio is not listening per cycle
   (sleep plus the wake-up and TCXO start-up time) is at most `P - 2m` symbols.
2. **Post-preamble timeout.** After detecting a preamble, the chip waits
   `2 × rx + sleep` for the header and goes back to sleep if none arrives. The
   rest of the preamble, the sync word and the explicit header (plus one
   symbol margin) must fit in that time. The listen window is lengthened until
   they do.

If `P - 2m` leaves no real sleep time (less than the TCXO start-up time plus
1 ms), the radio stays in continuous receive and `get radio.rxps` says
`inactive`. The math is recomputed every time receive is restarted, so
`set radio`, temporary radio params and SF changes are picked up automatically.

The native test `test_rx_powersave` checks every SF (5-12), several bandwidths
and every level at 1/8-symbol phase steps, and confirms no preamble start can
be missed.

### What it gives (BW, SF → share of time listening, listen/sleep ms)

Computed for a 5 ms TCXO (Heltec V3/V4 and most SX1262 modules):

| preset | level 1 | level 2 | level 3 |
|---|---|---|---|
| SF8 / 62.5 kHz (DMC default) | 63% (55/33) | 42% (47/66) | 34% (42/82) |
| SF7 / 62.5 kHz | 64% | 43% | 36% |
| SF7 / 125 kHz | 66% | 46% | 39% |
| SF9-11 (16-symbol preamble) | inactive | inactive | ~71% |

At SF9 and above, MeshCore uses a 16-symbol preamble, so there is barely any
room to sleep. The feature is mainly useful at SF7 and SF8.

### Estimated current (SX1262, datasheet figures, not measured yet)

| | continuous RX | level 2 @ SF8/62.5 | level 3 @ SF8/62.5 |
|---|---|---|---|
| RX, DC-DC, normal gain (4.6 mA) | 4.6 mA | ~2.0 mA | ~1.7 mA |
| RX, DC-DC, boosted gain (5.3 mA) | 5.3 mA | ~2.3 mA | ~1.9 mA |

The estimate includes the TCXO start-up each cycle (~5 ms at ~1.5 mA). Sleep
current (~1 µA) is negligible. Front-end modules and LNAs that the board keeps
powered (for example the Heltec V4 FEM) are not switched by the duty cycle, so
their current stays the same.

### Trade-offs and caveats

- **Older senders.** Firmware older than v1.16 sends a 16-symbol preamble at
  SF7/8 too. With `radio.rxps` on, packets from such nodes can be missed: at
  level 2 and SF8 they are caught in only part of the phases. Only turn it on
  when the nodes around you run v1.16 or later.
- **Noise floor.** Each RSSI read has to wait for the next listen window, so with `rxps` on
  the noise floor is measured in one ~30 ms burst of continuous receive every
  60 s instead of continuously (`RXPS_NOISE_FLOOR_INTERVAL_MS`). The floor in
  `get stats` updates more slowly.
- **`int.thresh` and `cad`.** Both still work. Before each transmit the radio
  is woken and listens again, so the RSSI or CAD check runs on a live receiver.
- **Weak signals.** Detection with only `m` symbols has less margin near the
  sensitivity limit than continuous receive, where the whole preamble is
  available. Level 1 keeps the most margin. Packets at the edge of range
  are the first to be lost.
- **Latency.** None to speak of: a packet is received as soon as its preamble
  is caught, which is always within the preamble.

## Needs hardware testing

- Real current figures on a Heltec V3/V4 and a RAK4631 with each level.
- Packet loss at each level against continuous receive, including weak links
  and senders running older firmware.
- Boards with RXEN/TXEN pin-driven RF switches (E22 modules and similar), and
  boards with an external FEM/LNA.
