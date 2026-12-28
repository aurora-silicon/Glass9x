# Glass9x Software, Conformance, and External References

This document catalogs the external software sources, conformance kits, benchmark collections, modern Win9x references, technical specifications, and upstream repositories referenced during Glass9x development and verification on **Windows 95 OSR2 (`4.00.1111`)**, **Windows 98 First Edition (`4.10.1998`)**, **Windows 98 Second Edition (`4.10.2222`)**, and **Windows Me (`4.90.3000`)**.

> [!IMPORTANT]
> **Media, licensing, and privacy policy:** No operating system installation media, DDK/SDK extracts, third-party game or benchmark binaries, product keys, activation instructions, private logs, or local machine paths are included in this repository. Keep licensed operating system media and third-party downloads offline and outside Git. Cryptographic digests below verify file identity only; they do not establish licensing, safety, or compatibility.

## Status legend and summary

Every referenced source is classified by what actually ran in Glass9x testing:

| Status | Meaning |
| :--- | :--- |
| **Hardware-tested (J516c)** | Booted or exercised on physical Apple M3 Max (`J516c` / `Mac15,9`) hardware in a disposable single-vCPU RAM-disk session. |
| **Host-tested** | Executed on the offline macOS AuroraCsm host runner (and, for graphics workloads, the Apple OpenCL comparison backend) only; **not** run on physical J516c hardware. |
| **Static-import audited** | PE32 imports inspected offline against Glass9x DLLs (`tools/win9x/lab/game_imports.py` or `tools/win9x/check_media.py`); **not** executed. |
| **Extracted / inspected offline** | Downloaded, hash-verified, and listed or unpacked offline for API/binary inspection only; **not** built or executed. |
| **Collected only (untested)** | Downloaded and hash-verified as an offline candidate; never installed or run. |
| **Metadata-only / External reference** | Queried for Archive.org metadata or cited as an external reference; not downloaded or tested on Glass9x. |

### Archive.org inventory summary

The inventory covers **105 distinct Archive.org items**. The lab recorded 99 sources for collected software and media, five catalog records inspected during kit selection, and one match to a pre-existing Windows 95C image. The links were checked on 2026-12-28. Test status applies to the software or completed image, even when several mirrors are listed.

| Category | Archive.org items | Breakdown by highest Glass9x usage |
| :--- | ---: | :--- |
| Operating system installation media | 22 | 1 Windows 95C metadata match, 4 mirrors hardware- & host-tested (98 SE Retail, Me Retail); 11 mirrors host-tested (98 SE OEM, Me OEM); 6 mirrors collected only / not booted (98 FE Retail) |
| Conformance kits, DirectX SDK/DDK & Mesa 3.0 (downloaded) | 5 | 2 host-tested / partially audited (DirectX 7 SDK, HCT 9.1); 1 static-import audited only (HCT 9.6); 2 extracted / listed offline only (DirectX 7.0 DDK, Mesa 3.0) |
| Conformance / SDK metadata-only (not downloaded) | 5 | 5 metadata-inspected only during kit selection |
| Win9x games, timedemos & benchmark library | 73 | 3 host-tested (`GLQuake`, `Quake shareware`, `Tirtanium 1.60`); 2 static-import audited only (`Cinebench 2000`, `Windows 98 SE Benchmark Archive` / `CM09OGL`); 2 extracted offline only (`Quake II test demo`, `DOS/V Power Report 2002-03` / `oglbench`); 66 collected only (untested) |
| **Total unique Archive.org items** | **105** | **99 collection sources, 5 metadata-only candidates and 1 local image match** |

---

## Modern software reference for Windows 95 / 98 SE / Me

