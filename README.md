# pElinks

pElinks is a port of [ELinks](https://github.com/rkd77/elinks) to Windows
CE 2.0 on the HP 360LX. 

![The HP 360LX section on Wikipedia with the compact address bar](doc/screenshots/wikipedia-360lx.png)

![Editing the full Wikipedia address](doc/screenshots/wikipedia-address.png)

Screenshots from the HP 360LX in [Frond](https://github.com/roge-rm/frond).
The [Wikipedia article text](https://en.wikipedia.org/wiki/HP_300LX#360LX)
is available under [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/).

## Install on the HP 360LX

1. Download the portable 360LX ZIP from [GitHub Releases](https://github.com/roge-rm/pElinks/releases)
   and extract it on your computer.
2. For HTTPS, open a terminal in the extracted folder and run this command
   with Python 3. Generate a separate seed for each device and keep it private.

   ```sh
   python3 tls_setup.py seed pElinks.seed
   ```

3. Copy `pElinks.exe` to a writable CompactFlash card. For HTTPS, put the
   included `pElinks.ca` and your new `pElinks.seed` in the same folder.
4. Insert the card into the 360LX and open `pElinks.exe` from My Handheld PC.
   Before opening an HTTPS page, check the device’s date, time and time zone.

To update, close pElinks and replace `pElinks.exe` and `pElinks.ca`.
Keep your existing `pElinks.seed`.

If you have the CAB kit, see the [CAB install guide](ce/CAB-INSTALL.md)
for an install with a Start menu shortcut.

For infrared PPP and other connection options, see the
[CompactFlash and connection guide](ce/INSTALL.md).

## Use it

- Choose **Open** to open a local HTML file.
- Tap the hostname or press Ctrl+L to expand the address field. Press
  Enter to load the address or Escape to return to the page.
- Choose **Connect** to dial a saved Remote Networking profile.
- Use Tab to select links and Enter to follow them. Click or Tab into a
  text field to edit it, then press Tab to save or Escape to cancel.
- Use Up and Down to scroll. Left and Right go Back and Forward.
- Choose **Browse** for history, bookmarks, Find, **Save Page** and **Show Images**.
- Press Escape to stop loading.

HTTPS uses TLS 1.2 and 1.3 on the 360LX.

pElinks is a text browser for local HTML and sites that serve HTML
directly. The CE build leaves out JavaScript. Turn on **Show Images**
to display JPEG, PNG and the first frame of GIFs in greyscale. Images
are off when you start pElinks.

## Build

The CE build uses the SH3 tools from eMbedded Visual Tools 3.0 under Wine.
See the [build instructions](ce/README.md) for the compiler and SDK setup.
The build tools and Mbed TLS source are included in this repository.

The [ELinks tree](upstream/) includes the renderer and the changes needed
to build it for CE. The pElinks window, networking and CE build are in
[ce/](ce/). pElinks is distributed under [GPLv2](upstream/COPYING).
The [build tools](ce/build-tools/COPYING) and
[Mbed TLS](third_party/mbedtls/LICENSE) include their own licence notices.
