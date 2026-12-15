#!/usr/bin/env python3
"""The Downloads tab of the README's screenshots: the chosen videos of make-showcase.py as downloads, in their order,
all finished but the second, paused part way. The files are empty (sparse) files of a plausible size: nothing is downloaded.

    python3 scripts/readme/make-downloads.py SHOWCASE_DIR DATA_DIR

Writes DATA_DIR/downloads/downloads.json and, for each video, DATA_DIR/downloads/<id>/ with thumb.jpg (the
showcase's picture), video.mp4 and audio.m4a (or video.mp4.part for the paused one).
"""
import json
import os
import shutil
import sys
import time

VIDEO_PER_MINUTE = 11 * 1000 * 1000  # about a 1080p AVC stream
AUDIO_PER_MINUTE = 960 * 1000        # 128 kb/s
PAUSED_AT = 0.42


def sparse(path, size):
    with open(path, "wb") as f:
        f.truncate(size)


def main(showcase, data):
    with open(os.path.join(showcase, "chosen.json"), encoding="utf-8") as f:
        videos = json.load(f)
    folder = os.path.join(data, "downloads")
    os.makedirs(folder, exist_ok=True)
    now = int(time.time())
    entries = []
    for index, video in enumerate(videos):
        own = os.path.join(folder, video["id"])
        os.makedirs(own, exist_ok=True)
        shutil.copyfile(os.path.join(showcase, "img", "vi", video["id"], "hq720.jpg"), os.path.join(own, "thumb.jpg"))
        minutes = video["seconds"] / 60
        video_size, audio_size = int(minutes * VIDEO_PER_MINUTE), int(minutes * AUDIO_PER_MINUTE)
        paused = index == 1
        if paused:
            sparse(os.path.join(own, "video.mp4.part"), int((video_size + audio_size) * PAUSED_AT))
        else:
            sparse(os.path.join(own, "video.mp4"), video_size)
            sparse(os.path.join(own, "audio.m4a"), audio_size)
        entries.append({"id": video["id"], "title": video["title"], "channel": video["channel"],
                        "channelId": video["channelId"], "duration": video["duration"], "seconds": video["seconds"],
                        "state": "paused" if paused else "done", "height": 1080, "videoFormat": "",
                        "audioFormat": "", "separateAudio": True, "total": video_size + audio_size,
                        "added": now - index * 600})
    entries.reverse()  # the list is kept oldest first and shown newest first: the first chosen comes first
    with open(os.path.join(folder, "downloads.json"), "w", encoding="utf-8") as f:
        json.dump({"version": 1, "downloads": entries}, f, ensure_ascii=False)
    print("%d downloads" % len(entries))


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
