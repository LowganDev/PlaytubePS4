# Test media

Generated, no third-party content.

- `clip.mp4`: 4 s, 320x180, 25 fps H.264 colour pattern (FFmpeg `testsrc2`) with a 440 Hz AAC tone:

      ffmpeg -f lavfi -i testsrc2=size=320x180:rate=25 -f lavfi -i sine=frequency=440:sample_rate=48000 -t 4 \
          -c:v libx264 -pix_fmt yuv420p -g 25 -c:a aac -b:a 64k -movflags +faststart clip.mp4

- `square.mp4`: 2 s, 270x270, 25 fps H.264 colour pattern, no sound: a picture whose rows (1080 bytes) are not on
  64 bytes, as mpv's software output wants them:

      ffmpeg -f lavfi -i testsrc2=size=270x270:rate=25 -t 2 -c:v libx264 -pix_fmt yuv420p square.mp4

- `long.mp4`: 16 s, 320x180, 15 fps, some 600 KB: a file longer than its first ranges (a stream cut on the way):

      ffmpeg -f lavfi -i testsrc2=s=320x180:r=15:d=16 -f lavfi -i sine=f=330:d=16 -c:v libx264 -profile:v main \
          -pix_fmt yuv420p -g 15 -b:v 300k -maxrate 300k -bufsize 150k -c:a aac -b:a 32k -movflags +faststart long.mp4

- `slow.mp4`: 6 s, 320x180, one picture a second, with sound (its picture stands still between two):

      ffmpeg -f lavfi -i testsrc2=size=320x180:rate=1 -f lavfi -i sine=f=330:sample_rate=48000 -t 6 -c:v libx264 \
          -pix_fmt yuv420p -g 2 -c:a aac -b:a 32k -movflags +faststart slow.mp4

- `minute.mp4`: 64 s, 64x36, 5 fps, with sound: long enough to be resumed on the way (past 30 s):

      ffmpeg -f lavfi -i testsrc=size=64x36:rate=5 -f lavfi -i sine=f=330:sample_rate=16000 -t 64 -c:v libx264 \
          -pix_fmt yuv420p -g 25 -crf 35 -c:a aac -b:a 8k -movflags +faststart minute.mp4

- `one.vtt`: one WebVTT cue ("Bonjour", 0-3 s).
- `tone.mp3`: 1.5 s stereo 440 Hz tone, the music tests' track:

      ffmpeg -f lavfi -i sine=frequency=440:duration=1.5:sample_rate=44100 -ac 2 -c:a libmp3lame -b:a 64k \
          -metadata title=tone tone.mp3
- `hls/`: the clip as an HLS playlist of four MPEG-TS segments (a live stream's shape):

      ffmpeg -i clip.mp4 -c copy -bsf:v h264_mp4toannexb -f hls -hls_time 1 -hls_list_size 0 \
          -hls_segment_type mpegts -hls_segment_filename 'hls/segment%d.ts' hls/live.m3u8
