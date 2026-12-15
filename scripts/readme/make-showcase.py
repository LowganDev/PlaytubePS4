#!/usr/bin/env python3
"""The signed-in home of the README's first screenshot: "For you" holds a chosen list of videos, then two of
Underscore_'s, and "Subscriptions" the latest of Underscore_, POTATOZ's best-of and Hugo Délire's VOD channel, then
more of Underscore_'s, as the TV client's tiles, with their thumbnails, for fake_youtube --showcase.

    python3 scripts/readme/make-showcase.py OUT_DIR

Asks YouTube's public web API (no account) for each chosen video and for the channels' Videos tab (needs Pillow).
Writes OUT_DIR/recommended.json, OUT_DIR/subscriptions.json, OUT_DIR/img/vi/<id>/hq720.jpg and OUT_DIR/chosen.json
(the chosen videos, for scripts/readme/make-downloads.py).
"""
import io
import json
import os
import sys
import time
import urllib.request
from datetime import datetime, timezone

from PIL import Image

CHOSEN = ["OMRwo4zW4bc", "SWTkcIqmviY", "kq4lFFbe2Xw", "U4S-RGNyTJA", "wCbdM5D491M", "vL3MicCtuus"]
FILLER = ("Underscore_", "UCWedHS9qKebauVIK2J7383g")
SUBSCRIBED = [("POTATOZ - LIVE & BEST-OF", "UCWOigXsq13-_-XM3vOajXFg"),
              ("Hugo Délire - Les VOD", "UCqazfKOvV6JPcSHG1vif2sw")]
AGENT = "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/140.0 Safari/537.36"


def post(endpoint, body):
    request = {"context": {"client": {"clientName": "WEB", "clientVersion": "2.20250923.01.00", "hl": "en",
                                      "gl": "FR"}}}
    request.update(body)
    req = urllib.request.Request("https://www.youtube.com/youtubei/v1/%s?prettyPrint=false" % endpoint,
                                 json.dumps(request).encode(), {"Content-Type": "application/json",
                                                                "User-Agent": AGENT})
    with urllib.request.urlopen(req, timeout=30) as reply:
        return json.loads(reply.read())


def find(node, key, out):
    if isinstance(node, dict):
        if key in node:
            out.append(node[key])
        for value in node.values():
            find(value, key, out)
    elif isinstance(node, list):
        for value in node:
            find(value, key, out)


def videos(channel_name, channel_id, count):
    lockups = []
    find(post("browse", {"browseId": channel_id, "params": "EgZ2aWRlb3PyBgQKAjoA"}), "lockupViewModel", lockups)
    out = []
    for lockup in lockups:
        meta = lockup.get("metadata", {}).get("lockupMetadataViewModel", {})
        parts = []
        for row in meta.get("metadata", {}).get("contentMetadataViewModel", {}).get("metadataRows", []):
            parts += [p.get("text", {}).get("content", "") for p in row.get("metadataParts", [])]
        badges = []
        find(lockup.get("contentImage", {}), "thumbnailBadgeViewModel", badges)
        sources = lockup.get("contentImage", {}).get("thumbnailViewModel", {}).get("image", {}).get("sources", [])
        if not sources or len(parts) < 2 or not badges:
            continue
        out.append({"id": lockup["contentId"], "title": meta.get("title", {}).get("content", ""),
                    "channel": channel_name, "views": parts[0], "when": parts[1],
                    "duration": badges[0].get("text", ""), "picture": sources[-1]["url"]})
        if len(out) == count:
            break
    return out


