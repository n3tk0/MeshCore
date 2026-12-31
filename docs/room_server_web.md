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

Connect the LoRa antenna before powering up. The XIAO C3 has no Wi-Fi antenna on the board: the small
one from its box must be on its own connector too, or Wi-Fi barely works.

## Flashing

`Xiao_C3_room_server_web-merged.bin` goes to address `0x0` (first install). The partition table
differs from the other C3 builds, so a first install must be the merged image; settings and identity of
a previous firmware are not kept.

```
esptool.py --chip esp32c3 write_flash 0x0 Xiao_C3_room_server_web-merged.bin
```

Later updates: from the page (below). Without Wi-Fi: `Xiao_C3_room_server_web.bin` over `start ota`
(admin command), or at `0x10000` by cable.

## Updating from the page

Tab "Админ", "Фърмуер". Posts, members and settings stay; everybody logs in to the page again.

- **From GitHub.** The room looks for the newest `room-web-<version>` release of this repository when
  somebody opens the page (at most every 12 hours, or 30 minutes after a try that failed) and when "Провери" is pressed. A red dot on the menu
  means there is a newer one; it is installed only when you press the button. The room itself downloads
  it over HTTPS, with GitHub's certificate checked, and compares the SHA-256 from the release's
  `ota-manifest.json`. A room that runs a test build is offered the release without the dot.
- **From a file**, for a test build: the `.bin` without `merged` in its name.

Either way the image goes to the second app slot, and only an image of this very firmware is taken (not
another board's, a repeater's or a `-merged.bin`; images from before this function are refused too). The
mesh works meanwhile. If the download breaks off, the room stays as it was. The new firmware is kept once
somebody logs in to its page, after a minute on the home network, or after ten minutes without one; a
restart before that, such as a crash, goes back to the old firmware.

Releases are made by the workflow "Build Web Room Server" (a run with a version such as `v1.19.0-r1`, or a
pushed tag `room-web-v1.19.0-r1`).

## First setup

1. Power the node. With no Wi-Fi saved it opens the access point `MeshCore-Room-XXXX` (XXXX = start of
   the room's public key), no password.
2. Join it with a phone. The setup page opens by itself (else go to `http://192.168.4.1/`).
3. Pick your network, type its password, and set a password for the web page. The node restarts.
4. From the home network open `http://room.local` (some Android phones do not resolve `.local`: use the
   IP address from your router or the `wifi` command).

If the saved network cannot be joined within 60 s after a start, the access point comes back; the setup
page then asks for the web password. While nobody uses the setup page the node tries the saved
network again every 5 minutes, so a router that was slow to come back after a power cut is picked up.
Once connected it never falls back to the access point; it keeps reconnecting. The mesh works all the
time, with or without Wi-Fi.

The tabs are in the menu at the top right on a phone, and on the left on a computer.

Set the radio settings (tab "Админ" or `set radio`) to those of your mesh, then restart.

Change the admin password (`password <new>` as admin, or over USB): the build default is `password`.
The web page password is the admin password until you set one (changing it then also logs every
browser out).

## Inviting members

Only members and the admin (admin password) can log in while invite-only is on (the default).

- Tab "Членове", keys that tried to log in are on top ("Искат да влязат"), the adverts heard since the
  start under "Наскоро чути". Ask the person to try to log in, or to send an advert from the app, then
  press "Добави".
- Or paste their 64 hex digit public key.

A member logs in from the MeshCore app like into any room; the password field can hold anything (the
key is what counts). Blocking keeps them in the list but refuses login and posts. Removing does not
take away admin rights from someone who knows the admin password: change the password too. Up to 32
members.

## Posts

Posts are kept in flash: the newest 1000, at most 30 days. Members get the ones they have not seen,
until acknowledged, also after the node restarts. A member who never synced gets the last 32. Posts
written on the web page are sent from the room itself, with the name typed on the page in front.

The clock is set from the internet, by `clock sync` / `time`, or by a hardware clock (DS3231,
RV3028, PCF8563) if one is fitted. Until then the status tab says so and nothing expires. A post
written before the clock was set is marked: the page shows it without a time, and it is removed only
once a later post, written with the clock set, is 30 days old.

## When posts are sent

A post goes along a known path to the member (but for one case, below). The room learns the path when
the member logs in, sends a message, or sends an advert (a member heard directly is a neighbour; from
further away the advert's way back is used when no path is known, or the known one did not work).
Until then their posts wait.

The one flooded post: a member's app that already knows a way to the room sends its login direct,
and the room may have no way back. The app then sends the path in a packet of its own, which is not
acknowledged. If there is still no path 15 s after such a login and a post is waiting, that one post
is flooded (once per login, within the airtime limit below); the member's answer brings the path. If
that is lost too, their posts wait for an advert or a message. `-D ROOM_LOGIN_FLOOD_PUSH=0` never
floods a post. After three unanswered tries the room tries once more after 15 minutes,
1 hour, 4 hours and then every 12 hours; it goes on at once when it hears the member again (login,
message, keep-alive or advert).

After a push the room leaves the air free for the post and its ACK (longer for a member further away)
before it sends to the next member. After a restart it goes on with the members whose path is saved.

Post pushes also take at most 5% of the airtime in any hour (`ROOM_PUSH_AIRTIME_PCT`); over that they
wait. ACKs and answers to a member's own requests are not held back, and what repeaters send on is not
counted. The status tab and the `room` command show how much is used. The count starts over after a
restart.

## Less airtime

A companion built from this fork says at login what it can read; other firmware gets posts as before.
After flashing a companion with other firmware, log in to the room again (else the room notices after
two unanswered pushes each time).

- **Several posts in one packet** (this fork's companion). A member who is behind by two or more posts
  gets as many as fit in one radio packet, and the companion takes them apart again: the app and the
  screen show each as its own post, with its author and time. One ACK covers them all. Up to 176 bytes
  go in such a packet, about 6 to 9 of them per post besides the text: two posts of 50 Bulgarian
  letters (three from the same author), four of 27 letters, never more than 16. The format is described
  in `src/helpers/RoomMulti.h`.
- **One byte per Cyrillic letter** (`src/helpers/TextPack.h`), also for single posts: about half the
  bytes for Bulgarian text.
- **Other firmware** that is behind gets as many posts as fit in one message (151 bytes of UTF-8), one
  `Name: text` line each, shown as from the room. A single post looks as usual, from its author.
- If an ACK is lost, the companion does not show posts from a several-posts packet a second time (it
  remembers the last 16, until a restart). The `Name: text` form repeats the lines the member already
  has when a new post joined them before the retry.
- `-D NO_TEXT_PACK` leaves the first two out of a companion (the STM32 LilyGo T3 one, for flash).

## Commands

Over USB serial, or from the app as admin.

| Command | What it does |
|---------|--------------|
| `wifi` | network, IP address, signal |
| `wifi reset` | forget the network and restart into the setup access point |
| `set web.password <pw>` | new web page password (6–64 characters), logs every browser out |
| `get room.invite`, `set room.invite on\|off` | invite-only (with `off` the guest password works again, as in the plain room server) |
| `room` | members, posts, clock, airtime used by post pushes |
| `room.post <text>` | post from the room |
| `setperm <key> <perms>` | 2 invites (and unblocks), 1 invites to read only, 0 removes that key (a prefix will do) |
| `start ota` | stops the web page and starts the update page, until a restart |

## Forgotten password

`set web.password <pw>` over USB. To wipe everything: `erase` over USB, then restart.
