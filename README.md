# pElinks

A small web browser for Palm OS and Windows CE. Read text, follow links
and keep bookmarks on older handhelds and slow connections.

[Download from GitHub](https://github.com/roge-rm/pElinks/releases/latest) · [PDA apps listing](https://hunke.ws/pda/#pelinks) · [Plain HTTP downloads](http://hunke.ws/pda/lite/pelinks.html)

| Platform | Download | Devices tested in Frond |
| --- | --- | --- |
| Palm OS 3.5 or newer with 68k support | Palm PRC | Palm IIIxe, m125, TX, AlphaSmart Dana, Sony CLIÉ SL10 and TG50 |
| Windows CE 2.0 on SH-3 | Windows CE ZIP | HP 360LX |

## Palm OS

<img src="doc/screenshots/palm-tx.png" alt="pElinks displaying Wikipedia’s 360LX section on the Palm TX" width="160" height="240">

<details>
<summary>The same article on other Palm devices</summary>

<p><strong>AlphaSmart Dana</strong></p>
<img src="doc/screenshots/dana.png" alt="The 360LX section on the Dana, with the title at left and toolbar at right" width="560" height="160">

<table>
  <tr>
    <th>Palm IIIxe</th>
    <th>Palm m125</th>
    <th>Sony CLIÉ SL10</th>
    <th>Sony CLIÉ TG50</th>
  </tr>
  <tr>
    <td><img src="doc/screenshots/palm-iiixe.png" alt="The 360LX section on the Palm IIIxe" width="160" height="160"></td>
    <td><img src="doc/screenshots/palm-m125.png" alt="The 360LX section on the Palm m125" width="160" height="160"></td>
    <td><img src="doc/screenshots/palm-clie-sl10.png" alt="The 360LX section on the Sony CLIÉ SL10" width="160" height="160"></td>
    <td><img src="doc/screenshots/palm-clie-tg50.png" alt="The 360LX section on the Sony CLIÉ TG50" width="160" height="160"></td>
  </tr>
</table>

</details>

1. Install the PRC with HotSync and open pElinks from the launcher.
2. Set up your connection in **Prefs > Network**.
3. Tap the globe or choose **Page > Open address**, then enter an HTTP URL.

Tap an underlined link to follow it and use the device’s page buttons
to scroll. The toolbar has Back, Forward, Reload, Find, Bookmarks and Stop.
On the TX, use the system input-area control to close the keyboard.

The same PRC runs on all six listed Palm models. On the Dana’s full
560 × 160 screen, the page title is at the top left, the toolbar is at
the top right and status messages appear at the bottom. On narrow
screens, the page title is at the bottom.

The Palm build reads HTML and plain text up to 48 KiB per page when
there’s enough free heap. For Wikipedia and other HTTPS sites, use a
local reader server that serves small pages over HTTP.

## Windows CE

![pElinks displaying Wikipedia’s 360LX section on the HP 360LX](doc/screenshots/wikipedia-360lx.png)

1. Extract the Windows CE ZIP and run this command on your computer:

   ```sh
   python3 make-cab.py personalize pElinks-private.cab
   ```

2. Copy the private CAB to the handheld and open it. Make a separate CAB
   for each device and delete it after installing.
3. Open pElinks from **Start > Programs**. Set the date, time and time
   zone before browsing over HTTPS.

For updates, use the included `pElinks.cab` to keep your HTTPS seed and
bookmarks. To run from CompactFlash, copy the files from the `portable`
folder. [CAB installation](ce/CAB-INSTALL.md) · [CompactFlash and infrared PPP](ce/INSTALL.md)

Tap the globe or hostname, or press Ctrl+L, to enter an address. The
icon bar has Back, Forward, Reload, Find, Bookmarks and Stop. The folder
opens a local HTML file, the connection icon dials a saved Remote
Networking profile, and the menu opens Browse. The CE build supports
HTTP, HTTPS, Gopher and Gemini.

The screenshots show a local copy of the [360LX section of Wikipedia’s HP 300LX article](https://en.wikipedia.org/wiki/HP_300LX#360LX)
in [Frond](https://github.com/roge-rm/frond). The article text is available
under [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/).

## Build from source

- [Palm OS build guide](palm/README.md) for the 68k PRC.
- [Windows CE build guide](ce/README.md) for SH-3 tools under Wine.

pElinks uses the [ELinks renderer](upstream/) on Windows CE and is
distributed under the [GNU GPL v2](upstream/COPYING).
The [CE build tools](ce/build-tools/COPYING) and
[Mbed TLS](third_party/mbedtls/LICENSE) have their own licence notices.
