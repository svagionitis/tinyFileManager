# Integration Test Sample Videos

Tiny synthetic 10-second video fixtures (`320x240`, `10 fps`, `10.0 s`, 100 frames, 440 Hz sine audio) generated with:

`ffmpeg version 9.0.2-full_build-www.gyan.dev`

## Files

| File | Container | Video | Audio | Size (bytes) | Notes |
| :--- | :--- | :--- | :--- | ---: | :--- |
| [sample_10s.mp4](sample_10s.mp4) | MP4 | H.264 (`libx264`, `yuv420p`) | AAC 48 kHz stereo (`eng`) | 200,924 | `+faststart` (`moov` before `mdat`) |
| [sample_10s_nofaststart.mp4](sample_10s_nofaststart.mp4) | MP4 | H.264 (`libx264`, `yuv420p`) | AAC 48 kHz stereo (`eng`) | 200,924 | Default mux (`moov` after `mdat`) |
| [sample_10s.mkv](sample_10s.mkv) | MKV | H.265/HEVC (`libx265`, `yuv420p`) | AC-3 48 kHz stereo (`eng`) | 266,575 | EBML multi-track container |
| [sample_10s.avi](sample_10s.avi) | AVI | MPEG-4 (`XVID`) | MP3 44.1 kHz stereo | 304,990 | RIFF/AVI container |
| [sample_10s.ts](sample_10s.ts) | MPEG-TS | H.264 (`libx264`, `yuv420p`) | AAC 48 kHz stereo | 266,584 | 188-byte TS packets (PAT/PMT) |

## Reproduction Commands

Run from this directory (`tests/samples/videos/`):

```sh
# MP4 (faststart): H.264 + AAC
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libx264 -pix_fmt yuv420p \
  -c:a aac -ar 48000 -ac 2 -metadata:s:a:0 language=eng \
  -movflags +faststart sample_10s.mp4

# MP4 (no faststart / tail moov): H.264 + AAC
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libx264 -pix_fmt yuv420p \
  -c:a aac -ar 48000 -ac 2 -metadata:s:a:0 language=eng \
  sample_10s_nofaststart.mp4

# MKV: HEVC + AC-3
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libx265 -pix_fmt yuv420p \
  -c:a ac3 -ar 48000 -ac 2 -metadata:s:a:0 language=eng \
  sample_10s.mkv

# AVI: XVID + MP3
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v mpeg4 -vtag XVID -q:v 5 \
  -c:a libmp3lame -ar 44100 -ac 2 \
  sample_10s.avi

# MPEG-TS: H.264 + AAC (188-byte stride)
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libx264 -pix_fmt yuv420p \
  -c:a aac -ar 48000 -ac 2 -f mpegts \
  sample_10s.ts
```
