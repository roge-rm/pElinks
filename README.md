# pElinks

A small browser for Palm OS and Windows CE. Read web pages, follow links and keep bookmarks on older handhelds and slow connections.

<img src="doc/screenshots/wikipedia-360lx.png" alt="pElinks displaying Wikipedia’s 360LX section on the HP 360LX" width="640">

[Quick start](#quick-start) · [Devices](#supported-devices) · [Palm OS](#palm-os) · [Windows CE](#windows-ce) · [Screenshots](#screenshots) · [Build from source](#build-from-source)

## Quick start

1. Download the 68k or ARM PRC for Palm OS, or the Windows CE ZIP, from [GitHub Releases](https://github.com/roge-rm/pElinks/releases/latest), the [PDA apps listing](https://hunke.ws/pda/#pelinks) or the [plain HTTP downloads](http://hunke.ws/pda/lite/pelinks.html).
2. Follow the instructions for [Palm OS](#palm-os) or [Windows CE](#windows-ce).
3. Set up your connection and enter an address.

## Supported devices

| Platform | Download | Devices tested in Frond |
| --- | --- | --- |
| Palm OS 3.5 or newer with 68k support | 68k PRC | Palm IIIxe, m125, TX, AlphaSmart Dana, Sony CLIÉ SL10 and TG50 |
| Palm OS 5 or newer on ARM | ARM PRC | Palm TX |
| Windows CE 2.0 on SH-3 | Windows CE ZIP | HP 360LX |

The 68k PRC runs on all six listed Palm models. The ARM PRC adds on-device HTTPS and Gemini.

## Palm OS

1. Install the PRC with HotSync and open pElinks from the launcher. For direct HTTPS and Gemini on the ARM build, install the CA database and make a private seed for your Palm. [Palm installation](palm/README.md#install)
2. Set up your connection in **Prefs > Network**.
3. Tap the globe or choose **Page > Open address**, then enter an address.

Tap an underlined link to follow it and use the device’s page buttons to scroll. The toolbar has Back, Forward, Reload, Find, Bookmarks and Stop. On the TX, use the system input-area control to close the keyboard.

On the Dana’s full 560 × 160 screen, the page title is at the top left, the toolbar is at the top right and status messages appear at the bottom. On narrow screens, the page title is at the bottom.

Both Palm builds support HTTP and Gopher. For HTTPS through Pollen, choose **Paired** or **Plain IR** in **Prefs > Settings**. In **Plain IR**, the link to Pollen is unencrypted. [Palm network setup](palm/README.md#connect)

Use **Prefs > Settings** for page styles, external stylesheets, images, cookies and saved browsing history. Use **Tab** to switch between pages. Tap a form field to edit it, then tap Submit. On a Palm with a storage card, open or save pages and downloads, upload files and import or export XBEL bookmarks.

## Windows CE

1. Extract the Windows CE ZIP and run this command on your computer:

   ```sh
   python3 make-cab.py personalize pElinks-private.cab
   ```

2. Copy the private CAB to the handheld and open it. Make a separate CAB for each device and delete it after installing.
3. Open pElinks from **Start > Programs**. Set the date, time and time zone before browsing over HTTPS.

For updates, use the included `pElinks.cab` to keep your HTTPS seed and bookmarks. To run from CompactFlash, copy the files from the `portable` folder. [CAB installation](ce/CAB-INSTALL.md) · [CompactFlash and infrared PPP](ce/INSTALL.md)

Tap the globe or hostname, or press Ctrl+L, to enter an address. The icon bar has Back, Forward, Reload, Find, Bookmarks and Stop. Use the folder menu to open a local HTML file or save the current page. The connection icon dials a saved Remote Networking profile. Use **Browse > View** for images, page styles and external stylesheets. Ctrl+O opens a local file and Ctrl+S saves the current page. The CE build supports HTTP, HTTPS, Gopher and Gemini.

## Screenshots

The screenshots show pElinks in [Frond](https://github.com/roge-rm/frond) with a copy of the [360LX section of Wikipedia’s HP 300LX article](https://en.wikipedia.org/wiki/HP_300LX#360LX). The article text is available under [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/).

| HP 360LX address bar |
| --- |
| <img src="doc/screenshots/wikipedia-address.png" alt="The address bar on the HP 360LX with the Wikipedia link to the 360LX section" width="640"> |

| HP 360LX folder menu |
| --- |
| <img src="doc/screenshots/ce-file-menu.png" alt="The Windows CE folder menu with Open File and Save Page" width="640"> |

| HP 360LX View menu |
| --- |
| <img src="doc/screenshots/ce-view-menu.png" alt="Browse > View with Show Images, Use Page Styles and Load External Stylesheets" width="640"> |

| Palm TX over HTTPS | Palm TX settings |
| --- | --- |
| <img src="doc/screenshots/palm-tx.png" alt="pElinks displaying Wikipedia’s 360LX section over HTTPS on the Palm TX" width="160" height="240"> | <img src="doc/screenshots/palm-tx-settings.png" alt="Palm settings for HTTPS, images, stylesheets and browsing data" width="160" height="240"> |

| AlphaSmart Dana |
| --- |
| <img src="doc/screenshots/dana.png" alt="The 360LX section on the Dana, with the title at left and toolbar at right" width="560" height="160"> |

| Palm IIIxe | Palm m125 | Sony CLIÉ SL10 | Sony CLIÉ TG50 |
| --- | --- | --- | --- |
| <img src="doc/screenshots/palm-iiixe.png" alt="The 360LX section on the Palm IIIxe" width="160" height="160"> | <img src="doc/screenshots/palm-m125.png" alt="The 360LX section on the Palm m125" width="160" height="160"> | <img src="doc/screenshots/palm-clie-sl10.png" alt="The 360LX section on the Sony CLIÉ SL10" width="160" height="160"> | <img src="doc/screenshots/palm-clie-tg50.png" alt="The 360LX section on the Sony CLIÉ TG50" width="160" height="160"> |

## Build from source

- [Palm OS build guide](palm/README.md) for the 68k and ARM PRCs.
- [Windows CE build guide](ce/README.md) for SH-3 tools under Wine.

The Windows CE port uses the [ELinks renderer](upstream/) under the [GNU GPL v2](upstream/COPYING). The Palm port includes pMail code under the [GNU GPL v3](palm/pollen/COPYING). The [CE build tools](ce/build-tools/COPYING) and [Mbed TLS](third_party/mbedtls/LICENSE) have their own licence notices.
