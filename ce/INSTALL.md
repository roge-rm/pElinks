# pElinks on the HP 360LX and Jornada

These steps are the same on the HP 360LX and the Jornada 720, 728 and 820.
Use the files made for your device.

## Run from CompactFlash

1. Extract the ZIP on your computer. Run this in the folder that contains
   `pElinks.exe`.

   ```sh
   python3 tls_setup.py seed pElinks.seed
   ```

2. Copy `pElinks.exe`, `pElinks.ca` and `pElinks.seed` to the same folder
   on a writable CompactFlash card.
3. Eject the card and insert it into the handheld. Open `pElinks.exe` in
   My Handheld PC. Check the date, time and time zone before opening HTTPS.

Generate a separate seed for each device. Keep it private. To update,
close pElinks and replace `pElinks.exe` and `pElinks.ca` on the card.
Keep your existing `pElinks.seed`.

To update the trust file separately, make a new one on your computer and
copy it over the old `pElinks.ca`.

```sh
python3 tls_setup.py bundle pElinks.ca --pem public-roots.pem
```

`CA-SOURCE.txt` in the ZIP records the source and date of the included roots.
If the seed is lost, generate a new one with the same command. Keep the
card writable so pElinks can refresh it.

## Get online

Connect in Windows CE Remote Networking, then enter an address in pElinks
with Ctrl+L and press Enter. You can also use pElinks' Connect menu to dial
an existing profile. A connected network adapter, serial or modem PPP, and
infrared PPP all provide the same TCP/IP path for the browser.

For direct IR PPP, create a Direct Connection profile on Infrared Port.
Align the 360LX with the peer and connect using that profile. The peer must
answer the CE direct connection greeting `CLIENT` with `CLIENTSERVER` and
accept PPP. An IrCOMM peer that presents an AT-command modem uses a modem
profile instead.

If connecting fails, check alignment and the profile in Remote Networking.
If a numeric address works and a host name fails, check the connection's DNS
settings. Escape stops a request or a dial. On an HTTPS certificate error,
check the clock and public CA file, then try again.

## Check the build on the 360LX

- Launch from CompactFlash. Open a local HTML file, scroll it and follow a
  link. Check that Back returns to the first page.
- Connect to your IR peer in Remote Networking. Open an HTTPS page in
  pElinks and reload it. Quit pElinks and check the IR connection stays up.
- Disconnect in Remote Networking. Reopen pElinks and dial the saved IR
  profile from Connect. Start loading a larger page, press Escape, then
  load a small page. Briefly break IR alignment during a second load, then
  align the devices, reconnect and try again.
- With the clock set correctly, try an HTTPS test page with an untrusted
  certificate. Check that pElinks shows an error. Then set the device date
  well before a working site's certificate is valid and try that site.
  Check for a date or clock error and restore the correct date afterwards.
- Save a small download to the card and open the file from My Handheld
  PC. Quit and relaunch pElinks and check that a saved bookmark remains.

Let me know the ZIP name, which IR peer and profile you used, and how
long the first and second loads took. For any problem, include the page
address, the step that failed and a photo or the exact error message.
