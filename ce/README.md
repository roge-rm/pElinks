# pElinks for Windows CE 2.0

From the repository root, build the SH3 executable for the HP 360LX.

```sh
make -f ce/Makefile
```

The build uses Microsoft's eMbedded Visual Tools 3.0 SH3 compiler and
H/PC 2000 SDK under Wine. Set `CE_PREFIX` to your Wine prefix if it differs
from `~/.wine-evc3`. In that prefix, the defaults expect the compiler
under `C:\evc3\cd1\WCE\WCE200\BIN` and the SDK headers under
`C:\evc3\cd2\HPC30SDK\INCLUDE`. Pass `CE_BIN` and `CE_INC` to make if
your layout differs. The build makes its own import library from the
HP 360LX ROM ordinals.

Use GNU Make, GNU cpp, Python 3 and Pillow on the build host. The
[C99 converter and preprocessing headers](build-tools/) and
[Mbed TLS 3.6.8 source](../third_party/mbedtls/) are included. Set
`CE_MBEDTLS` to use a different compatible source tree.

Copy `build/ce/pElinks.exe` to the 360LX or its CompactFlash card. Open
or Ctrl+O opens a local HTML file up to 128 KB. Tab and Shift+Tab move
through links and form fields. Click a text field or tab to it to type in
place. Enter saves a single-line field. In a text area, Enter starts a
new line. Tab saves and moves on, and Escape cancels the current edit.
Enter opens the selected link or activates the selected button.
Use Up and Down to scroll, Left to go Back and Right to go Forward.

Tap the hostname or press Ctrl+L to expand the address field. Press Enter
or choose Go to load the address. Escape closes the address field.

pElinks uses the current TCP/IP connection. Connect can also dial a saved
Remote Networking profile. Escape stops dialling or loading.

Browse opens the history, bookmarks, Find and Save Page controls.
Ctrl+D adds a bookmark, Ctrl+B opens bookmarks and Ctrl+H opens history.
Press / or Ctrl+F to search the page and F3 for the next match. Ctrl+S saves
the current web response. Bookmarks and the last successful dial
profile are stored under `\My Documents\pElinks`. Browser history and
cookies last for the current session. A form can submit with GET or
URL-encoded POST. HTTP responses and downloads can be up to 512 KB
after decompression. The title shows the bytes received during a
transfer. If the response exceeds the rendering budget, pElinks
keeps the page already open.

Choose Browse > Show Images to load pictures below their labels. This
is off when pElinks starts. Images load one at a time after the text.
Escape stops the remaining pictures. pElinks displays up to six JPEG,
PNG or GIF images per page. It displays the first frame of a GIF.
The limit is 256 KiB per image. Images in tables, preformatted text and
image maps use labels. If you've edited a form, the setting takes effect
on the next page.

The [installation guide](INSTALL.md) covers CompactFlash and network setup.

## Build the release ZIP

Build the portable ZIP with `ce/package.py`, then run CabWiz through Wine
to make the release ZIP.

```sh
python3 ce/cab.py build --include-portable build/ce/pElinks-portable.zip build/ce/pElinks-360LX.zip
```

Pass `--wine-prefix` and `--cabwiz` if your SDK is in a different folder.
The release ZIP includes the regular CAB, a Python helper for making a
private first-install CAB and the portable files. See the
[CAB instructions](CAB-INSTALL.md).

## HTTPS files

Close pElinks before adding or updating its trust file. On your host, run
the following from the repository root, then copy both files beside
`pElinks.exe` on the 360LX.

```sh
python3 ce/tls_setup.py bundle pElinks.ca
python3 ce/tls_setup.py seed pElinks.seed
```

The bundle command uses the host's trusted CA certificates. To pack a
different PEM bundle, pass `--pem PATH`. Keep the seed private and
generate a new one for each device. pElinks updates it before an HTTPS
connection, so it needs write access to that file. Set the date and time
on the 360LX before using HTTPS.
