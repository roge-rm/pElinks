# Install pElinks from a CAB

Use the HP 360LX ZIP on Windows CE 2.0 on SH-3. Use the Handheld PC ARM ZIP
on the HP Jornada 720, 728 and 820. Use the Windows Mobile ZIP on ARM
touchscreen devices running Windows Mobile 2003 through 6.5.

## First install

1. Extract the ZIP on your computer. In that folder, run this with Python 3.

   ```sh
   python3 make-cab.py personalize pElinks-private.cab
   ```

2. Copy `pElinks-private.cab` to the handheld and open it. If the CAB does
   not open when tapped on the 360LX, use Start > Run and enter
   `wceload "\Storage Card\pElinks-private.cab"` for a CAB on the card.
3. Accept the install folder and open pElinks from Start > Programs, or
   from Start on Windows Mobile 6.5. Check the date, time and time zone
   before opening an HTTPS page.

Make a separate CAB for each device. Keep it private and delete it after
installation. pElinks moves the seed into `pElinks.seed` in its install
folder on first launch.

## Update or remove

Close pElinks and open the included `pElinks.cab` on the handheld. Confirm
reinstall and select the same folder. Choose Yes To All if asked to
replace files. The update preserves the seed and bookmarks.

To remove pElinks, use Remove Programs in Control Panel on a Handheld PC
or in Start > Settings > System on Windows Mobile.

If your ZIP includes a `portable` folder, its `INSTALL.md` explains how
to run pElinks directly from a writable folder or card.
