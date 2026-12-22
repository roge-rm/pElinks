# Run pElinks on Windows Mobile without a CAB

Use the ARM build on a touchscreen device running Windows Mobile 2003
through 6.5.

1. Extract the ZIP on your computer. In the folder with `pElinks.exe`,
   make a private seed for the device.

   ```sh
   python3 tls_setup.py seed pElinks.seed
   ```

2. Copy `pElinks.exe`, `pElinks.ca` and `pElinks.seed` to the same writable
   folder on the device or its storage card.
3. Open `pElinks.exe` in File Explorer. Check the device date, time and time
   zone before opening HTTPS pages.

Generate a separate seed for each device. To update, close pElinks and
replace the executable and CA file. Keep your existing `pElinks.seed`.

Connect the device to your network first. Tap the address,
enter an address with the on-screen keyboard and tap **Go**. Drag the
scrollbar to move through a page. Rotate the screen to reflow the page.
Use **Browse > File** to open or save files and **Browse > View** for
images and stylesheets.

In **Browse > Settings > Toolbar**, choose **Top** or **Bottom** and
**One Row** or **Two Rows**. The default is one row at the top.
pElinks saves both choices.
