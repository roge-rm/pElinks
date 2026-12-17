# pElinks

pElinks is a port of [ELinks](https://github.com/rkd77/elinks) to Windows
CE 2.0 on the HP 360LX. 

![The HP 360LX section on Wikipedia with the compact address bar](doc/screenshots/wikipedia-360lx.png)

![Editing the full Wikipedia address](doc/screenshots/wikipedia-address.png)

Screenshots from the HP 360LX in [Frond](https://github.com/roge-rm/frond).
The [Wikipedia article text](https://en.wikipedia.org/wiki/HP_300LX#360LX)
is available under [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/).

## Install on the HP 360LX

1. Download the 360LX ZIP and extract it on your computer. [GitHub Releases](https://github.com/roge-rm/pElinks/releases)
2. In the extracted folder, run this with Python 3 to make your install CAB.

   ```sh
   python3 make-cab.py personalize pElinks-private.cab
   ```

3. Copy `pElinks-private.cab` to the 360LX and open it. Accept the install
   folder, then open pElinks from Start > Programs. Set the date, time
   and time zone before browsing over HTTPS.

Make a separate private CAB for each device and delete it after installing.
To update a CAB install, close pElinks and install the included `pElinks.cab`
in the same folder. Your HTTPS seed and bookmarks stay in place.
See the [CAB install guide](ce/CAB-INSTALL.md) for Start > Run and removal.

To run straight from CompactFlash, use the files in the ZIP’s `portable` folder.
See the [CompactFlash and connection guide](ce/INSTALL.md) for that setup
and for getting online over infrared PPP.

## Use it

- Choose **Open** to open a local HTML file.
- Tap the hostname or press Ctrl+L to expand the address field. Press
  Enter to load the address or Escape to return to the page.
- Choose **Connect** to dial a saved Remote Networking profile.
- Use Tab to select links and Enter to follow them. Click or Tab into a
  text field to edit it, then press Tab to save or Escape to cancel.
- Use Up and Down to scroll. Left and Right go Back and Forward.
- Choose **Browse** for history, bookmarks, Find, **Save Page** and **Show Images**.
- Press Ctrl+T to open a tab and Ctrl+W to close it. Switch tabs from the Browse menu.
- Use **Browse > Settings** for a proxy, saved history, persistent cookies and basic page styles.
- Press Escape to stop loading.

HTTPS uses TLS 1.2 and 1.3 on the 360LX. You can also open Gopher menus
and Gemini capsules.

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
