# Room server with a web page (XIAO ESP32-C3 + Wio-SX1262)

Env `Xiao_C3_room_server_web`. A room server that also sits on the home Wi-Fi: chat, members, status
and settings in a browser (the page is in Bulgarian). Only invited keys can log in over the mesh.
Home network only: it is plain HTTP, so do not forward a port to it from the internet.

## Wiring

The Wio-SX1262 is stacked on the XIAO's pin headers (the C3 has no B2B socket, so a module from the
XIAO ESP32-S3 kit is used through its header pins). Pins as in `variants/xiao_c3`:

| Wio-SX1262 | XIAO C3 |
|------------|---------|
| DIO1 | D1 |
| RST | D2 |
| BUSY | D3 |
| NSS | D4 |
| RF switch (RXEN) | D5 |
| SCK / MISO / MOSI | D8 / D9 / D10 |

Connect the LoRa antenna before powering up.

## Flashing

`Xiao_C3_room_server_web-merged.bin` goes to address `0x0` (first install). The partition table
differs from the other C3 builds, so a first install must be the merged image; settings and identity of
a previous firmware are not kept.

```
esptool.py --chip esp32c3 write_flash 0x0 Xiao_C3_room_server_web-merged.bin
```

Later updates: `Xiao_C3_room_server_web.bin` over `start ota` (admin command), or at `0x10000`.

## First setup

1. Power the node. With no Wi-Fi saved it opens the access point `MeshCore-Room-XXXX` (XXXX = start of
   the room's public key), no password.
2. Join it with a phone. The setup page opens by itself (else go to `http://192.168.4.1/`).
3. Pick your network, type its password, and set a password for the web page. The node restarts.
4. From the home network open `http://room.local` (some Android phones do not resolve `.local`: use the
   IP address from your router or the `wifi` command).

If the saved network cannot be joined within 60 s after a start, the access point comes back; the setup
page then asks for the web password. While nobody is on the access point the node tries the saved
network again every 5 minutes, so a router that was slow to come back after a power cut is picked up.
Once connected it never falls back to the access point; it keeps reconnecting. The mesh works all the
time, with or without Wi-Fi.

Set the radio settings (tab "Админ" or `set radio`) to those of your mesh, then restart.

Change the admin password (`password <new>` as admin, or over USB): the build default is `password`.
The web page password is the admin password until you set one.

## Inviting members

Only members and the admin (admin password) can log in while invite-only is on (the default).

- Tab "Членове", "Наскоро чути": the adverts heard since the start, and keys that tried to log in.
  Ask the person to send an advert from the app, or to try to log in, then press "Добави".
- Or paste their 64 hex digit public key.

A member logs in from the MeshCore app like into any room; the password field can hold anything (the
key is what counts). Blocking keeps them in the list but refuses login and posts. Removing does not
take away admin rights from someone who knows the admin password: change the password too. Up to 32
members.

## Posts

Posts are kept in flash: the newest 1000, at most 30 days (once the clock has been set from the
internet). Members get the ones they have not seen, one by one, each until acknowledged, also after the
node restarts. A member who never synced gets the last 32. Posts written on the web page are sent from
the room itself, with the name typed on the page in front.

## Less airtime

- A member who is behind by several posts gets as many as fit in one message (151 bytes of UTF-8), one
  `Name: text` line each, shown as from the room. A single post looks as before, from its author.
- A companion built from this fork says at login that it reads one-byte Cyrillic
  (`src/helpers/TextPack.h`), and the room then sends it posts that way (about half the bytes for
  Bulgarian text). Other firmware gets plain UTF-8, as before. After flashing a companion with other
  firmware, log in to the room again (else the room notices after two unanswered pushes each time).

## Commands

Over USB serial, or from the app as admin.

| Command | What it does |
|---------|--------------|
| `wifi` | network, IP address, signal |
| `wifi reset` | forget the network and restart into the setup access point |
| `set web.password <pw>` | new web page password (6–64 characters), logs every browser out |
| `get room.invite`, `set room.invite on\|off` | invite-only (with `off` the guest password works again, as in the plain room server) |
| `room.post <text>` | post from the room |
| `setperm <key> <perms>` | also invites (perms 1–2) or removes (0) that key |
| `start ota` | stops the web page and starts the update page, until a restart |

## Forgotten password

`set web.password <pw>` over USB. To wipe everything: `erase` over USB, then restart.
