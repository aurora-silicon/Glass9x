# Choosing a Wi-Fi network on Windows 9x

This experimental Win32 program lets the user select a network on the J516c. It needs a matching AuroraCsm firmware build that controls the laptop's Broadcom radio. The firmware sends Ethernet frames to the Windows 95 AMD PCnet driver. Windows needs Microsoft TCP/IP bound to that adapter. Installing the picker alone cannot bring up a radio.

Windows 98 and Me use the same picker. The English 98 SE media supplies PCNTN4M.SYS and the Me media supplies PCNTN5M.SYS. Use the matching media with the [shared package](../../tools/win9x/README.md). The [test record](../../docs/j516c-win9x.md) distinguishes the simulated scan, the guest network stack and the physical radio.

## Build and run

From the Glass9x root, run the following with an i686 MinGW cross-compiler installed.

~~~sh
sh drivers/wifi/build.sh
~~~

Copy the resulting `build/G9XWIFI.EXE` to the disposable Windows disk. Launch it after startup and select **Refresh** to scan again. Select a WPA2 Personal network, type the passphrase on the laptop and choose **Join Network**. Open networks require a separate confirmation. WPA3-only and unrecognized security modes are unavailable in this build.

The picker checks for the firmware signature before accessing I/O ports. It sends a scan generation and row index to avoid joining a different network after a refresh. It does not save credentials or change the TCP/IP configuration. Only use trusted firmware and a disposable test network. Windows 95 does not isolate processes from one another.

An association is only the first step. Use WINIPCFG to check the PCnet lease and renew it if necessary, then test a public page. An offline firmware message, an empty list, a missing IP address and a browser error indicate different stages of the connection.

## Notification area

The picker adds a four-bar icon beside the clock. Close, Esc and Minimize hide the window and clear its passphrase field. Click the icon or start the desktop shortcut again to reopen the same window. Right-click for **Wi-Fi Networks** or **Exit picker**. Exit stops polling and removes the icon. Use **Disconnect** to leave the network.

Scan rows show the strength measured during the last scan. The tray uses the firmware's connected-link status, polled every five seconds when idle and every three seconds during a connection change. The firmware may keep its last valid reading if a refresh fails. Only the signal strength and link state go into the tooltip. An X indicates no connection. Empty bars without an X indicate that the signal is unavailable.

The display uses four bars from −55 dBm upward, three from −67, two from −75 and one below that. The bridge accepts negative values down to −127 dBm. The thresholds are a display convention. The actual dBm value remains visible.

On a disposable Glass9x image update both `C:\G9X\G9XWIFI.EXE` and `C:\WINDOWS\DESKTOP\Wi-Fi.exe`. On other installations put a shortcut in the Startup folder to launch the picker at logon.
