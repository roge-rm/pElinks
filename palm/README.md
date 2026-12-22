# pElinks for Palm OS

## Install

Install one PRC with HotSync. Use the 68k build on Palm OS 3.5 or
newer. Use the ARM build on Palm OS 5 or newer for HTTPS on the Palm
and Gemini. Both PRCs use the same bookmarks and settings.

For HTTPS on the ARM build, install `pElinks-ca.pdb` and make a private
seed on your computer:

```sh
python3 -B palm/arm_tls_setup.py seed pElinks-seed.pdb
```

Install the seed with HotSync, then delete the copy from your computer.
Make a new seed for each Palm. Keep the seed database on the Palm when
updating. Set the date, time and time zone before using HTTPS or Gemini.
You can update the CA database separately.

## Connect

Choose a network service in **Prefs > Network**. Tap the globe or choose
**Page > Open address**. Enter an HTTP, HTTPS, Gopher or Gemini address.

To use HTTPS through Pollen, turn on TLS offload on Pollen and choose
**Paired** in **Prefs > Settings**. Enter the device name and key from
Pollen. **Plain IR** is also available when Pollen allows the plaintext
connection. The link from the Palm to Pollen is unencrypted in that
mode, so cookies marked Secure aren't kept or sent. Pollen verifies the site's certificate in both modes. Pairing uses
the fast pre-shared key handshake without forward secrecy. **On Palm**
uses the Palm's own TLS in the ARM build.

An HTTP proxy can be set in **Prefs > Proxy** as a hostname or
`host:port`. The default port is 8080. Clear the field to connect
directly. On the ARM build, HTTPS can use a CONNECT tunnel. For HTTPS
through Pollen, leave the proxy field empty. pElinks prompts for HTTP Basic
sign-in. It keeps one sign-in for reuse until you leave the app.

pElinks saves the certificate of each Gemini site you open, up to 32
sites. It asks before replacing one that changed, or before forgetting
the oldest site when the list is full.

## Browse

Tap underlined text to follow a link and use the page buttons to scroll.
On the TX, use the system input-area control to close the keyboard. The
Dana uses its full 560 × 160 screen.

**Prefs > Settings** has page styles, external stylesheets, images,
browsing history and saved cookies. Reload a page after changing the display options. Page
styles support basic selectors and display, bold text and whitespace
rules. Images load one at a time and display in colour where the screen
mode and free heap allow it. Stop cancels the remaining downloads.

Pages can use up to 48 KiB of source after gzip decompression, depending
on available heap. With
images or tabs open, there may be room for a smaller page. **Tab** lets
you open, switch and close up to four tabs. Only the active tab loads.
If a page needs more memory, pElinks closes the one on screen first and
loads the page again. It asks before closing a page with changes in its form.
Tap a form field to edit it, then tap the submit button. Forms can send
GET, URL-encoded POST and multipart POST. You can edit up to 128
characters in a field, and pElinks asks first when a field holds more.

On a Palm with a mounted VFS card, use **Page > Open card file** or
**Save page to card**. Open HTML and plain text or save the current
page's source under a new name. Downloads can save up to 16 MiB to the
card. Multipart forms can upload up to two files from the card. The whole
submission can use up to 128 KiB when there is enough heap. **Bookmarks** imports or exports XBEL on
the card.

## Build from source

Build from the repository root with `m68k-palmos-gcc`, PilRC, build-prc
and the Palm OS 4 SDK. The ARM build also needs `arm-palmos-gcc` and its
binutils. Both builds use the same Palm UI.

```sh
make -f palm/Makefile PALMSDK=/path/to/palm-os-sdk
make -f palm/Makefile PALMSDK=/path/to/palm-os-sdk OS5=1
```

The first command builds `build/palm/pElinks.prc`. The second builds
`build/palm/os5/pElinks-os5.prc` and `build/palm/os5/pElinks-ca.pdb`.
Set `PALM_CA_PEM` to build a CA database from a different PEM bundle.
Run the tests on your computer with `make -C palm/tests`.

The Palm port includes pMail code under the [GNU GPL v3](pollen/COPYING)
and [Mbed TLS](../third_party/mbedtls/LICENSE). The Palm builds also use
the stb_image decoder included in the ELinks tree.
