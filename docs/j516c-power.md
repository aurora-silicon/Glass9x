# Windows 95 power verification on J516c

The Windows 95 battery meter uses APM. VPOWERD asks the BIOS for power status and SYSTRAY.EXE displays the result. G9XSMC.EXE is an optional second view of temperature, fan RPM and power. The battery meter works when the monitor is closed.

## Requirements

Use private, licensed Windows 95 OSR2 media and a disposable disk. The tested J516c boot disabled internal storage, wireless, guest networking and JIT. The machine was an M3 Max MacBook Pro running ARM64 Mu with an interpreted x86 guest, 128 MiB and one vCPU.

- The BIOS needs the [Mu APM interface](https://github.com/aurora-silicon/mu/pull/117) and a matching Aura build with CSM_SMC=1. Fan boost is a separate, experimental option. No tool here writes fan targets.
- The physical boot used an additional temporary profile, VM86, display, input and IDE fixes. The public components alone do not reproduce the entire boot.
- The test launcher started Explorer, SYSTRAY.EXE with argument 1, G9XAPM.EXE and G9XSMC.EXE. The power icon was visible beside the clock during the last Setup wizard. Automatic startup on a completed installation remains unverified.

## Reproduce the checks

Build from the repository root with NASM and i686 MinGW installed.

~~~sh
make -C drivers/smc verify
make -C tools/g9xapm verify
shasum -a 256 build/G9XSMC.EXE build/G9XAPM.EXE build/G9XAPM.COM
~~~

Copy the programs into C:\G9X on the disposable disk. Run G9XAPM.COM from real DOS and redirect its output to a text file. Under Windows, run G9XAPM.EXE with the extension specified. After six seconds, inspect C:\G9X\APMWIN.TXT. Require three successful Win32 samples, an advancing BIOS sequence and three matching comparisons. A successful API call alone does not establish that the fields match.

## Results on 2026-12-27

| Check | Observation |
| --- | --- |
| Win95 OSR2 build 4.00.1111 | VPOWERD load and initialization completed. The previous real-mode-only test boot failed to load it. |
| Native battery meter | Win32 and SMC matched on three polls, 27%, AC online, charging flag set, no runtime estimate. The level later fell to 26% despite that flag. |
| Monitor | All ten fields were valid. At sequence 60 the SoC hotspot was 79.8 °C, battery 36.9 °C and fans 5357 and 5774 RPM. |
| Host simulation | A 65% AC sample changed to battery, 56%, 129 minutes. Windows returned 7740 seconds. A separate frozen sample produced a stale warning. |
| DOS host boot | APM 1.2 signature, both protected modes advertised, 530Ah returned the injected AC state and 65%. |

The hardware run used Mu base a5c9dcd1a57a61df680bd96b765e914d1770a2ba with the APM changes and additional experimental changes. Combined firmware SHA-256 was 38788710b802eb7726f16dde93d9b6bf38a3833ea3c5bfff4e7f7a93eedc8d50. The Aura test image was 43ebfc0809860461b4ef9b1d8e04e9b902c96845a2c9afe1f53dc26a5f608025. Only the filtered [Win32 report](j516c-apm.txt) is included.

| Program | SHA-256 |
| --- | --- |
| G9XSMC.EXE | 51d0847f210b7688d15b095a61c62b186ddfb87ccab08660be59ab84abd20cf9 |
| G9XAPM.EXE | aabaac4fd8aae949efc0aa934b57a32834f54a7340bf5184a0d081717dc3c1f1 |
| G9XAPM.COM | e2f81b60782c33ce3f0e31fae9e31d45256fc6dd651f83b43e01d85729866732 |

No physical battery discharge estimate, sustained thermal limit, suspend, other Windows edition or other Mac is qualified by this run.
