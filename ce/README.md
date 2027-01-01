# pElinks for Windows CE and Windows Mobile

## Build for the HP 360LX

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

Copy `build/ce/pElinks.exe` to the 360LX or its CompactFlash card.
Starting pElinks again brings up the copy that is already running.
Tap the folder in the toolbar, or Browse > File on Windows Mobile, for Open
File and Save Page. Open File or Ctrl+O opens a local HTML or text file up
to 512 KB. Tab and Shift+Tab move through links and form fields. Click a text field or tab to it to type in
place. Enter saves a single-line field. In a text area, Enter starts a
new line. Tab saves and moves on, and Escape cancels the current edit.
Enter opens the selected link or activates the selected button.
Use Up and Down to scroll, Left to go Back and Right to go Forward.

Tap the globe or hostname, or press Ctrl+L, to expand the address field.
Press Enter or tap the Go arrow to load the address. Escape closes the
address field. The toolbar has Back, Forward, Reload, Find, Bookmarks
and Stop.

pElinks uses the current TCP/IP connection. Connect can also dial a saved
Remote Networking profile. Escape stops dialling or loading.

Browse opens the history, bookmarks and Find controls.
Ctrl+D adds a bookmark, Ctrl+B opens bookmarks and Ctrl+H opens history.
Press / or Ctrl+F to search the page and F3 for the next match. Save
Page or Ctrl+S saves the current web response. Browse > Bookmarks imports and exports XBEL.
There is room for 24 bookmarks. Imported folders are flattened into
the bookmark list.

Use Ctrl+T to open a tab and Ctrl+W to close it. Choose Browse > Tabs >
Switch to pick an open tab. Up to three tabs keep their own page and Back
and Forward lists. Only the active tab loads pages.

In Browse > Settings, set an HTTP proxy with a host or `host:port`. The
default port is 8080. Leave the field empty to connect directly.
Use a proxy that allows connections without signing in. HTTPS sites use
the proxy's CONNECT tunnel. pElinks prompts for HTTP Basic sign-in when a
site requests it and keeps the credentials for the session.

Browse > Settings can save the 16 most recently visited pages and keep
cookies with an expiry date. Both options start off. Use Clear History
or Clear Cookies to remove the saved data and clear the current lists.
Settings, saved browser data, bookmarks and the last dial profile are
stored under `\My Documents\pElinks`.

Forms support GET, URL-encoded POST and multipart uploads. Choose a file
in the form, then submit it. The whole upload can be up to 128 KiB.
Other forms can be up to 64 KiB once encoded, and a text field holds up to
4096 characters.
HTTP and HTTPS pages served as HTML can be up to 8 MiB before and
after decompression. Above 32 KiB, pElinks removes scripts, styles and
comments. If more than 16 KiB remains, use **View > Next Part** and
**Previous Part**. The parts stay in temporary storage until you leave
the page. **Save Page** saves the part on screen. Forms and links that
span parts may not work.

Other pages and gzip-encoded downloads can be up to 512 KiB after
decompression. Other HTTP downloads are saved to your chosen location as
they arrive, up to 16 MiB. The title shows the bytes received. If the
finished file can't be renamed, pElinks keeps it and shows its temporary
name. If a page exceeds the rendering budget, pElinks keeps the page already open.

Choose Browse > View > Use Page Styles for basic CSS, including
hidden elements. Load External Stylesheets allows up to four additional
requests of up to 48 KiB each. Both are off by default.

Open a `gopher://` or `gemini://` address to browse those services over
the current connection. The HTTP proxy setting applies to web addresses.
Gopher and Gemini responses can be up to 256 KiB.
Gemini uses the private seed and remembers the first valid server
certificate for a host and port. If that certificate changes, pElinks asks
before trusting the new one. Check the change with the capsule operator
first. It remembers up to 32 certificates and asks before dropping the
oldest. Browse > Settings > Clear Gemini Trust removes them all. Gemini
client certificates are unsupported.

If a secure connection closes early on a page that gave no length, pElinks
shows what arrived with "Page may be incomplete." Downloads stop with an
error instead.

Choose Browse > View > Show Images to load pictures below their labels. This
is off when pElinks starts. Images load one at a time after the text.
Escape stops the remaining pictures. pElinks displays up to six JPEG,
PNG or GIF images per page. It displays the first frame of a GIF.
The limit is 256 KiB per image. Images in tables, preformatted text and
image maps use labels. If you've edited a form, the setting takes effect
on the next page.

The [installation guide](INSTALL.md) covers CompactFlash and network setup.

## Tests

The network, storage and form tests run on the build host with gcc.

```sh
make -C ce/tests
```

## Build the release ZIP

Build the portable ZIP with `ce/package.py`, then run CabWiz through Wine
to make the release ZIP.

```sh
python3 ce/cab.py build --include-portable build/ce/pElinks-portable.zip build/ce/pElinks-hpc-sh3.zip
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

## Build for the HP Jornada 720, 728 and 820

One ARM executable runs on Windows CE 2.11 and 3.0. It uses the same tools as
the [Windows Mobile build](#build-for-windows-mobile).

```sh
make -f ce/Makefile CE_TARGET=hpcarm
```

The executable is `build/hpcarm/pElinks.exe`. Package it with `ce/package.py`
and `ce/cab.py` as for the other builds.

## Build for Windows Mobile

The ARM build targets Windows Mobile 2003 through 6.5 on touchscreen
devices. Use the ARM compiler and Pocket PC SDK from Microsoft's
eMbedded Visual Tools 3.0 CDs. Use Wine with GNU Make, GNU cpp, Python 3,
Pillow and 7-Zip on the build host.

Set `CD1` and `CD2` to the paths of the two CD images and extract the
tools into a Wine prefix for this build.

```sh
export CE_PREFIX="$HOME/.wine-evc3-mobile"
mkdir -p "$CE_PREFIX/drive_c/evc3"
7z x -o"$CE_PREFIX/drive_c/evc3" "$CD1" 'WCE/WCE300/BIN/*'
7z x -o"$CE_PREFIX/drive_c/evc3" "$CD2" \
    'POCKTSDK/PROGRAM FILES/INCLUDE/*' \
    'POCKTSDK/PROGRAM FILES/LIB/ARM/*' \
    'POCKTSDK/PROGRAM FILES/SUPPORT/ACTIVESYNCSDK/WINDOWS CE APPLICATION INSTALLATION/CABWIZ/*'
make -f ce/Makefile CE_TARGET=mobile
```

Build the portable ZIP from `build/mobile/pElinks.exe`. Give the path,
source and date of the public CA bundle you want to include.

```sh
python3 ce/package.py build/mobile/pElinks-portable.zip \
    --exe build/mobile/pElinks.exe --ca-pem public-roots.pem \
    --ca-source "$CA_SOURCE" --ca-date "$CA_DATE"
```

Build the install ZIP with the ARM CAB, private first-install helper and
portable files.

```sh
python3 ce/cab.py build --include-portable --wine-prefix "$CE_PREFIX" \
    build/mobile/pElinks-portable.zip build/mobile/pElinks-winmobile-arm.zip
```

Follow the [CAB instructions](CAB-INSTALL.md) to install the app or the
[portable instructions](MOBILE-INSTALL.md) to run it from a folder or card.
