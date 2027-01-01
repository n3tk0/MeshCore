# Third-party parts

Our own code in this folder is under GPL-3.0-only (`LICENSE`). These parts are not ours and keep their own licences.

| Part | Where | Licence |
|---|---|---|
| MeshCore, © Scott Powell / rippleradios.com and contributors | the rest of this repository, built together with this folder | MIT, `../license.txt` |
| Codec2, © David Rowe and contributors | `lib/codec2/` | LGPL-2.1, `lib/codec2/COPYING` |
| Golos Text | `tools/fonts/g*.ttf`, drawn into `core/assets.h` | SIL OFL 1.1, `tools/fonts/OFL.txt` |
| Noto Color Emoji | drawn into `core/emoji.h` | SIL OFL 1.1, `tools/fonts/OFL-emoji.txt` |
| Map data © OpenStreetMap contributors, Overture Maps Foundation | `sim/data/`, `bulgaria.l2m` of the release `l2pro-maps` | ODbL 1.0 |
| Heights: SRTM (NASA, USGS) | `bulgaria.l2h`, `sim/data/` | public domain |
| Start-up command values of the RM69A10 and HI8561 panels, © LILYGO (Xinyuan-LilyGO/cpp_bus_driver) | `variant/panels.h` only | AGPL-3.0, `variant/LICENSE-AGPL-3.0.txt` |

The full restart in `variant/P4Board.cpp` and the order, pauses and voltage with which the screen starts follow [wadamesh](https://github.com/ALLFATHER-BV/wadamesh) (GPL-3.0), which runs on real boards.

The word suggestions use the word lists of this repository, see its `README.md`.

`variant/panels.h` stays under the GNU AGPL 3.0. GPL-3.0 section 13 allows linking it with the rest; its network clause hardly concerns a device without a server, but whoever changes that file keeps the AGPL for it.

The register addresses and pins of the board are facts read from LILYGO's documentation and drivers; apart from the panel values above, none of their code is copied.

## Additional permission under GNU GPL version 3 section 7

If you modify this program, or any covered work, by linking or combining it with the ESP-IDF, the Arduino core for the ESP32, or other libraries that Espressif Systems provides for its chips (or a modified version of those libraries), the licensors of this program grant you additional permission to convey the resulting work. Corresponding Source for a non-source form of such a combination does not have to include the source code of the parts that Espressif Systems provides only in binary form.
