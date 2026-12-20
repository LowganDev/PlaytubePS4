<h1 align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="images/logo-on-dark.png">
    <img alt="Playtube" src="images/logo-on-light.png" width="300">
  </picture>
</h1>

<p align="center">A YouTube client for the PlayStation 4, for consoles running homebrew (GoldHEN).<br>
No ads, sponsor segments skipped, your account if you want it.</p>

<p align="center">
  <a href="https://github.com/LowganDev/PlaytubePS4/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/LowganDev/PlaytubePS4?label=release&color=0070d1"></a>
  <img alt="PS4 with GoldHEN" src="https://img.shields.io/badge/PS4-GoldHEN-003791">
  <img alt="15 languages" src="https://img.shields.io/badge/languages-15-c4302b">
  <a href="LICENSE"><img alt="Licence GPL-3.0" src="https://img.shields.io/badge/licence-GPL--3.0-blue"></a>
</p>

<p align="center">
  <a href="https://github.com/LowganDev/PlaytubePS4/releases/latest/download/IV0001-PLTB00000_00-PLTB000000100000.pkg"><img alt="Download for PS4" src="images/download.png" width="281"></a>
</p>

![Home](images/screens/home.jpg)

## Features

- **No ads, no sponsors:** [SponsorBlock](https://sponsor.ajay.app) skips sponsors, self-promotion, reminders,
  intros and outros.
- **Made for the controller:** a home by topics with a row of Shorts, a smooth interface at 60 frames a second,
  its buttons always shown on screen.
- **Your TV's remote:** with HDMI-CEC, Playtube answers the TV's remote, no controller needed (turn on "Enable
  HDMI Device Link" in the PS4's settings).
- **Playback up to 1080p and live streams,** with chapters (L2 / R2 jump between them), a picture of where you
  land while seeking, the time the video ends, the volume, the picture's size and subtitles of the size you like.
- **Shorts** played upright, ↑ / ↓ to the next one.
- **Picks up where you left off:** a red bar under the videos you started, a queue (△ on any video) played before
  the next suggestion.
- **Downloads:** keep a video on the console and watch it later, even without a connection, sorted into groups and
  searchable (the Downloads tab).
- **Pre-load** (off by default): the video is read ahead onto the console's disk, for a connection that cannot
  keep up.
- **Your account, if you want it:** sign in with a code on your phone for your recommendations, subscriptions,
  history, watch later and playlists; like, subscribe, save; what you watch goes into your YouTube history (a
  setting turns it off).
- **Or no account at all:** follow channels and keep a history on the console only, tied to no Google account.
- **Subscriptions:** a row of your channels at the top, those with the newest videos first, then their latest videos,
  with a dot on what is new.
- **Live chat** beside a live stream, and **comments** beside a video, with dislike counts from
  [Return YouTube Dislike](https://returnyoutubedislike.com).
- **Shorts only when you want them:** a setting hides them everywhere but in search.
- **[DeArrow](https://dearrow.ajay.app):** an option (off by default) that replaces the (often clickbait) thumbnails
  and titles with the ones its community chose.
- **For the whole household:** one profile per PS4 account, 15 languages, an accent colour of your choice, a
  clock as the screensaver, and updates offered at the top of the settings and downloaded in one press, with what is
  new in them.

## Alternatives

- The official YouTube PKG with the [yt_adskip_ps4](https://github.com/earthonion/yt_adskip_ps4) plugin by
  earthonion: a GoldHEN plugin that skips the ads and the sponsored segments in YouTube's own app.

## Screenshots

![V2F's channel](images/screens/channel.jpg)

![Downloads](images/screens/downloads.jpg)

![Settings](images/screens/settings.jpg)

<sub>Screenshots from the Linux build.</sub>

Playtube is not affiliated with Google or YouTube.

## Requirements

- A PS4 with GoldHEN (the app is a homebrew package; the console's firmware and saves are not touched).

## Installing

1. Download `IV0001-PLTB00000_00-PLTB000000100000.pkg` with the button at the top, copy it to the console (USB
   drive or FTP) and install it from GoldHEN → Debug Settings → Package Installer.
2. Start Playtube from the home screen.

It replaces an earlier Playtube installed with the same title id (`PLTB00000`): at the first start it takes over
that version's sign-in and recent searches, and leaves its files as they are.

Before installing: back up your saves and settings, never power off the console while a package is installing,
and prefer external storage for testing builds.

The app keeps its settings in `/data/Playtube/` on the console (settings, each PS4 account's sign-in and watching
progress in `users/`, and `playtube.log`).

## Updating

From 1.0.0: Playtube shows a banner at the top of its settings when a newer version is published. Download it
there; it goes to `/data/pkg`, then install it from GoldHEN → Debug Settings → Package Installer.

## Building

Linux (development): `cmake --preset linux-debug && cmake --build --preset linux-debug`, then
`ctest --preset linux-debug` for the tests.
PS4 package: `scripts/build-ps4.sh` (Docker, with the OpenOrbis toolchain and the PS4 libraries of the
`deps` release).

## Licence and source

Playtube is free software under the GNU General Public License v3.0 (see [LICENSE](LICENSE)). It is built with
third-party components under their own licences, listed in [THIRD_PARTY_LICENSES](THIRD_PARTY_LICENSES).