def views_text(count):
    """2944513 -> "2.9M views", as YouTube shortens them (cut, not rounded)."""
    if count >= 1000000:
        return "%sM views" % ("%.1f" % (count // 100000 / 10)).rstrip("0").rstrip(".")
    if count >= 10000:
        return "%dK views" % (count // 1000)
    if count >= 1000:
        return "%sK views" % ("%.1f" % (count // 100 / 10)).rstrip("0").rstrip(".")
    return "%d views" % count


def ago(published):
    days = (datetime.now(timezone.utc) - datetime.fromisoformat(published)).days
    for size, unit in ((365, "year"), (30, "month"), (7, "week"), (1, "day")):
        if days >= size:
            n = days // size
            return "%d %s%s ago" % (n, unit, "" if n == 1 else "s")
    return "today"


def duration_text(seconds):
    h, rest = divmod(seconds, 3600)
    return "%d:%02d:%02d" % (h, rest // 60, rest % 60) if h else "%d:%02d" % (rest // 60, rest % 60)


def chosen(video_id):
    """One video from the player answer (its details come even when it is not playable here)."""
    reply = post("player", {"videoId": video_id})
    details = reply["videoDetails"]
    published = reply.get("microformat", {}).get("playerMicroformatRenderer", {}).get("publishDate", "")
    seconds = int(details["lengthSeconds"])
    return {"id": video_id, "title": details["title"], "channel": details["author"],
            "channelId": details["channelId"], "views": views_text(int(details.get("viewCount", "0"))),
            "when": ago(published) if published else "", "duration": duration_text(seconds), "seconds": seconds,
            "picture": details["thumbnail"]["thumbnails"][-1]["url"]}


def tile(video):
    line = lambda text: {"lineItemRenderer": {"text": {"simpleText": text}}}
    return {"tileRenderer": {
        "contentType": "TILE_CONTENT_TYPE_VIDEO", "contentId": video["id"],
        "header": {"tileHeaderRenderer": {
            "thumbnail": {"thumbnails": [{"url": "https://i.ytimg.com/vi/%s/hq720.jpg" % video["id"],
                                          "width": 720, "height": 404}]},
            "thumbnailOverlays": [{"thumbnailOverlayTimeStatusRenderer": {
                "text": {"simpleText": video["duration"]}, "style": "DEFAULT"}}]}},
        "metadata": {"tileMetadataRenderer": {
            "title": {"simpleText": video["title"]},
            "lines": [{"lineRenderer": {"items": [line(video["channel"])]}},
                      {"lineRenderer": {"items": [line(video["views"]), line("•"), line(video["when"])]}}]}},
        "onSelectCommand": {"watchEndpoint": {"videoId": video["id"]}}}}


def feed(items):
    return {"contents": {"tvBrowseRenderer": {"content": {"tvSurfaceContentRenderer": {"content": {
        "sectionListRenderer": {"contents": [{"shelfRenderer": {"content": {"horizontalListRenderer": {
            "items": [tile(v) for v in items]}}}}]}}}}}}}


def main(out):
    picks = []
    for video_id in CHOSEN:
        picks.append(chosen(video_id))
        time.sleep(1)  # a few requests, not a burst
    filler = videos(*FILLER, 6)
    latest = []
    for name, channel_id in SUBSCRIBED:  # each one's latest that is not already among the chosen videos
        latest += [v for v in videos(name, channel_id, 2) if v["id"] not in CHOSEN][:1]
    # For you: the chosen videos, then two of Underscore_'s; Subscriptions: the latest of each channel, then more
    recommended = picks + filler[4:6]
    subscriptions = filler[:1] + latest + filler[1:4]
    os.makedirs(out, exist_ok=True)
    for name, items in (("recommended.json", recommended), ("subscriptions.json", subscriptions)):
        with open(os.path.join(out, name), "w", encoding="utf-8") as f:
            json.dump(feed(items), f, ensure_ascii=False)
    with open(os.path.join(out, "chosen.json"), "w", encoding="utf-8") as f:
        json.dump(picks, f, ensure_ascii=False, indent=1)
    for video in recommended + subscriptions:
        path = os.path.join(out, "img", "vi", video["id"], "hq720.jpg")
        if not os.path.exists(path):
            os.makedirs(os.path.dirname(path), exist_ok=True)
            req = urllib.request.Request(video["picture"], headers={"User-Agent": AGENT})
            with urllib.request.urlopen(req, timeout=30) as reply:
                picture = Image.open(io.BytesIO(reply.read())).convert("RGB")  # often WebP: JPEG for the app
            picture.save(path, "JPEG", quality=90)
    print("%d recommended, %d subscriptions" % (len(recommended), len(subscriptions)))


if __name__ == "__main__":
    main(sys.argv[1])
