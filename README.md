# pElinks

A small browser for Palm OS, Windows CE and Windows Mobile. Read web pages, follow links and keep bookmarks on older handhelds and slow connections.

<img src="doc/screenshots/wikipedia-360lx.png" alt="pElinks displaying Wikipedia’s 360LX section on the HP 360LX" width="640">

[Quick start](#quick-start) · [Devices](#supported-devices) · [Install](#install) · [Browse](#browse) · [Screenshots](#screenshots) · [Build from source](#build-from-source)

## Quick start

1. Download the Palm OS PRC, or the ZIP for Windows CE, Handheld PC on ARM or Windows Mobile, from [GitHub Releases](https://github.com/roge-rm/pElinks/releases/latest), the [PDA apps listing](https://hunke.ws/pda/#pelinks) or the [plain HTTP downloads](http://hunke.ws/pda/lite/pelinks.html).
2. [Install it](#install) on your device.
3. Set up your connection and [enter an address](#browse).

## Supported devices

| Platform | Download | Protocols | Tested in Frond |
| --- | --- | --- | --- |
| Palm OS 3.5 or newer with 68k support | `palm-68k.prc` | HTTP, Gopher, HTTPS through Pollen | Palm IIIxe, m125, TX, AlphaSmart Dana, Sony CLIÉ SL10 and TG50 |
| Palm OS 5 or newer on ARM | `palm-arm.prc` | HTTP, Gopher, HTTPS, Gemini | Palm TX |
| Windows CE 2.0 on SH-3 | `hpc-sh3.zip` | HTTP, HTTPS, Gopher, Gemini | HP 360LX |
| Windows CE 2.11 and 3.0 on StrongARM Handheld PCs, including Handheld PC 2000 | `hpc-arm.zip` | HTTP, HTTPS, Gopher, Gemini | HP Jornada 720 and 820 |
| Windows Mobile 2003 through 6.5 on ARM touchscreen devices | `winmobile-arm.zip` | HTTP, HTTPS, Gopher, Gemini | Pocket PC 2003 SE, Windows Mobile 5 and Windows Mobile 6.5 Professional |

The devices in the table were tested in [Frond](https://github.com/roge-rm/frond). Physical devices were not tested for this release. The Jornada 728 uses the same download as the 720. On Windows Mobile:

- All three systems opened and reflowed local HTML.
- 6.5 Professional passed CAB installation and upgrade, HTTP browsing and HTTPS certificate checks.
- 6.5 Professional kept a typed address during rotation and restored the bottom, two-row toolbar after a restart. The bottom toolbar stayed above the on-screen keyboard.

## Install

### Palm OS

1. Install the PRC with HotSync and open pElinks from the launcher.
2. For direct HTTPS and Gemini on the ARM build, install the CA database and make a private seed for your Palm. [Palm installation](palm/README.md#install)
3. Set up your connection in **Prefs > Network**. [Palm network setup](palm/README.md#connect)

For HTTPS through Pollen, choose **Paired** or **Plain IR** in **Prefs > Settings**. In **Plain IR**, the link to Pollen is unencrypted.

For Wikipedia over IR, enable **Settings > Dial-up > Web proxy** on Pollen and choose **Tab > Pollen Wikipedia** in pElinks. The web proxy uses plain HTTP over IR. [Reading large pages](palm/README.md#connect)

### Windows CE

1. Extract the Windows CE ZIP, or the Handheld PC ARM ZIP for a Jornada 720, 728 or 820, and run this command on your computer:

   ```sh
   python3 make-cab.py personalize pElinks-private.cab
   ```

2. Copy the private CAB to the handheld and open it. Make a separate CAB for each device and delete it after installing.
3. Open pElinks from **Start > Programs**. Set the date, time and time zone before browsing over HTTPS.

For updates, use the included `pElinks.cab` to keep your HTTPS seed and bookmarks. To run from CompactFlash, copy the files from the `portable` folder. [CAB installation](ce/CAB-INSTALL.md) · [CompactFlash and infrared PPP](ce/INSTALL.md)

### Windows Mobile

1. Install the ARM ZIP with the [CAB instructions](ce/CAB-INSTALL.md), or copy the [portable files](ce/MOBILE-INSTALL.md) to the device.
2. Connect to your network in Windows Mobile.

## Browse

Tap an underlined link to follow it. On Windows CE and Windows Mobile, the scrollbar appears when a page needs scrolling.

| | Palm OS | Windows CE | Windows Mobile |
| --- | --- | --- | --- |
| Enter an address | Tap the globe or choose **Page > Open address** | Tap the globe or hostname, or press Ctrl+L | Tap the address and type with the on-screen keyboard |
| Toolbar | Back, Forward, Reload, Find, Bookmarks and Stop | Back, Forward, Reload, Find, Bookmarks and Stop | Back, Forward and one button that changes between **Go**, **Reload** and **Stop** |
| Files | Open or save pages and downloads, upload files and import or export XBEL bookmarks on a storage card | The folder menu opens a local HTML file or saves the current page. Ctrl+O opens, Ctrl+S saves | **Browse** has files, connections, history, bookmarks, Find, tabs and settings |
| Settings | **Prefs > Settings** for page styles, external stylesheets, images, cookies and saved browsing history | **Browse > View** for images, page styles and external stylesheets | **Browse > View** for images, page styles and external stylesheets |

### Palm OS

- Use the device's page buttons to scroll and **Tab** to switch between pages.
- Tap a form field to edit it, then tap Submit.
- On the TX, use the system input-area control to close the keyboard.
- On the Dana's full 560 × 160 screen, the page title is at the top left, the toolbar is at the top right and status messages appear at the bottom. On narrow screens, the page title is at the bottom.

### Windows CE

The connection icon dials a saved Remote Networking profile. Images are in colour on the Jornadas.

### Windows Mobile

- The toolbar starts as one row at the top. In **Browse > Settings > Toolbar**, choose **Top** or **Bottom** and **One Row** or **Two Rows**. The second row adds Find, Bookmarks, Stop, File, Connect and Close shortcuts. pElinks saves both choices.
- The page and toolbar fit the screen when you switch between portrait and landscape.

## Screenshots

The screenshots show pElinks in [Frond](https://github.com/roge-rm/frond) with a copy of the [360LX section of Wikipedia’s HP 300LX article](https://en.wikipedia.org/wiki/HP_300LX#360LX). The article text is available under [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/).

### HP 360LX

| Address bar |
| --- |
| <img src="doc/screenshots/wikipedia-address.png" alt="The address bar on the HP 360LX with the Wikipedia link to the 360LX section" width="640"> |

| Folder menu |
| --- |
| <img src="doc/screenshots/ce-file-menu.png" alt="The Windows CE folder menu with Open File and Save Page" width="640"> |

| View menu |
| --- |
| <img src="doc/screenshots/ce-view-menu.png" alt="Browse > View with Show Images, Use Page Styles and Load External Stylesheets" width="640"> |

### HP Jornada 720

| Wikipedia over HTTPS |
| --- |
| <img src="doc/screenshots/jornada-720.png" alt="The 360LX section of Wikipedia over HTTPS on the HP Jornada 720" width="640"> |

### Windows Mobile

| Portrait, two toolbar rows at the top | Landscape, one toolbar row at the bottom |
| --- | --- |
| <img src="doc/screenshots/windows-mobile-portrait.png" alt="The HP 360LX Wikipedia section in portrait on Windows Mobile, with two toolbar rows at the top" width="240"> | <img src="doc/screenshots/windows-mobile-landscape.png" alt="The same page reflowed in landscape on Windows Mobile, with one toolbar row at the bottom" width="320"> |

### Palm OS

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
- [Windows CE and Windows Mobile build guide](ce/README.md) for SH-3 and ARM tools under Wine.

The Windows CE port uses the [ELinks renderer](upstream/) under the [GNU GPL v2](upstream/COPYING). The Palm port includes pMail code under the [GNU GPL v3](palm/pollen/COPYING). The [CE build tools](ce/build-tools/COPYING) and [Mbed TLS](third_party/mbedtls/LICENSE) have their own licence notices.
