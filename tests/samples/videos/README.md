# Integration Test Sample Videos

Tiny synthetic 10-second video fixtures (`320x240`, `10 fps`, `10.0 s`, 100 frames, 440 Hz / 880 Hz sine audio) generated with:

`ffmpeg version 9.0.2-full_build-www.gyan.dev`

The extra H.264+AAC+SRT, 10-bit HEVC+AAC 5.1+multi-sub, AAC 5.1 MP4, AC-3 5.1 AVI, and sidecar `.srt` fixtures mirror real-world library profiles.

## Files

| File | Container | Video | Audio | Subtitles | Size (bytes) | Notes |
| :--- | :--- | :--- | :--- | :--- | ---: | :--- |
| [sample_10s.mp4](sample_10s.mp4) | MP4 | H.264 (`libx264`, `yuv420p`) | AAC 48 kHz 2ch (`eng`) | — | 200,924 | `+faststart` (`moov` before `mdat`) |
| [sample_10s_nofaststart.mp4](sample_10s_nofaststart.mp4) | MP4 | H.264 (`libx264`, `yuv420p`) | AAC 48 kHz 2ch (`eng`) | — | 200,924 | Default mux (`moov` after `mdat`) |
| [sample_10s_aac51.mp4](sample_10s_aac51.mp4) | MP4 | H.264 (`libx264`, `bt709`) | AAC 48 kHz 6ch (`eng`) | — | 257,606 | `+faststart`, 5.1 surround |
| [sample_10s.mkv](sample_10s.mkv) | MKV | HEVC (`libx265`, `yuv420p`) | AC-3 48 kHz 2ch (`eng`) | — | 266,575 | EBML > 256 KiB probe window |
| [sample_10s_h264_aac_srt.mkv](sample_10s_h264_aac_srt.mkv) | MKV | H.264 (`libx264`, `yuv420p`) | AAC 48 kHz 2ch (`eng`) | `subrip` (`eng`, `"English"`) | 199,974 | Most common MKV profile |
| [sample_10s_hevc10_aac51_multisub.mkv](sample_10s_hevc10_aac51_multisub.mkv) | MKV | HEVC 10-bit (`yuv420p10le`, `bt709`) | AAC 6ch (`eng`) + AAC 2ch (`ell`) | `subrip` (`eng`) + `ass` (`ell`) | 409,919 | Dual audio, multi-sub, > 256 KiB |
| [sample_10s.avi](sample_10s.avi) | AVI | MPEG-4 (`XVID`) | MP3 44.1 kHz 2ch | — | 304,990 | RIFF/AVI container |
| [sample_10s_ac3_51.avi](sample_10s_ac3_51.avi) | AVI | MPEG-4 (`XVID`) | AC-3 48 kHz 6ch | — | 703,656 | 5.1 AC-3 in AVI |
| [sample_10s.ts](sample_10s.ts) | MPEG-TS | H.264 (`libx264`, `yuv420p`) | AAC 48 kHz 2ch | — | 266,584 | 188-byte TS packets (PAT/PMT) |
| [sample_10s.eng.srt](sample_10s.eng.srt) | SRT | — | — | External sidecar (`eng`) | 117 | Sidecar matching `sample_10s.mp4` |

## Reproduction Commands

Run from this directory (`tests/samples/videos/`):

```sh
# MP4 (faststart): H.264 + AAC 2ch
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libx264 -pix_fmt yuv420p \
  -c:a aac -ar 48000 -ac 2 -metadata:s:a:0 language=eng \
  -movflags +faststart sample_10s.mp4

# MP4 (no faststart / tail moov): H.264 + AAC 2ch
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libx264 -pix_fmt yuv420p \
  -c:a aac -ar 48000 -ac 2 -metadata:s:a:0 language=eng \
  sample_10s_nofaststart.mp4

# MP4 (faststart, bt709): H.264 + AAC 5.1 (6ch)
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libx264 -pix_fmt yuv420p \
  -colorspace bt709 -color_primaries bt709 -color_trc bt709 \
  -c:a aac -ar 48000 -ac 6 -metadata:s:a:0 language=eng \
  -movflags +faststart sample_10s_aac51.mp4

# MKV: HEVC + AC-3 2ch
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libx265 -pix_fmt yuv420p \
  -c:a ac3 -ar 48000 -ac 2 -metadata:s:a:0 language=eng \
  sample_10s.mkv

# MKV: H.264 + AAC 2ch + embedded SRT
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -i sample_10s.eng.srt \
  -t 10 -map 0:v -map 1:a -map 2:s \
  -c:v libx264 -pix_fmt yuv420p \
  -c:a aac -ar 48000 -ac 2 -metadata:s:a:0 language=eng \
  -c:s srt -metadata:s:s:0 language=eng -metadata:s:s:0 title="English" \
  sample_10s_h264_aac_srt.mkv

# MKV: 10-bit HEVC (bt709) + dual AAC (6ch eng, 2ch ell) + SRT + ASS
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -f lavfi -i sine=frequency=880:duration=10 \
  -i sample_10s.eng.srt -i sample.ass \
  -t 10 -map 0:v -map 1:a -map 2:a -map 3:s -map 4:s \
  -c:v libx265 -pix_fmt yuv420p10le \
  -colorspace bt709 -color_primaries bt709 -color_trc bt709 \
  -c:a aac -ar 48000 -ac:a:0 6 -ac:a:1 2 \
  -metadata:s:a:0 language=eng -metadata:s:a:1 language=ell \
  -c:s:0 srt -metadata:s:s:0 language=eng \
  -c:s:1 ass -metadata:s:s:1 language=ell -metadata:s:s:1 title="Greek ASS" \
  sample_10s_hevc10_aac51_multisub.mkv

# AVI: XVID + MP3 2ch
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v mpeg4 -vtag XVID -q:v 5 \
  -c:a libmp3lame -ar 44100 -ac 2 \
  sample_10s.avi

# AVI: XVID + AC-3 5.1 (6ch)
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v mpeg4 -vtag XVID -q:v 5 \
  -c:a ac3 -ar 48000 -ac 6 \
  sample_10s_ac3_51.avi

# MPEG-TS: H.264 + AAC (188-byte stride)
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libx264 -pix_fmt yuv420p \
  -c:a aac -ar 48000 -ac 2 -f mpegts \
  sample_10s.ts
```
