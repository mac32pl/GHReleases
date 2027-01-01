# GHReleases

[English](README.md) | **Polski**

Pobieranie plików z zakładki Releases na GitHubie dla Windows 95, 98, Me, NT 4.0, 2000 i XP.
Jeden plik `GHReleases.exe`, bez instalacji i bez dodatkowych DLL. Procesor: 486 lub nowszy.

![Lista wydań na Windows 98](docs/screenshots/releases.png)

1. Wklej link, np. `https://github.com/pbatard/rufus`, i kliknij **Wczytaj**.
   Działa też `uzytkownik/projekt` oraz link do konkretnego wydania (`/releases/tag/...`).
2. Wybierz wydanie i plik, kliknij **Pobierz...**.

Link można też podać jako parametr: `GHReleases.exe https://github.com/uzytkownik/projekt`.
Interfejs jest polski na polskim Windows, w pozostałych angielski.

Przerwane pobieranie wznawia się samo. Jeśli GitHub podaje sumę SHA-256, program sprawdza z nią
pobrany plik.

| Pobieranie | Gotowe, suma kontrolna zgodna |
|---|---|
| ![Pobieranie w toku](docs/screenshots/downloading.png) | ![Zakończone pobieranie](docs/screenshots/done.png) |

## SSL

TLS 1.2 (BearSSL 0.6) jest wbudowany w program; systemowy SSL nie jest używany.
Certyfikaty serwerów są sprawdzane, więc **data w komputerze musi być poprawna**.

Gdyby GitHub przeszedł kiedyś do nieznanego urzędu certyfikacji, połóż obok EXE aktualny
plik `cacert.pem` (np. z https://curl.se/docs/caextract.html). Zostanie dołączony do wbudowanej listy.
Każdy certyfikat CA z tego pliku jest zaufany, więc bierz go tylko z pewnego źródła.

## Ograniczenia

- tylko repozytoria publiczne; GitHub pozwala na 60 odczytów listy na godzinę z jednego adresu IP,
- tylko IPv4, bez serwerów proxy,
- FAT32 mieści pliki do 4 GB, FAT16 do 2 GB.

## Budowanie

Linux lub WSL z `i686-w64-mingw32-gcc`: `sh build.sh`.
Test wznawiania pobierania (WSL): `python3 tests/flaky.py build/cli.exe`.

Na GitHubie program buduje akcja `Kompilacja`: gotowy EXE jest w jej artefaktach, a wypchnięcie
tagu `v*` (np. `v1.0`) tworzy wydanie z plikiem EXE.

Sprawdzony na Windows 98 SE (486 DX2, 86Box) i Windows 11. Pozostałych wymienionych systemów jeszcze nie testowano.

## Licencja

MIT ([LICENSE](LICENSE)). Zawiera BearSSL, Copyright (c) 2016 Thomas Pornin, także na licencji MIT
(`third_party/bearssl-0.6/LICENSE.txt`).
