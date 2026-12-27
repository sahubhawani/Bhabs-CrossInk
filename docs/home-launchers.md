---
title: Home Launchers
nav_order: 11
---

# Home Launchers

On X3 and X4, an app from your SD card can replace the built-in Home screen.
Changing the app only means copying a new file; the firmware stays the same.

These apps run on [Dessen](https://github.com/Free-Ink/dessen), FreeInk's
small app runtime. Dessen is a pre-release, so a later CrossInk version may ask
you to update your apps.

## Use a launcher

1. Copy the app's folder into `/plugins/` on the SD card. It holds `app.bin`
   and `manifest.json`, for example `/plugins/numbers-home/app.bin`.
2. Choose **Settings > System > Plugins > Enabled**.
3. Choose the app in **Settings > Display > Home Launcher**.

To leave the app, hold **Back** for one second. The built-in Home opens, and the
app returns the next time you go Home. Choose **Built-in** in **Home Launcher**
to stop using it. CrossInk also opens its own Home when the app is missing,
damaged or crashes, or when plugins are disabled.

Install apps only from people you trust. An app can read, change and delete
books and other files on the SD card. It cannot open files that CrossInk keeps
private, such as saved passwords, and it has no Wi-Fi access.

## Numbers Home

`apps/numbers-home` in the CrossInk source shows the current book's cover, a
square for each percent you have read, its reading statistics, and totals for
all books. The statistics need **Track Reading Stats**.

| Button | Action |
| --- | --- |
| Back | Open the menu: Settings, File Transfer, Plugins, Built-in Home |
| Confirm | Continue reading |
| Left | Library |
| Right | Browse files |
| Side Up and Down | Show another of your last three books |

## Build an app

An app is one C file, `main.c`, and a `manifest.json` with `"home": true`. Start
from `apps/numbers-home` and Dessen's
[writing apps guide](https://github.com/Free-Ink/dessen/blob/main/docs/writing-apps.md).

```sh
git submodule update --init dessen
pio run -e default   # once, to install the ESP32-C3 compiler
python3 scripts/build_dessen_app.py apps/numbers-home
```

Copy the folder it prints, such as `build/plugins/numbers-home`, to `/plugins/`.
Try it without a reader by copying it to `fs_/plugins/` in the
[simulator](./simulator.md). `scripts/run_simulator_smoke_test.py --home-launcher`
checks Numbers Home and the fallback to the built-in Home.

An app may use up to 64 KB of memory, but an X3 or X4 often has less free in one
block. The build script reserves only what the app needs, plus 4 KB of stack.

### What CrossInk provides

Drawing, buttons, timers, files, recent books, progress, covers, battery, button
hints, and opening books and CrossInk screens work as Dessen documents them.
Network, cryptography, on-screen keyboard and frontlight calls report that they
are unavailable.

Dessen has no call for reading statistics, so CrossInk adds three read-only
files: `/.crossink/app/recent-book-0` (the last book opened) to `recent-book-2`.
Read one with `dsn_fs_read`; 2 KB is enough space. They exist only for apps, not
on the SD card. Each line is `key=value`:

| Key | Value |
| --- | --- |
| `books` | How many of the three files describe a book |
| `path`, `title`, `author` | The book. Missing when there is no such book |
| `chapter` | Current chapter. Sent only for EPUBs |
| `percent` | Progress from 0 to 100 |
| `seconds_left` | Estimated time to finish |
| `seconds_read`, `pages`, `sessions`, `wpm` | This book's statistics |
| `all_seconds_read`, `all_books_finished`, `all_pages` | Totals for all books |

A key is missing when CrossInk does not know the value or when statistics are
off. Ignore keys you do not recognise, because more may be added.
