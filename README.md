# pElinks

pElinks is a small web browser for handhelds running Windows CE or
Palm OS. It is made for reading text and following links on older
devices and slow connections.

## Supported devices

| Build | Requirements | Tested devices |
| --- | --- | --- |
| Windows CE | Windows CE 2.0, SH-3 | HP 360LX |
| Palm OS | Palm OS 3.5 or newer, 68k or Palm OS 5 with 68k compatibility | Palm IIIxe, Palm m125, Palm TX, AlphaSmart Dana, Sony CLIÉ SL10 and TG50 |

The Palm models were tested in [Frond](https://github.com/roge-rm/frond)
with the same PRC. The Dana uses its full 560 × 160 display.

## Screenshots

![Wikipedia article on Windows CE](doc/screenshots/wikipedia-360lx.png)

![A local article on the Palm TX](doc/screenshots/palm-tx.png)
![Opening an address on the Palm IIIxe](doc/screenshots/palm-iiixe.png)

![Opening an address on the AlphaSmart Dana](doc/screenshots/dana.png)

Screenshots from Frond. The Windows CE screenshot shows the
[Wikipedia article on the 360LX](https://en.wikipedia.org/wiki/HP_300LX#360LX),
available under [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/).

## Download and install

Get the latest files from [GitHub Releases](https://github.com/roge-rm/pElinks/releases/latest)
or the [PDA apps listing](https://hunke.ws/pda/). On an older browser,
use the [plain HTTP download page](http://hunke.ws/pda/lite/).

### Palm OS

Install the PRC with HotSync and open pElinks from the launcher. Set up
your connection in Prefs > Network. Tap Address to open an HTTP page,
tap an underlined link to follow it and use the page buttons to scroll.
Find searches the open page. Bookmarks are in the menu.

The Palm build reads HTML and plain text up to 16 KiB. For HTTPS sites
such as Wikipedia, use a reader server on your local network that
fetches the article and serves small HTML pages over HTTP.

### Windows CE

Download and extract the Windows CE ZIP. On your computer, run:

```sh
python3 make-cab.py personalize pElinks-private.cab
```

Copy the private CAB to the handheld and open it. Launch pElinks from
Start > Programs. Set the date, time and time zone before using HTTPS.
Make a separate private CAB for each device and delete it after
installing. For updates, use the included `pElinks.cab` so your HTTPS seed
and bookmarks stay in place.

Choose Connect to dial a saved profile. Tap the hostname or press Ctrl+L
to edit the address. Choose Open for local HTML files. Browse has the
history, bookmarks, Find, tabs, Save Page and Show Images. Press Escape
to stop loading. The CE build also supports HTTPS, Gopher and Gemini.

See the [CAB install guide](ce/CAB-INSTALL.md) and the
[CompactFlash and connection guide](ce/INSTALL.md) for portable use and
infrared PPP.

## Build

- [Palm OS](palm/README.md) builds one 68k PRC with prc-tools and PilRC.
- [Windows CE](ce/README.md) uses the SH-3 tools from eMbedded Visual
  Tools 3.0 under Wine.

The Windows CE build uses the [ELinks renderer](upstream/). pElinks is
distributed under the [GNU GPL v2](upstream/COPYING).
The [CE build tools](ce/build-tools/COPYING) and
[Mbed TLS](third_party/mbedtls/LICENSE) have their own licence notices.
