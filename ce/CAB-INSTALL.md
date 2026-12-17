# Install peLinks from a CAB

This kit is for the HP 360LX with Windows CE 2.0 on SH3.

## First install

1. Extract the kit on your computer. In that folder, run this with Python 3.

   ```sh
   python3 make-cab.py personalize peLinks-private.cab
   ```

2. Copy `peLinks-private.cab` to your 360LX and open it. If the CAB does
   not open when tapped, use Start > Run and enter
   `wceload "\Storage Card\peLinks-private.cab"` for a CAB on the card.
3. Accept the install folder and open peLinks from Start > Programs.
   Check the date, time and time zone before opening an HTTPS page.

Make a separate CAB for each device. Keep it private and delete it after
installation. peLinks moves the seed into `pelinks.seed` in its install
folder on first launch.

## Update or remove

Close peLinks and install `peLinks.cab` in the same folder to update.
The update preserves the seed and bookmarks. To remove the application,
use Remove Programs in Control Panel.