[vibe98](https://git.nhaiden.io/niklas/vibe98) is a reference for bringing modern tools to older Windows systems. Its [upstream README](https://git.nhaiden.io/niklas/vibe98/src/branch/main/README.md) describes the vjs98rt JavaScript runtime, Unicode terminal, HTTPS support and command-line toolchain. Upstream names Windows 98 SE, NT 4.0 and XP. We have not tested it on Glass9x. Support for 95 OSR2 and Me is unverified.

## Archive.org Operating system installation media

The Windows 98 and Me acquisition records list mirrors for each disc. Size and checksums refer to the assembled image. See [installation results](j516c-win9x.md) and [desktop tests](j516c-desktop.md).

### Windows 95 OSR2 / 95C (`4.00.1111`)

The pre-existing local disc used in [Windows 95 testing](j516c-win95.md) matches [Windows 95C.iso](https://archive.org/details/windows-95-c) in the [Archive.org metadata](https://archive.org/metadata/windows-95-c) by size (631,212,032 bytes) and SHA-1 (`35389728d827a85c60ecf7c171c015a3f6d07430`). The local SHA-256 is `c13b6bad0dcbd4f13c3d840d2b7efe939c6d4e40b1c63f086a5f92edfb1e9b77`. The original download source is unknown. See also the [768 MiB profile](j516c-win95-768.md), [power checks](j516c-power.md) and [graphics results](j516c-desktop.md).

### Windows 98 Second Edition (`4.10.2222`) — English Retail

- **Status:** **Hardware-tested (J516c) & Host-tested** (installed desktop, protected-mode IDE in PIO mode, 8 MiB and 32 MiB restart persistence, onboard Wi-Fi/DHCP, live APM/SMC, 239-draw G15C AGX graphics suite, optional 3456 × 2234 native panel).
- **Verified image:** `653,047,808` bytes · SHA-1 `3a2a7903188580be6231534e1a7c4f6113740a52` · SHA-256 `cfd158cdfdaf07e3a4d0ad735d6c6fd49a8152b9b642c798182826f697173981`.

| Archive.org item | Archived title | File |
| :--- | :--- | :--- |
| [windows-98-se-retail-english](https://archive.org/details/windows-98-se-retail-english) | Windows 98 SE Retail English | `4.10.2222a_x86fre_client_en-us-Win98 SE.iso` |
| [media-disc01_20200801](https://archive.org/details/media-disc01_20200801) | Windows 98 SE English | `4.10.2222a_x86fre_client_en-us-Win98 SE.iso` |

### Windows 98 Second Edition (`4.10.2222`) — English OEM

- **Status:** **Host-tested** (Setup, Setup cabinet import verification across 9–16 guest binaries, DOS/Win32 probes, and earlier OEM bring-up runs; not used for the final physical J516c desktop verification, which used English Retail above).
- **Verified image:** `655,591,424` bytes · SHA-1 `fa040cd3f7fd472e9612b1721bc72d7b82538450` · SHA-256 `2adfb46df8a9c7bbd2f67bff07461cc2f9d9ec8e01f0e112cb044c9e3e62f607`.

| Archive.org item | Archived title | File |
| :--- | :--- | :--- |
| [microsoft-windows-98-second-edition-oem-x05-29232](https://archive.org/details/microsoft-windows-98-second-edition-oem-x05-29232) | Microsoft Windows 98 Second Edition OEM [X05-29232] | `Microsoft Windows 98 Second Edition OEM [X05-29232].iso` |
| [windows-98-second-edition_202407](https://archive.org/details/windows-98-second-edition_202407) | Windows 98 Second Edition OEM Version | `Windows 98 Second Edition.iso` |
| [windows-98-second-edition_20240720](https://archive.org/details/windows-98-second-edition_20240720) | Windows 98 Second Edition (English) | `Windows 98 Second Edition.iso` |
| [win_98_second_edition_english_202605](https://archive.org/details/win_98_second_edition_english_202605) | Windows 98 Second Edition English ISO [OEM] | `Windows 98 Second Edition.iso` |
| [en_win98se_oem.iso](https://archive.org/details/en_win98se_oem.iso) | Windows 98 Second Edition (OEM) (English) | `en_win98se_oem.iso` |

### Windows Me (`4.90.3000`) — English Retail Full

- **Status:** **Hardware-tested (J516c) & Host-tested** (installed desktop, protected-mode IDE in PIO mode, 8 MiB and 32 MiB restart persistence, onboard Wi-Fi/DHCP, live APM/SMC, 239-draw G15C AGX graphics suite, optional 3456 × 2234 native panel).
- **Verified image:** `428,832,768` bytes · SHA-1 `6b95da74ef1695ff78e495afb7aeea991a85260c` · SHA-256 `147316e775bb7f9394f8847fced5a082920278a9244d8fa124010eff20a7783a`.

| Archive.org item | Archived title | File |
| :--- | :--- | :--- |
| [windows-me-101-retail-full_202606](https://archive.org/details/windows-me-101-retail-full_202606) | Windows Me (101 Retail Full) | `Windows Me (101 - Retail Full).iso` |
| [windows-me-101-retail-full_202405](https://archive.org/details/windows-me-101-retail-full_202405) | Windows Me (101 Retail Full) | `Windows Me (101 - Retail Full).iso` |

### Windows Me (`4.90.3000`) — English OEM Full

- **Status:** **Host-tested** (Setup, EBDA layout fix validation, Setup cabinet import verification, DOS/Win32 probes, and earlier OEM bring-up runs; not used for the final physical J516c desktop verification, which used English Retail Full above).
- **Verified image:** `522,991,616` bytes · SHA-1 `25a7c617b3fc0e009e2ce5e7b5d4bba82537d8be` · SHA-256 `aa7b36e0249e3fe4f100a976a98d2e06f94635cbd6b247610001a4f37ccb67c4`.

| Archive.org item | Archived title | File |
| :--- | :--- | :--- |
| [windows-me-115-oem-full_202602](https://archive.org/details/windows-me-115-oem-full_202602) | Windows ME RTM | `Windows Me (115 - OEM Full).iso` |
| [windows-me-115-oem-full_202303](https://archive.org/details/windows-me-115-oem-full_202303) | Windows ME OEM ISO | `Windows Me (115 - OEM Full).iso` |
| [microsoft-windows-me-4.90.3000-oem-full.-7z_202609](https://archive.org/details/microsoft-windows-me-4.90.3000-oem-full.-7z_202609) | Microsoft Windows ME (OEM Full) | `Windows Me (115 - OEM Full).iso` |
| [windows-me-115-oem-full_202510](https://archive.org/details/windows-me-115-oem-full_202510) | Windows ME | `Windows Me (115 - OEM Full).iso` |
| [windows-me-115-oem-full_202505](https://archive.org/details/windows-me-115-oem-full_202505) | Windows Me (115 OEM Full) | `Windows Me (115 - OEM Full).iso` |
| [win_me_english_202605](https://archive.org/details/win_me_english_202605) | Windows Me English ISO [OEM] | `Windows Me.iso` |

### Windows 98 First Edition (`4.10.1998`) — English Retail Full

- **Status:** **Collected only (untested)** — downloaded and hash-verified, but **not booted** on host emulation or physical J516c hardware ([j516c-win9x.md](j516c-win9x.md)).
- **Verified image:** `651,444,224` bytes · SHA-1 `13028dca2d703066728f8a574cfdf2ca79210c58` · SHA-256 `d8cc13d94cc749bb2ea55df9e612c4fa989cc132b9873293f498760c8ddbc69b`.

| Archive.org item | Archived title | File |
| :--- | :--- | :--- |
| [windows-98-fe-101-retail-full](https://archive.org/details/windows-98-fe-101-retail-full) | Windows 98 FE Retail Full (4.10.1998) | `Windows 98 FE (101 - Retail Full).iso` |
| [windows-98-fe_202611](https://archive.org/details/windows-98-fe_202611) | Windows 98 First Edition | `Windows 98 FE.iso` |
| [win_98_fe](https://archive.org/details/win_98_fe) | Windows 98 FE [MultiLang - Collection] | `en_windows_98_a_101_rtm.iso` |
| [windows-98-first-edition](https://archive.org/details/windows-98-first-edition) | Windows 98 First Edition | `Windows 98 FE (101 - Retail Full).iso` |
| [windows-98-fe_202511](https://archive.org/details/windows-98-fe_202511) | Microsoft Windows 98 (First Edition) | `Windows 98 FE.iso` |
| [w98feRDINO](https://archive.org/details/w98feRDINO) | Microsoft Windows 98 First Edition Retail CD Image | `W98FE101R.ISO` |

## Archive.org Conformance kits, DirectX SDK/DDK, and Mesa 3.0

These items were collected during the December 28, 2026 graphics compatibility follow-up ([j516c-desktop.md](j516c-desktop.md), [game-paths.md](../tools/win9x/lab/game-paths.md)).

### Downloaded and hash-verified kits (5 items)

| Kit | Archive.org item | File (size · SHA-1) | Status | What was checked & coverage limits |
| :--- | :--- | :--- | :--- | :--- |
| **Microsoft HCT 9.1 (Jan 2000)** | [msdn-disc3-january-2000-x05-37153](https://archive.org/details/msdn-disc3-january-2000-x05-37153) | `CD_ROM.iso` (`634,865,664` B · `90064a9a7bb701682d593c45011e0bdfb4e2c5a6`) | **Static-import audited + partial host GUI launch** | `hct/Device/Video/i386/conform.exe` audited: **47 missing** `opengl32.dll` imports (cannot launch). `hct/vidauto/ddraw/X86/ddtest.exe` audited (**0 missing** `ddraw.dll` imports) and opened its GUI on a Windows 98 SE host guest only. **No complete HCT test run is claimed.** |
| **Microsoft HCT 9.6 for Windows Me (Aug 2000)** | [msdn-disc3-august-2000-x05-97897](https://archive.org/details/msdn-disc3-august-2000-x05-97897) | `HCT_96.iso` (`405,256,192` B · `d6ed3f1a73eee96c0dba4216f289602d50db26a0`) | **Static-import audited only** | `HCT/HCT/Device/Video/i386/conform.exe` (**46 missing** `opengl32.dll` imports) and `covgl.exe` (**153 missing** `opengl32.dll` imports) audited offline. Neither executable could launch; **not executed**. |
| **Microsoft DirectX 7 SDK** | [MicrosoftDirectX7SDK](https://archive.org/details/MicrosoftDirectX7SDK) | `DXF.zip` (`125,512,178` B · `cab56400e170608ab1e9fd625bb5ca5003231e3a`) | **Host-tested (4 D3DIM samples)** | Static-import audited (`0` missing `ddraw.dll` imports) and executed **4** samples from `DXF/samples/multimedia/d3dim/bin/` (`filter.exe`, `lights.exe`, `lightmap.exe`, `mfcfog.exe`) as smoke tests on disposable Windows 98 SE host guests (Apple OpenCL comparison backend). **Not run on physical J516c hardware**; no reference-GPU golden image capture; remaining extracted SDK samples were not executed. |
| **Microsoft DirectX 7.0 DDK** | [dx7ddk](https://archive.org/details/dx7ddk) | `dx7ddk.exe` (`5,250,504` B · `b64c8f73ff3313f0b551333d4696f86a7246c47f`) | **Extracted / inspected offline only** | `Data.Cab` unpacked and catalogued (DirectDraw/Direct3D 7 DDK docs, headers, reference rasterizer and sample driver sources) for offline API inspection only. **Not compiled, linked, or executed.** |
| **Mesa 3.0 (Brian Paul, 1998)** | [mesa_3.0_brian_paul](https://archive.org/details/mesa_3.0_brian_paul) | `mesa.zip` (`99,358,231` B · `2870853d78651f3b42329d352403b554f7f40806`) | **Collected / archive-listed offline only** | Verified download and listed archive contents (`MesaLib-3.0`, `MesaDemos-3.0`, docs) during the conformance survey. **Not compiled or executed.** Distinct from [`aurora-silicon/mesa`](https://github.com/aurora-silicon/mesa/tree/unified-windows), which provides `mesa_clc` for offline G15C shader compilation. |

### Metadata-inspected only (not downloaded, 5 items)

During kit selection, Archive.org metadata JSON was queried for five additional SDK/HCT items that were **not downloaded or tested**:

| Archive.org item | Archived title | Note |
| :--- | :--- | :--- |
| [ms-dx70-sdk](https://archive.org/details/ms-dx70-sdk) | Microsoft DirectX 7.0 SDK | Metadata checked (`Dx7.iso`); `MicrosoftDirectX7SDK` (`DXF.zip`) was fetched instead. |
| [dx7sdk-7001](https://archive.org/details/dx7sdk-7001) | Microsoft DirectX 7.0 SDK | Metadata checked (`dx7sdk-7001.exe`); not fetched. |
| [msdn-disc4-august-1999-x04-95176](https://archive.org/details/msdn-disc4-august-1999-x04-95176) | MSDN Disc 4 — Windows 98 & NT 4.0 HCT 9.1 (Aug 1999) | Metadata checked; `CD_ROM.iso` reports the same SHA-1 (`90064a9a...`) as the fetched Jan 2000 HCT 9.1 disc. |
| [msdn-disc4-january-2000-x05-37154](https://archive.org/details/msdn-disc4-january-2000-x05-37154) | MSDN Disc 4 — Windows 2000 HCT 9.0 (Jan 2000) | Metadata checked; Windows 2000 target (not Win9x), not fetched. |
| [msdn-disc7-august-1999-x04-95178](https://archive.org/details/msdn-disc7-august-1999-x04-95178) | MSDN Disc 7 — Windows 2000 HCT 9.0 (Aug 1999) | Metadata checked; Windows 2000 target (not Win9x), not fetched. |

### Conformance coverage limits

- **No formal conformance claim:** Glass9x's `OPENGL32.DLL` matched **182 of 336** core OpenGL 1.1 declarations and stdcall argument sizes in static ABI audit (`game_imports.py`). Static import matching does not verify runtime semantics or dynamic lookups (`wglGetProcAddress`).
- **Missing API surface:** Glass9x graphics DLLs are partial lab converters without a registered OpenGL ICD or DirectDraw HAL. Unimplemented features include trilinear filtering, stencil buffers, Direct3D mipmaps, multi-stage texturing, Direct3D table fog, specular lighting, and full GDI acceleration.
- **Host vs. hardware boundary:** All HCT, DirectX 7 SDK sample, GLQuake, and Tirtanium runs used the offline macOS AuroraCsm host with the Apple OpenCL comparison backend. Physical J516c hardware verification covered the ten Glass9x G9R1 lab clients ([j516c-desktop.md](j516c-desktop.md)), not third-party games, benchmarks, or HCT binaries.

---

## Archive.org Applications, games, and Win9x benchmark library

On **28 December 2026**, a reference Win9x benchmark library of **129 catalog entries across 73 Archive.org items** (**250** verified payload files, `5.35 GiB`) was collected and hash-verified from `archive.org` (96 complete file downloads verified against Archive.org byte lengths, SHA-1, and MD5; 45 magazine cover-disc members verified by ISO directory length and second byte-range read without downloading full magazine discs; 109 unpacked utility files verified by internal archive CRCs; 58 ZIP archives CRC-checked; and 11 downloaded ISO images directory-checked). An optional `286.6 MiB` offline starter CD (`BENCH9X.ISO`, 38 entries with 8.3 filenames and no AutoRun, SHA-256 `3acbe68ee1c86deed9bf0a55cebc0f07122cb8fc803b0179897ce0bab200482d`) duplicates a subset of these collected files and was **not booted or tested**.

### Items used beyond collection (7 of 73 items)

Only **7** of the 73 benchmark-library Archive.org items were extracted, static-import audited, or executed in Glass9x graphics work; the other **66** items remain **collected only (untested)**.

| Program(s) | Archive.org item | Highest Glass9x usage | Exact scope & limits |
| :--- | :--- | :--- | :--- |
| **GLQuake 0.97** (`glquake.exe`) | [glquake](https://archive.org/details/glquake) | **Host-tested** (Win95 OSR2) | Static-import audited (`0` missing of 50 `opengl32.dll` imports). Executed `demo1` in 320 × 240 and 640 × 480 windows on disposable Win95 OSR2 host guests (macOS OpenCL backend; audio/network off; 249,309 matching submissions logged in the initial pass; later passes verified status bar, 512 × 256 console atlas, and `-gamma 0.35`). **No verified timedemo score; not run on physical J516c.** |
| **Quake shareware 1.06** (`quake setup.exe` → `id1/pak0.pak`) | [quake-shareware](https://archive.org/details/quake-shareware) | **Host-tested** (Win95 OSR2) | Provided `app/id1/pak0.pak` (`18,689,235` B) paired with `glquake.exe` for the Win95 OSR2 host `demo1` runs above. **Not run on physical J516c.** |
| **Tirtanium 1.60** (`Benchmark Tirtanium 160.zip`, containing v1.60 & v1.40 variants) | [wx-view](https://archive.org/details/wx-view) | **Host-tested** (Win98 SE, D3D7 HAL) | Six executables (`1.40` and `1.60` D3D/GL, 3DNow!, and GL builds) were static-import audited; in the final build the three `1.60` variants had `0` missing imports. `Tirtanium_D3D_GL_1_60.exe` ran D3D7 HAL Single Bench (320 × 240 × 32, music/desktop rendering off) on disposable Win98 SE host guests (20,768 matching submissions in the initial pass; later pass verified 212 display callbacks after the `G9_SHOW` front-buffer fix across 16,281,600 pixel checks). **Hardware fog warning remains; scene accuracy, OpenGL mode, and physical J516c execution are unverified; instrumented host FPS (`0.4 fps`) is not a performance benchmark.** |
| **Cinebench 2000 for PC** (`Cinebench 2000.exe`) | [cinebench-2000](https://archive.org/details/cinebench-2000) | **Static-import audited only** | Audited against `opengl32.dll` (`0` missing of 34 named imports in the extended build; earlier build lacked `glLineStipple`, `glPolygonStipple`, `glRasterPos2i`). **Never executed.** |
| **Windows 98 SE Benchmark Archive** (`CM09OGL.exe` from CrystalMark 2004 R3 + 6 unpacked utilities) | [windows-98-se-benchmark-archive](https://archive.org/details/windows-98-se-benchmark-archive) | **Static-import audited only** (`CM09OGL.exe`) | `CM09OGL.exe` audited against `opengl32.dll` (`0` missing of 43 named imports in the extended build). **Never executed.** The other 6 unpacked utilities (3D WinBench 2000 standalone installer, CrystalCPUID 4.15, DiskSpeed32, Everest Home Edition, Roadkil's Disk Speed, WinBench 99 standalone installer) were **extracted only (untested)**. |
| **Quake II test demo** (`q2_test.zip` → `ref_gl.dll`) | [QuakeII_1020](https://archive.org/details/QuakeII_1020) | **Extracted offline only** | `ref_gl.dll` extracted into the graphics staging area for inspection. **Never executed.** |
| **DOS/V Power Report, March 2002 (Japan)** (`OGLB162I.LZH` → `oglbench.exe` v1.62 + 15 cover-disc utilities) | [dosvpr-0203](https://archive.org/details/dosvpr-0203) | **Extracted offline only** | `oglbench.exe` (OpenGL Bench 1.62) and `README_E.TXT` extracted into the lab apps directory for inspection; 15 other cover-disc utilities extracted via byte-range read. **Never executed.** |

### Complete Win9x benchmark library (all 73 Archive.org items)

Two items span multiple categories (`3DMark` provides both Graphics and System tools; `windows-98-se-benchmark-archive` is listed under Collections together with its 7 unpacked utilities) and are counted once in the 73-item total.

#### System (18 distinct items + `PCMark 2002` from `3DMark`)

| Program | Archive.org item | Status | Notes |
| :--- | :--- | :--- | :--- |
| Bench32 beta 3 | [BENCH32_ZIP](https://archive.org/details/BENCH32_ZIP) | Collected only (untested) | Windows 95 system benchmark |
| BioBench beta 2 | [biobench-beta-2-windows-95-nt](https://archive.org/details/biobench-beta-2-windows-95-nt) | Collected only (untested) | Windows 95 and NT benchmark disc |
| Dacris Benchmarks 1.1 | [bmark11_zip](https://archive.org/details/bmark11_zip) | Collected only (untested) | System benchmark |
| HARDiNFO 2003 trial | [tucows_210287_HARDiNFO_2003](https://archive.org/details/tucows_210287_HARDiNFO_2003) | Collected only (untested) | Later system benchmark; check OS requirements |
| PassMark PerformanceTest 2.0a | [pt_v2_0a_zip](https://archive.org/details/pt_v2_0a_zip) | Collected only (untested) | Period shareware |
| PassMark PerformanceTest (Tucows) | [tucows_195810_PerformanceTest](https://archive.org/details/tucows_195810_PerformanceTest) | Collected only (untested) | Separate archived edition |
| PCMark 2002 | [3DMark](https://archive.org/details/3DMark) | Collected only (untested) | Multi-entry item (also under Graphics); check 98 SE/Me requirements |
| SiSoft Sandra 99 v5.30 | [san530_zip](https://archive.org/details/san530_zip) | Collected only (untested) | Windows 9x synthetic CPU and memory suite |
| SiSoft Sandra 2001 v7.10 | [san710_zip](https://archive.org/details/san710_zip) | Collected only (untested) | Windows 9x-era system suite |
| WinBench 96, Winstone 96 & Winstone 32 | [pcmagazine-1996-benchmarks](https://archive.org/details/pcmagazine-1996-benchmarks) | Collected only (untested) | Windows 95-era CD image |
| WinBench 98 | [WinBench98](https://archive.org/details/WinBench98) | Collected only (untested) | Windows 9x-era CD image |
| WinBench 99 | [ziff-davis-winbench-99](https://archive.org/details/ziff-davis-winbench-99) | Collected only (untested) | Windows 98-era CD image (with 3D & Audio WinBench 99) |
| Winstone 2000 | [zdlabs-winstone-99-1999](https://archive.org/details/zdlabs-winstone-99-1999) | Collected only (untested) | Windows 98-era CD image |
| Winstone 98 & 3D WinBench 98 (Disc 1) | [ziffdavispcbenchmarks98](https://archive.org/details/ziffdavispcbenchmarks98) | Collected only (untested) | Windows 95-era CD image |
| Winstone & WinBench 97 v1.1 | [Ziff-s_PC_Benchmarks_Winstone_97_WinBench_97_v1.1._1997](https://archive.org/details/Ziff-s_PC_Benchmarks_Winstone_97_WinBench_97_v1.1._1997) | Collected only (untested) | Windows 95-era CD image |
| WinTune 95 1.0 | [WT95V10_ZIP](https://archive.org/details/WT95V10_ZIP) | Collected only (untested) | Windows 95-era system benchmark |
| WinTune 97 | [WinTune-97](https://archive.org/details/WinTune-97) | Collected only (untested) | Multi-file setup folder (11 files) |
| WinTune 98 4.1 | [wintune98_4.1](https://archive.org/details/wintune98_4.1) | Collected only (untested) | Windows 98-era system benchmark |
| Ziff-Davis 1995 suite | [ziff-davis-pc-benchmarks-cd-rom-1995-edition](https://archive.org/details/ziff-davis-pc-benchmarks-cd-rom-1995-edition) | Collected only (untested) | Windows 3.x / 95 boundary CD image |

#### Graphics (11 items)

| Program(s) | Archive.org item | Status | Notes |
| :--- | :--- | :--- | :--- |
| 3D WinBench 2000 | [3-d-win-bench-2000](https://archive.org/details/3-d-win-bench-2000) | Collected only (untested) | Also contains WinBench 99 v1.1 |
| 3D WinBench 97 | [ZD_3DWinBench-97](https://archive.org/details/ZD_3DWinBench-97) | Collected only (untested) | Windows 95 era |
| 3DMark 99 MAX, 3DMark 2000, 3DMark 2001 SE, Final Reality, Video2000, XL-R8R (+ PCMark 2002) | [3DMark](https://archive.org/details/3DMark) | Collected only (untested) | Multi-entry archive (Direct3D 5/6/7/8 workloads) |
| 3DMark 2000 v1.1 & 3DMark 2001 SE patch | [old_benchmarks](https://archive.org/details/old_benchmarks) | Collected only (untested) | Direct3D 7 edition & 2001 SE patch |
| 3DMark 2001 original demo | [3-dmark-2001_202511](https://archive.org/details/3-dmark-2001_202511) | Collected only (untested) | Direct3D 8 era, separate from SE |
| 3DMark03 3.5.0 | [3dmark-03v-350](https://archive.org/details/3dmark-03v-350) | Collected only (untested) | DirectX 9 and shader hardware requirements |
| AquaMark 3 | [aqua-mark-3](https://archive.org/details/aqua-mark-3) | Collected only (untested) | Late-generation shader benchmark |
| Cinebench 2000 for PC | [cinebench-2000](https://archive.org/details/cinebench-2000) | **Static-import audited only** | `Cinebench 2000.exe`: 0/34 missing GL imports; not executed |
| GameStar Direct3D Benchmark v1.00 | [gad3dbe101](https://archive.org/details/gad3dbe101) | Collected only (untested) | Direct3D benchmark RAR |
| PC Player Direct3D Benchmark v1.10 | [pcplbe101](https://archive.org/details/pcplbe101) | Collected only (untested) | Direct3D benchmark RAR |
| Tirtanium 1.60 (with v1.40 variants) | [wx-view](https://archive.org/details/wx-view) | **Host-tested (D3D7 HAL)** | Executed on Win98 SE host only; OpenGL mode & J516c hardware untested |

#### CPU and memory (3 items)

| Program | Archive.org item | Status | Notes |
| :--- | :--- | :--- | :--- |
| BYTE BYTEmark release 2 | [BYTEMARK_ZIP](https://archive.org/details/BYTEMARK_ZIP) | Collected only (untested) | CPU benchmark archive |
| Nbench | [NBENCH_ZIP](https://archive.org/details/NBENCH_ZIP) | Collected only (untested) | Windows NT / 95 CPU benchmark |
| Super PI 1.5 | [super-pi-archive](https://archive.org/details/super-pi-archive) | Collected only (untested) | Single-threaded CPU benchmark |

#### Storage (1 item)

| Program | Archive.org item | Status | Notes |
| :--- | :--- | :--- | :--- |
| GpBench/CD 1.02 | [gpbnc102_zip](https://archive.org/details/gpbnc102_zip) | Collected only (untested) | Optical drive benchmark |

#### Games, demos, and timedemo candidates (17 items)

| Program | Archive.org item | Status | Notes |
| :--- | :--- | :--- | :--- |
| Battlezone demo v1.0 with benchmark | [battle-zone-demo-v-1.0-with-benchmark](https://archive.org/details/battle-zone-demo-v-1.0-with-benchmark) | Collected only (untested) | Benchmark-enabled demo |
| Comanche 4 demo | [c4demox_exe](https://archive.org/details/c4demox_exe) | Collected only (untested) | Late Direct3D workload |
| Descent 3 demo | [D3DEMO_ISO](https://archive.org/details/D3DEMO_ISO) | Collected only (untested) | Period 3D workload |
| DOOM shareware | [doom1-sw1](https://archive.org/details/doom1-sw1) | Collected only (untested) | DOS timedemo candidate |
| Expendable demo | [expendabledemo](https://archive.org/details/expendabledemo) | Collected only (untested) | Direct3D benchmark candidate |
| Forsaken demo | [FORSAKEN_201610](https://archive.org/details/FORSAKEN_201610) | Collected only (untested) | Direct3D timedemo candidate |
| GLQuake 0.97 | [glquake](https://archive.org/details/glquake) | **Host-tested (Win95 OSR2)** | Engine executable paired with `quake-shareware`; no timedemo score verified |
| Incoming demo | [philscomputerlabgames](https://archive.org/details/philscomputerlabgames) | Collected only (untested) | Direct3D period demo |
| MDK demo | [MDK_1020](https://archive.org/details/MDK_1020) | Collected only (untested) | Software renderer candidate |
| Quake shareware 1.06 | [quake-shareware](https://archive.org/details/quake-shareware) | **Host-tested (Win95 OSR2)** | Provided `id1/pak0.pak` for GLQuake host runs |
| Quake II test demo | [QuakeII_1020](https://archive.org/details/QuakeII_1020) | **Extracted offline only** | `ref_gl.dll` extracted for inspection; not executed |
| Quake III Arena demo | [QuakeIiiArenaDemo](https://archive.org/details/QuakeIiiArenaDemo) | Collected only (untested) | OpenGL timedemo candidate |
| Serious Sam Second Encounter demo | [serioussamsedemo](https://archive.org/details/serioussamsedemo) | Collected only (untested) | Later 3D workload |
| Serious Sam Test 1 | [samtest_05292000](https://archive.org/details/samtest_05292000) | Collected only (untested) | OpenGL test release |
| Shogo demo | [ShogoMobileArmorDivisionDemo](https://archive.org/details/ShogoMobileArmorDivisionDemo) | Collected only (untested) | Period 3D workload |
| Turok Dinosaur Hunter demo | [TUROK_201402](https://archive.org/details/TUROK_201402) | Collected only (untested) | Period 3D workload |
| Unreal Tournament demo 348 | [unreal-tournament-demo-version-348](https://archive.org/details/unreal-tournament-demo-version-348) | Collected only (untested) | Timedemo candidate |

#### Utilities (1 item)

| Program | Archive.org item | Status | Notes |
| :--- | :--- | :--- | :--- |
| CPU-Z Vintage Edition 1.04 | [cpu-z_1.04-win9x](https://archive.org/details/cpu-z_1.04-win9x) | Collected only (untested) | Supporting Win9x CPU identification utility |

#### DOS and Windows 3.x (14 items)

| Program(s) | Archive.org item | Status | Notes |
| :--- | :--- | :--- | :--- |
| AIDA 2.14 for DOS | [freesoftwarefordos_system_aida](https://archive.org/details/freesoftwarefordos_system_aida) | Collected only (untested) | DOS system info and diagnostics |
| CACHECHK 4 | [cachechk](https://archive.org/details/cachechk) | Collected only (untested) | DOS cache and memory benchmark |
| Dr. Hardware Sysinfo 3.7e | [drhard](https://archive.org/details/drhard) | Collected only (untested) | DOS-era sysinfo and benchmark utility |
| Frog VGA Speed Test | [TESTVGA](https://archive.org/details/TESTVGA) | Collected only (untested) | DOS VGA workload |
| Landmark System Speed Test 2.0 | [msdos_SPEED20_shareware](https://archive.org/details/msdos_SPEED20_shareware) | Collected only (untested) | DOS speed test |
| Legacy DOS utilities pack (13 tools: Axel Folley 1.994a, GBench, HDD-Speed 2.1, IDG Benchmark, JC-Bench, PC Magazine Labs 5.6, PC Player Benchmark, PC Week Labs 1.20, RaidMark, RKT CDBench 1.05c & 1.07, SpeedSys 3.21/4.70/4.78, Superscape VGA 1.0/1.0c) | [daryldixonretro-other-dos-gems](https://archive.org/details/daryldixonretro-other-dos-gems) | Collected only (untested) | 13 DOS benchmark archives from one collection item |
| PC Magazine Labs Graphics Performance Tests 1.1 | [BENCHG11_ZIP](https://archive.org/details/BENCHG11_ZIP) | Collected only (untested) | Legacy display workload |
| PC Magazine Labs Windows Benchmark | [win3_bench](https://archive.org/details/win3_bench) | Collected only (untested) | Windows 3.x era |
| Precision CPU Speed Test | [msdos_MAXSPEED_shareware](https://archive.org/details/msdos_MAXSPEED_shareware) | Collected only (untested) | DOS speed test |
| Superscape 3D Bench | [3dbench](https://archive.org/details/3dbench) | Collected only (untested) | DOS VGA benchmark |
| TI WinTach 1.2 (ZIP) | [WINTCH12_ZIP](https://archive.org/details/WINTCH12_ZIP) | Collected only (untested) | Win16 video benchmark (ZIP format) |
| WinBench 3.11 | [WINBN311_ZIP](https://archive.org/details/WINBN311_ZIP) | Collected only (untested) | Win16 era |
| Windows User Benchmarks | [WUBENCH_ZIP](https://archive.org/details/WUBENCH_ZIP) | Collected only (untested) | Older Windows benchmark |
| WinTach 1.2 (floppy image) | [ti-win-tach-1.2-video-benchmark-for-windows](https://archive.org/details/ti-win-tach-1.2-video-benchmark-for-windows) | Collected only (untested) | Windows 3.1-era Win16 candidate |

#### Magazine cover-disc extracts (6 items with byte-range member extracts only)

Individual utilities were extracted by ISO directory offset without downloading the complete magazine CD/DVD images.

| Extracted utilities | Archive.org item | Status | Magazine issue |
| :--- | :--- | :--- | :--- |
| HD Speed, HD Tach 2.61 | [APC0902D2](https://archive.org/details/APC0902D2) | Collected only (untested) | APC, September 2002 (Australia) |
| BenchemAll 2.52, BenchMax, CPU Bench, MasmoBench, MBench, SiSoft Sandra 2003, SynthMark, TexBench, Whetstone, XMark | [computer200322cd](https://archive.org/details/computer200322cd) | Collected only (untested) | Computer 22/2003 (Czech Republic) |
| HD Tach 2.70 | [czchip200604dvd](https://archive.org/details/czchip200604dvd) | Collected only (untested) | Chip, April 2006 (Czech Republic) |
| CPUmark 99 | [czlevel50cd](https://archive.org/details/czlevel50cd) | Collected only (untested) | Level 50, March 1999 (Czech Republic) |
| AMD N-Bench, CD Speed 99, CoreTest 99, DVD Speed 99, SLBench, WinTune CD edition | [dosvpr-0107](https://archive.org/details/dosvpr-0107) | Collected only (untested) | DOS/V Power Report, July 2001 (Japan) |
| AAHDD 0.13, AMD N-Bench 2.0, Cinebench 2000 disc edition, DBNCH 1.22, Dr. Hardware 2002, GLClock, HDBENCH 3.30, MSPEED 1.1, Natsumi benchmark, Nero CD Speed, Nero DVD Speed, **OpenGL Bench 1.62** (`oglbench.exe`), SiSoft Sandra 8.59, Super PI, WCPUID 3.0f, WMAB 2.30 | [dosvpr-0203](https://archive.org/details/dosvpr-0203) | **Extracted offline only** (`oglbench.exe`); rest collected only (untested) | DOS/V Power Report, March 2002 (Japan) |

#### Collections and unpacked utilities (2 items)

| Collection / unpacked contents | Archive.org item | Status | Notes |
| :--- | :--- | :--- | :--- |
| Benchmarks v1 (`Benchmarks_v1.iso`) | [benchmarks-v-1](https://archive.org/details/benchmarks-v-1) | Collected only (untested) | Demo collection with benchmark launchers |
| Windows 98 SE Benchmark Archive (self-extracting archive + 7 unpacked utilities: 3D WinBench 2000 standalone installer, CrystalCPUID 4.15, **CrystalMark 2004 R3 graphics tools** including `CM09OGL.exe`, DiskSpeed32, Everest Home Edition, Roadkil's Disk Speed, WinBench 99 standalone installer) | [windows-98-se-benchmark-archive](https://archive.org/details/windows-98-se-benchmark-archive) | **Static-import audited only** (`CM09OGL.exe`); rest extracted only (untested) | `CM09OGL.exe`: 0/43 missing GL imports; CrystalMark archive omits main launcher; none executed |

---

## Non-Archive.org guest software references

| Software | Upstream source | Status | Notes & limits |
| :--- | :--- | :--- | :--- |
| **RetroZilla 2.3 (English Win32)** + 5 pinned npm polyfills (`json3@3.3.3`, `promise-polyfill@8.3.0`, `classlist.js@1.1.20150312`, `sizzle@2.3.10`, `whatwg-fetch@2.0.4`) | [rn10950/RetroZilla 2.3-release](https://github.com/rn10950/RetroZilla/releases/tag/2.3-release) (ZIP SHA-256 `186579ffe158d892aabe68cff8af620ffc8ff4207de37d1d2c25a5ac70121a76`) | **Hardware-tested (J516c) & Host-tested** (Win95 OSR2 768 MiB) | Patched `comm.jar` location handler + app-local OLE adapter; verified local HTML/JS/DHCP/HTTP checks ([patches/win95/README.md](../patches/win95/README.md), [j516c-win95-768.md](j516c-win95-768.md)). Public HTTPS browsing remains unqualified. |
| **vmdisp9x (`v1.2025.0.119`)** | [JHRobotics/vmdisp9x](https://github.com/JHRobotics/vmdisp9x/releases/tag/v1.2025.0.119) | **Host-evaluated reference only** | Evaluated in disposable host display experiments; **not shipped by Glass9x** (Glass9x uses inbox VGA or its own opt-in Win16 `G9PANEL.DRV`). |
| **Opera 10.10 / 10.63 & Windows 95 Winsock 2 update** | *No upstream URL recorded in workspace* | **Host-evaluated & rejected** (Win95 OSR2) | Tested on disposable Win95 OSR2 host copies ([j516c-win95-768.md](j516c-win95-768.md)): Opera 10.10 requested the Winsock 2 update and Opera 10.63 required unavailable `DuplicateTokenEx`. Provenance gap noted; no download URL is inferred. |

---

## API specifications and technical references

| Topic | Reference |
| :--- | :--- |
| **OpenGL 1.1 specification** | [Khronos OpenGL 1.1 Specification (PDF)](https://registry.khronos.org/OpenGL/specs/gl/glspec11.pdf) |
| **DirectDraw surface capabilities (`DDSCAPS2`)** | [Microsoft Learn — `DDSCAPS2` structure](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/ns-ddraw-ddscaps2) |
| **Direct3D 7 `MultiplyTransform`** | [DirectX 7 Developer Documentation — `MultiplyTransform`](https://library.thedatadungeon.com/directx7/devdoc/live/directx/imref_1smc.content.htm) |
| **DirectX 7 material color sources** | [DirectX 7 Developer Documentation — Material Color Sources](https://library.thedatadungeon.com/directx7/devdoc/live/directx/imref_192c.content.htm) |
| **Direct3D spotlight & attenuation math** | [Microsoft Learn — Attenuation and Spotlight Factor](https://learn.microsoft.com/en-us/windows/win32/direct3d9/attenuation-and-spotlight-factor) |
| **Win9x Device Manager problem codes** | [Microsoft Learn — `CM_PROB_NOT_CONFIGURED`](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/cm-prob-not-configured) · [Microsoft Learn — `CM_PROB_NEED_RESTART`](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/cm-prob-need-restart) |

---

## Aurora Silicon repositories and related documentation

### Stack repositories

| Repository | Role |
| :--- | :--- |
| [aurora-silicon/Glass9x](https://github.com/aurora-silicon/Glass9x/tree/unified-windows) | Unified Windows 95 OSR2, 98 FE/SE, and Me drivers, labs, and ARM64 firmware overlays |
| [aurora-silicon/mu](https://github.com/aurora-silicon/mu/tree/unified-windows) | Project Mu UEFI firmware and [AuroraCsm (`a5c9dcd1`)](https://github.com/aurora-silicon/mu/tree/a5c9dcd1a57a61df680bd96b765e914d1770a2ba/Silicon/Apple/AppleSiliconPkg/Application/AuroraCsm); J516c APM ([PR #117](https://github.com/aurora-silicon/mu/pull/117)), thermal timer ([PR #119](https://github.com/aurora-silicon/mu/pull/119)), and PCnet ([PR #120](https://github.com/aurora-silicon/mu/pull/120)) |
| [aurora-silicon/aura](https://github.com/aurora-silicon/aura/tree/unified-windows) | EL2 bootloader, hardware handoff, volatile transport, and EL2 SMC service (`CSM_SMC=1`) |
| [aurora-silicon/Glass](https://github.com/aurora-silicon/Glass/tree/unified-windows) | Portable ARM64 Apple Silicon cores (`AppleAgxWddm`, `AppleBcmWifi` at [`e9671ea`](https://github.com/aurora-silicon/Glass/tree/e9671ea3a5915aa8f95ff465dbcf0c067b2fc381), DCP/RTKit/DART) compiled verbatim by Glass9x overlays |
| [aurora-silicon/mesa](https://github.com/aurora-silicon/mesa/tree/unified-windows) | Aurora Mesa offline compiler (`mesa_clc`, G15C CODE/USC templates) for the optional J516c AGX compute shader (distinct from archived Mesa 3.0 above) |
| [aurora-silicon/GlassXP](https://github.com/aurora-silicon/GlassXP) · [aurora-silicon/Glass7](https://github.com/aurora-silicon/Glass7) | Sibling projects for Windows 2000/XP/2003 (NT 5) and Vista/7 (NT 6.0/6.1) |

### Related Glass9x documents

- [J516c desktop, AGX graphics, and game API verification](j516c-desktop.md)
- [Win9x game API checks and archived compatibility test procedures](../tools/win9x/lab/game-paths.md)
- [J516c Windows 98 SE and Me verification](j516c-win9x.md)
- [J516c Windows 95 OSR2 baseline verification](j516c-win95.md)
- [J516c Windows 95 OSR2 768 MiB, RetroZilla, and input stall verification](j516c-win95-768.md)
- [Windows 95 OSR2 768 MiB and RetroZilla patch instructions](../patches/win95/README.md)
- [J516c Windows 95 APM and SMC power verification](j516c-power.md)
- [Win95 / 98 FE / 98 SE / Me display, input, and storage compatibility matrix](win9x-display-input.md)
- [J516c Win9x Device Manager identity rules](win9x-identity.md)
