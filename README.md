# GHReleases

**English** | [Polski](README.pl.md)

Downloads files from GitHub Releases on Windows 95, 98, Me, NT 4.0, 2000 and XP.
A single `GHReleases.exe`, no installation and no extra DLLs. CPU: 486 or newer.

![Release list on Windows 98](docs/screenshots/releases.png)

1. Paste a link, e.g. `https://github.com/pbatard/rufus`, and click **Load**.
   `user/project` and links to a specific release (`/releases/tag/...`) work too.
2. Select a release and a file, then click **Download...**.

You can also pass the link as an argument: `GHReleases.exe https://github.com/user/project`.
The interface is in Polish on Polish Windows and in English everywhere else.

Interrupted downloads resume automatically. When GitHub provides a SHA-256 checksum,
the downloaded file is verified against it.

| Downloading | Done, checksum verified |
|---|---|
| ![Download in progress](docs/screenshots/downloading.png) | ![Finished download](docs/screenshots/done.png) |

## SSL

TLS 1.2 (BearSSL 0.6) is built into the program; the system's own SSL is not used.
Server certificates are verified, so **the computer's date must be correct**.

If GitHub ever moves to an unknown certificate authority, put an up-to-date `cacert.pem`
(e.g. from https://curl.se/docs/caextract.html) next to the EXE. It is added to the built-in list.
Every CA certificate in that file is trusted, so only get it from a source you trust.

## Limitations

- public repositories only; GitHub allows 60 release list requests per hour from one IP address,
- IPv4 only, no proxy support,
- FAT32 holds files up to 4 GB, FAT16 up to 2 GB.

## Building

Linux or WSL with `i686-w64-mingw32-gcc`: `sh build.sh`.
Download resume test (WSL): `python3 tests/flaky.py build/cli.exe`.

On GitHub the program is built by the `Kompilacja` workflow: the EXE is in its artifacts, and pushing
a `v*` tag (e.g. `v1.0`) creates a release with the EXE attached.

Tested on Windows 98 SE (486 DX2, 86Box) and Windows 11. The other systems listed above have not been tested yet.

## License

MIT ([LICENSE](LICENSE)). Includes BearSSL, Copyright (c) 2016 Thomas Pornin, also under the MIT license
(`third_party/bearssl-0.6/LICENSE.txt`).
