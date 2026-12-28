# Changelog

## 1.9.1 (2026-12-28)

### Improvements

- A fully loaded video on repeat starts again at once, without loading it all again. (requested by
  @jinzaikoza-maker)
- When YouTube cannot be reached, the message now says that your DNS may be blocking it.

### Fixes

- With Pre-load on, the loaded part could drop to 0% during a jump, or say "Loaded" too early.
- At the end of a video resumed partway, "Skipped" could show although nothing was skipped.

## 1.9.0 (2026-12-26)

### Features

- Subscriptions: a round "All" at the start of the row opens a page with every channel you follow.
  (requested by @jinzaikoza-maker)
- On that page, "Mark all as seen" clears the dots of every channel at once. (requested by @jinzaikoza-maker)
- Shuffle, next to Play all in playlists and Downloads groups. With repeat on, the same mixed order plays again.
  (requested by @jinzaikoza-maker)
- The touchpad opens the search and its keyboard, except while a video plays. (requested by @jinzaikoza-maker)

### Improvements

- Going down a page of videos now moves by whole rows: no more row cut in half at the top.
  (requested by @jinzaikoza-maker)
- Play all and a channel's latest video button look like the others and take your colour only while selected.
  (requested by @jinzaikoza-maker)

### Fixes

- The picture could stand still without the loading spinner, for example during a network cut.
- During a network cut, a jump inside what was already loaded could end on an error instead of playing on.
- Captions turned off or changed while they were still loading could come back.
- A caption chosen on a paused video, just after a jump, could stay hidden until playing again.

## 1.8.1 (2026-12-23)

### Improvements

- Downloads are faster, above all when YouTube's server is far away: several parts come at once.
- Fewer requests to YouTube: changing the quality, downloading the video that plays or opening it again no longer
  asks for it again. During a block ("YouTube is blocking your connection"), Playtube also asks less.

### Fixes

- A video could stop every few seconds after a jump, above all in 1080p at 60 frames a second. Videos are now read
  in small parts instead of one long request.
- After a network cut, a video could stay frozen even once the network was back. It now goes on by itself, or an
  error shows with Try again.
- Playtube could close by itself when a video was left while it was loading with Pre-load on.
- A video whose picture was cut on the way could be taken for finished, and the next one played.
- During a block, trying again showed "YouTube did not answer" instead of saying that YouTube blocks the connection.

## 1.8.0 (2026-12-20)

### Features

- A repeat button in the player: what plays starts again at its end (a playlist from its first video, or the
  video alone); pressed again, a "1" shows and it plays only once more. Circle on the next video's card stops it.
  (requested by @jinzaikoza-maker)
- Play all on a Downloads group, offline. (requested by @jinzaikoza-maker)
- History on the home, off by default. For you, History and Subscriptions are now in the home topics' list: turn
  each on or off and place it among your topics; Square grabs a row and Up / Down move it at once.
  (requested by @Tony7750)
- A reload button at the top of Home, Subscriptions and Library. (requested by @Tony7750)
- A line of help for each setting, at the bottom of its page. (requested by @jinzaikoza-maker)

### Improvements

- The Channels tab is now a row at the top of Subscriptions, as on YouTube: your channels, those with the newest
  videos first, then their latest videos.
- A tab opened again within 10 minutes shows what it had at once, then loads again after that, also when you come
  back to the home from a video. (requested by @Tony7750)
- In the player, the bar now hides after 4 seconds without a press even when the progress bar or a button is
  selected. The suggestions stay open while you browse them. (requested by @Tony7750)
- A video's dot goes as soon as you open it. (requested by @jinzaikoza-maker)

### Fixes

- A channel's dot stayed after the channel was opened. It now means new videos since you last opened that
  channel, and the Subscriptions tab no longer clears it. (reported by @jinzaikoza-maker)

## 1.7.1 (2026-12-18)

- Finer seeking: Left / Right and the left stick move 2 s a press, L1 / R1 move 10 s, and L2 / R2 now jump between
  chapters (a minute without chapters). Held, they go on faster. (requested by @Tony7750)

## 1.7.0 (2026-12-18)

- The settings in six categories: Display, Playback, Home and videos, SponsorBlock, Account and history, and
  About. Each is a card with its icon that opens a page of its own.
- The player's progress bar can be selected: Down from the video selects it (thicker, with a round handle) and
  Left / Right move along it; Down again goes to the buttons, Up back. The part of the video already loaded
  always shows on it. (requested by @jinzaikoza-maker)
- Fixed: once the bar was brought up, Left / Right and the left stick went from one button to the next instead of
  moving along the timeline; only L1 / R1 sought. Down now selects the timeline, where they seek. (reported by
  @Tony7750)
- A dot shows what is new since your last visit: on the Subscriptions tab and its new videos, and on the
  Channels tab and the channels with something new. (requested by @jinzaikoza-maker)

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

