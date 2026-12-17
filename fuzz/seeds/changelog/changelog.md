# Changelog

## 1.6.0 (2026-12-17)

- Downloads in groups: Triangle on a download puts it in a group, new or existing, moves it to another one or
  takes it out. A group is one card in the Downloads tab and opens on its videos; Triangle on it renames or
  deletes it (its videos stay). (requested by @jinzaikoza-maker)
- Search the downloads by title or channel: the button at the top of the Downloads tab, or Triangle on a
  download. (requested by @jinzaikoza-maker)
- The Downloads tab shows the space the downloads take and the space left on the console. (requested by
  @jinzaikoza-maker)
- A Channels tab: your subscribed channels with their picture and subscribers, those with the newest videos first.
  Without an account, the channels followed on the console. (requested by @jinzaikoza-maker)
- In the player, Circle or Up on the row of buttons hides the bar at once instead of leaving it on screen; the
  video goes on. (requested by @jinzaikoza-maker)
- What's new, in the settings: each version and what it brought. Before an update downloads, its window shows
  what is new in it. (requested by @jinzaikoza-maker)
- Fixed: a white frame grew to the edges of the screen when a video started or its bar was hidden. The frame that
  follows the focus flew to the player itself.

## 1.5.1 (2026-12-16)

- Fixed: Playtube could close at start with the error CE-34878-0. The PS4's C library gave all of Playtube's
  threads the same number, so two of them starting together looked like an endless loop. (reported by @yukera
  and @synixsynix404-collab)

## 1.5.0 (2026-12-15)

- Downloads: Download, in the player's row, keeps a video on the console to watch it later, even without a
  connection (not for live streams and Shorts). The new Downloads tab, just before the settings, shows how far each
  one got and how fast; Cross plays a finished one, Triangle pauses, resumes or deletes one. A download picks up
  where it stopped the next time Playtube opens, and stops with a message when the console runs short of space
  (Playtube always leaves 1 GB free). (requested by @jinzaikoza-maker)
- Pre-load, a new setting (off by default): Playtube reads the video ahead onto the console's disk, 10 minutes, 30
  minutes or the whole video, so that a slow connection does not stop it; the part already loaded shows on the
  progress bar. It takes at most 9 GB, never the disk's last GB, and nothing stays once the video is closed.
  (requested by @jinzaikoza-maker)
- The interface runs at 60 frames a second instead of 30. (contributed by @laika02)
- Quicker navigation: shorter animations, a held direction repeats sooner, and a row of videos moves only when the
  focus reaches its edge. (contributed by @laika02)
