# pElinks for Palm OS

Build from the repository root with `m68k-palmos-gcc`, PilRC, build-prc
and the Palm OS 4 SDK. The build uses the same tools as pWiki.

```sh
heavy build make -f palm/Makefile PALMSDK=/path/to/palm-os-sdk
```

Install `build/palm/pElinks.prc` with HotSync and open pElinks in the
launcher. Use the same PRC on the Palm IIIxe, m125, TX, AlphaSmart Dana,
Sony CLIÉ SL10 and CLIÉ TG50. The minimum OS version is Palm OS 3.5.
The Dana uses its full 560 × 160 screen.

Set up your connection in Prefs > Network. Tap the globe or choose
Page > Open address and enter an HTTP address. Tap underlined text to
follow a link, and use the page buttons to scroll. The toolbar has Back,
Forward, Reload, Find, Bookmarks and Stop. On the TX, use the system
input-area control to close the keyboard.

This build is for small HTML and plain text pages. It uses HTTP over
Palm NetLib. The response limit depends on free heap and can reach 48 KiB.
A local reader server can fetch Wikipedia over HTTPS and serve one
section at a time as plain HTML. The Palm build renders text, links, headings, lists and
simple GET search forms. It has no direct HTTPS, images or card browser.