## 1.4.4 (2026-12-14)

- A faster interface: only the parts of the screen that changed are drawn again. On a PS4, the menus are drawn
  in about half the time, and a video skips far fewer pictures while the player's bar is shown. (contributed by
  @laika02)

## 1.4.3 (2026-12-13)

- A crash while pictures load is fixed: thumbnails in the WebP format (DeArrow's, and some of YouTube's) could
  damage the app's memory on the console.
- The crash report now holds the crash itself (it could hold a later fault of the report's own making), and it
  asks what you were doing when Playtube stopped.

## 1.4.2 (2026-12-11)

- Playtube in Arabic: choose it in the settings, or it is picked by itself when the console is in Arabic. The
  layout itself is not mirrored yet. (requested by @alaa6a27)

## 1.4.1 (2026-12-09)

- The playback speed and the subtitles you chose stay from one video to the next, and when Playtube is started
  again, until you change them. Live streams always play at normal speed. (requested by @Tony7750)

## 1.4.0 (2026-12-07)

- Suggestions in the player: from the row of icons, press down to see the videos YouTube proposes after this one
  (your queue and the rest of the playlist first). Cross plays one, Triangle adds it to the queue.
- The video's description: a new icon in the player opens it beside the playing video, with the views and the date.
- A larger interface, closer to YouTube on a TV: three videos across the screen instead of four. "Interface size"
  in the settings brings the former size back.
- The home's rows only show videos: no more channels or playlists among them.
- Fixed: some arrow symbols in titles and descriptions showed as empty boxes.

## 1.3.0 (2026-12-04)

- Playtube without a Google account: follow channels, see their latest videos in the Subscriptions tab and keep a
  history, all of it on the console only. When you sign in later, Playtube offers to add those channels to your
  account. The history on the console can be turned off or cleared in the settings.
- A setup at the first launch: the language, a Google account or a local one, the topics of the home and a few
  preferences. It can be skipped, and run again from the settings.
- The left stick moves in the menus and seeks in the player, like the arrows.
- After a crash, Playtube offers to report it at its next start: a QR code opens a ready-made report on GitHub with
  the crash's details, nothing is sent without you. It can be turned off in the settings.
- A video that was playing when the console went to a game or to rest mode starts again when you come back.
- An age-restricted video now says so: YouTube only gives them to a signed-in account whose age is confirmed, and
  Playtube cannot play them.
- Fixed: in a dialog, two buttons with long labels could go past its edge.
- Known limit: without an account, the Subscriptions tab also lists the channels' Shorts (YouTube's public feed
  does not tell them apart).

## 1.2.2 (2026-11-30)

- Fixed: on some firmware versions (reported on 6.72), Playtube showed in a quarter of the screen. The cause was not
  the one 1.2.1 addressed: the console's own shaders do not list their inputs in the same order on every firmware,
  and Playtube now checks that order at start.

## 1.2.1 (2026-11-29)

- L1 and R1 switch between the tabs.
- Fixed: on a PS4 Pro, Playtube filled only a quarter of the screen.

## 1.2.0 (2026-11-21)

- The player is tidier: one row of round icons under the progress bar, the settings (quality, speed, volume,
  picture, audio track) in their own panel, the channel's picture beside its name.
- Added HDMI-CEC support: your TV's remote works in Playtube (arrows, OK, Back), if "Enable HDMI Device Link" is on
  in the PS4's settings and your TV is compatible.
- When YouTube's anti-bot check blocks the connection, Playtube says so (the block is temporary and signing in
  does not lift it) instead of YouTube's "sign in to confirm you're not a bot", and asks YouTube much less while it
  lasts.
- What plays next by itself is no longer a video already played since Playtube was started.
- Where you are in a video is sent to your YouTube history every 2 minutes instead of every 30 seconds.
- Fixed: the videos watched no longer went into the YouTube history (YouTube now asks for more than before).
- Fixed: a video whose stream YouTube cut on the way stopped as if it had ended; it now starts again from where it
  was.
- Fixed: when a video's page did not come, nothing played after it and the player closed; the page is now asked
  again.
- Fixed: some videos filled the log with the same warning.

## 1.1.1 (2026-11-18)

- Fixed: after Playtube had been open for hours, every video played in 360p whatever the quality chosen.
- Fixed: once the update was downloaded, the text of the banner at the top of the settings went past it.

## 1.1.0 (2026-11-15)

- Fixed: some videos (a picture 1080 pixels wide, often a song over a still picture) closed Playtube a few
  seconds after they started or when they were closed.
- DeArrow: an option (off by default) replaces clickbait titles and thumbnails with the ones the DeArrow
  community chose.

## 1.0.0 (2026-11-14)

- First version of Playtube.
- Fixed: a video resumed after a pause of several minutes closed Playtube (CE-34878-0); after a very long pause
  the video now asks YouTube for new addresses and goes on from the same second.
