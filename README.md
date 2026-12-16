# peLinks

peLinks is a port of [ELinks](https://github.com/rkd77/elinks) to Windows
CE 2.0 on the HP 360LX. It uses the ELinks text renderer in a native
window that fits the 360LX’s 640 × 240 grey screen.

Open an HTML file from CompactFlash or browse over the connection
you already use in Windows CE. I want to use infrared on my 360LX. Serial
PPP and supported network adapters use the same TCP/IP connection
in the browser.

Let me know what works and what doesn’t by opening an issue here.
Include the 360LX connection you used if the problem is online.

Enjoy!<br>
Dan

![A local HTML page open in peLinks](doc/screenshots/local-page.png)

![An HTTPS page open in peLinks](doc/screenshots/https.png)

![Find highlights text on a page](doc/screenshots/find.png)

Screenshots from the HP 360LX in [Frond](https://github.com/roge-rm/frond).

## Use it

- Choose **Open** to open a local HTML file.
- Press Ctrl+L to enter a web address. Press Enter to load it.
- Choose **Connect** to dial a saved Remote Networking profile.
- Use Tab to select links and Enter to follow them.
- Use Up and Down to scroll. Left and Right go Back and Forward.
- Choose **Browse** for history, bookmarks, Find and **Save Page**.
- Press Escape to stop loading.

HTTPS uses TLS 1.2 and 1.3 on the 360LX. Set the device clock and keep the
public CA bundle and your private HTTPS seed beside the executable. The
[CompactFlash and connection guide](ce/INSTALL.md) covers setup, including
direct infrared PPP.

peLinks is a text browser for local HTML and sites that serve HTML
directly. The CE build leaves out JavaScript and inline images.

## Build

The CE build uses the SH3 tools from eMbedded Visual Tools 3.0 under Wine.
See the [build instructions](ce/README.md) for the pMail toolchain and
Mbed TLS source paths.

The original [ELinks README](doc/upstream-readme.md) covers the upstream
project. See [COPYING](COPYING) for licensing.
