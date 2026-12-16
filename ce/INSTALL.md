# peLinks on the HP 360LX

## Run from CompactFlash

1. Extract the ZIP on your computer. Open a terminal in the extracted folder
   and create a private HTTPS seed for this installation.

   ```sh
   python3 tls_setup.py seed pelinks.seed
   ```

2. Copy `peLinks.exe`, `pelinks.ca` and `pelinks.seed` together to a folder on a
   writable CompactFlash card. Keep the seed private. Generate a separate one
   for every installation.
3. Insert the card and double-click `peLinks.exe` in My Handheld PC. For local
   HTML, use Open or Ctrl+O. Tab moves between links and Enter follows
   the selected link. Up and Down scroll. Left goes Back and Right goes
   Forward.
4. Check the 360LX's date, time and time zone before opening HTTPS sites.

Close peLinks before updating. Replace the executable and the public CA file
in the same folder and keep your existing seed. To update only the trust file,
make a new one on your computer and copy it over the old `pelinks.ca`.

```sh
python3 tls_setup.py bundle pelinks.ca --pem public-roots.pem
```

`CA-SOURCE.txt` records the source and date of the roots included in the ZIP.
If the seed is lost, create a fresh one on your computer and copy it to the
card. peLinks needs to be able to write to the seed file.

## Get online

Connect in Windows CE Remote Networking, then enter an address in peLinks
with Ctrl+L and press Enter. You can also use peLinks' Connect menu to dial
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
  peLinks and reload it. Quit peLinks and check the IR connection stays up.
- Disconnect in Remote Networking. Reopen peLinks and dial the saved IR
  profile from Connect. Start loading a larger page, press Escape, then
  load a small page. Briefly break IR alignment during a second load, then
  align the devices, reconnect and try again.
- With the clock set correctly, try an HTTPS test page with an untrusted
  certificate. Check that peLinks shows an error. Then set the device date
  well before a working site's certificate is valid and try that site.
  Check for a date or clock error and restore the correct date afterwards.
- Save a small download to the card and open the file from My Handheld
  PC. Quit and relaunch peLinks and check that a saved bookmark remains.

Let me know the ZIP name, which IR peer and profile you used, and how
long the first and second loads took. For any problem, include the page
address, the step that failed and a photo or the exact error message.
