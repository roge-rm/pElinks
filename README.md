# peLinks

peLinks is a port of [ELinks](https://github.com/rkd77/elinks) to Windows
CE 2.0 on the HP 360LX. 

![A local HTML page open in peLinks](doc/screenshots/local-page.png)

![An HTTPS page open in peLinks](doc/screenshots/https.png)

![Find highlights text on a page](doc/screenshots/find.png)

![Editing a multiline field on the page](doc/screenshots/form-editing.png)

![A greyscale image on an HTTPS page](doc/screenshots/inline-images.png)

Screenshots from the HP 360LX in [Frond](https://github.com/roge-rm/frond).

## Use it

Download the portable ZIP from [GitHub Releases](https://github.com/roge-rm/peLinks/releases).

- Choose **Open** to open a local HTML file.
- Press Ctrl+L to enter a web address. Press Enter to load it.
- Choose **Connect** to dial a saved Remote Networking profile.
- Use Tab to select links and Enter to follow them. Click or Tab into a
  text field to edit it, then press Tab to save or Escape to cancel.
- Use Up and Down to scroll. Left and Right go Back and Forward.
- Choose **Browse** for history, bookmarks, Find, **Save Page** and **Show Images**.
- Press Escape to stop loading.

HTTPS uses TLS 1.2 and 1.3 on the 360LX. Set the device clock before
browsing over HTTPS. The [CompactFlash and connection guide](ce/INSTALL.md)
covers copying the browser to the card and setting up HTTPS and infrared PPP.

peLinks is a text browser for local HTML and sites that serve HTML
directly. The CE build leaves out JavaScript. Turn on **Show Images**
to display JPEG, PNG and the first frame of GIFs in greyscale. Images
are off when you start peLinks.

## Build

The CE build uses the SH3 tools from eMbedded Visual Tools 3.0 under Wine.
See the [build instructions](ce/README.md) for the compiler and SDK setup.
The build tools and Mbed TLS source are included in this repository.

The [ELinks tree](upstream/) includes the renderer and the changes needed
to build it for CE. The peLinks window, networking and CE build are in
[ce/](ce/). peLinks is distributed under [GPLv2](upstream/COPYING).
The [build tools](ce/build-tools/COPYING) and
[Mbed TLS](third_party/mbedtls/LICENSE) include their own licence notices.
