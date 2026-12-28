# J516c Wi-Fi on a clean Windows 9x boot

This opt-in path uses a trusted boot Mac with a login Keychain, the data cable, and the J516c Broadcom BCM4388. Only the J516c radio connects. Windows uses its PCnet driver and the Microsoft TCP/IP DHCP client. This feature depends on the matching temporary Aura/Mu build and its G9WB radio backend. A standalone Windows installation or a generic Mu image cannot load the profile.

## Enroll one WPA2 Personal network

Build the helper on the boot Mac. Keep the same signed executable and location between boots. The helper reads the exact SSID and passphrase from two separate private, owner-only files supplied by a secret manager. Each file must contain just the requested bytes without a trailing newline. Do not put either value in a command, build directory or environment variable.

~~~sh
umask 077
clang -Os -Wall -Wextra -Werror -Wno-deprecated-declarations tools/autojoin/profile.c \
  -framework Security -framework CoreFoundation -o "$PRIVATE/keychain"
chmod 700 "$PRIVATE/keychain"
"$PRIVATE/keychain" add "$SSID_INPUT_FILE" "$PASSPHRASE_INPUT_FILE"
"$PRIVATE/keychain" check
~~~

Remove the temporary secret inputs after enrollment. The local generic password item uses service **org.aurora-silicon.glass9x.wifi** and account **J516c / temporary Windows 95**. It holds the network name and a network-specific WPA2 key derived by CommonCrypto. Treat the derived key as a password. Adding a second item with the same identifiers fails. To clear the profile, use the helper's **forget** command or delete that item in Keychain Access. A forget operation takes effect on the next launch. Disconnect in the picker to leave the current network.

## Build and use the matching firmware

Follow the [radio build instructions](../../patches/win95/radio/README.md) with a fresh output directory and the optional auto-join flag. Use the matching volatile J516c CSM inputs before applying the radio overlay. This stages the receiver, DHCP acknowledgment check and profile selection code along with the rebuilt ARM64 library.

~~~sh
python3 -B patches/win95/radio/build.py "$GLASS" "$FIRMWARE" "$OUT/auto" --csm "$CSM" --autojoin
(cd "$OUT/auto" && shasum -a 256 -c evidence.sha256)
~~~

The command defaults to Windows 95. For 98 or Me add `--guest win98` or `--guest winme` to the build and match the boot profile to the selected disk and ISO. The wrapper accepts only `j516c-win95-volatile`, `j516c-win98-volatile` and `j516c-winme-volatile`. The Keychain account name stays the same for compatibility. The [J516c verification record](../../docs/j516c-win9x.md) covers the separate 98 SE and Me association and DHCP tests.

Use the entire overlay and its own radio package for the disposable firmware build. Rebuild with CSM and wireless enabled and internal storage disabled. Keep the original sources and media unchanged.

Add an 80-byte all-zero g9join.buf placeholder to the private transfer directory. Pin all files and the new firmware digest. Disable the Xfer inbox and USB tracing. Use the normal validated Windows launch procedure with the Mac15,9 chip 0x6031, board 0x46 identity check both before and after chainload. The wrapper requires the post-chainload check in identity-after.log beside the profile, the pinned Aura proxyclient on PYTHONPATH and AURADEVICE set by the launcher. Pass the pinned digest from the verified build.

~~~sh
"$PYTHON" -B -u tools/autojoin/boot.py "$PRIVATE/keychain" "$FIRMWARE_SHA256" \
  "$PYTHONPATH/tools/boot_windows.py" --profile "$RUN/profile.json" \
  --device "$AURADEVICE" --guest-serial-device "$GUEST_SERIAL" --out "$RUN/boot" boot
~~~

Use only a trusted direct connection. The cable transfer carries a reusable key in memory. This is a local test arrangement with no remote attestation. The host serves a single fixed-size read after serving the radio package. The marker file stays empty of credentials. The receiver clears the transfer window, validates the profile, and matches raw SSID bytes on a WPA2 scan entry. It joins through the existing generation-checked radio API before launching Windows, then wipes its working buffers. An unavailable profile or unmatched network leaves the manual picker available. It never tries a similarly named or open network. An explicit disconnect persists until another join or a new launch with that profile.

Check the ordering of the fixed boot markers. The link marker must precede the guest startup marker. A DHCPACK addressed to the onboard adapter with a nonzero address must precede desktop verification. Confirm that status requests continue after the picker opens. These checks do not establish public web access.
