# Windows CE build tools

`c99to89.py` translates preprocessed C into the C dialect accepted by
Microsoft's SH3 compiler. The headers in `libc/` provide declarations
and macros to GNU cpp before the translation.

These files come from pMail commit
`0563571f0fec0b5508369b25fa39c7f752c9c878` and are distributed under
[GPLv3](COPYING).
