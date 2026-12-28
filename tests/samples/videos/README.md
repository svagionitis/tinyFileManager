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
| [sample_10s_tail_moov.mp4](sample_10s_tail_moov.mp4) | MP4 | H.264 (`libx264`, 220 kbps CBR) | AAC 48 kHz 2ch (`eng`) | — | 270,593 | Tail `moov`, `> 256 KiB` probe window |
| [sample_10s.mkv](sample_10s.mkv) | MKV | HEVC (`libx265`, `yuv420p`) | AC-3 48 kHz 2ch (`eng`) | — | 266,575 | EBML > 256 KiB probe window |
| [sample_10s_h264_aac_srt.mkv](sample_10s_h264_aac_srt.mkv) | MKV | H.264 (`libx264`, `yuv420p`) | AAC 48 kHz 2ch (`eng`) | `subrip` (`eng`, `"English"`) | 199,974 | Most common MKV profile |
| [sample_10s_hevc10_aac51_multisub.mkv](sample_10s_hevc10_aac51_multisub.mkv) | MKV | HEVC 10-bit (`yuv420p10le`, `bt709`) | AAC 6ch (`eng`) + AAC 2ch (`ell`) | `subrip` (`eng`) + `ass` (`ell`) | 409,919 | Dual audio, multi-sub, > 256 KiB |
| [sample_10s.avi](sample_10s.avi) | AVI | MPEG-4 (`XVID`) | MP3 44.1 kHz 2ch | — | 304,990 | RIFF/AVI container |
| [sample_10s_ac3_51.avi](sample_10s_ac3_51.avi) | AVI | MPEG-4 (`XVID`) | AC-3 48 kHz 6ch | — | 703,656 | 5.1 AC-3 in AVI (`0xFFFE`) |
| [sample_10s.ts](sample_10s.ts) | MPEG-TS | H.264 (`libx264`, `yuv420p`) | AAC 48 kHz 2ch | — | 266,584 | 188-byte TS packets (PAT/PMT) |
| [sample_10s.flv](sample_10s.flv) | FLV | H.264 (`libx264`, `yuv420p`) | AAC 44.1 kHz 2ch | — | 204,757 | AMF0 `onMetaData` |
| [sample_10s.wmv](sample_10s.wmv) | WMV / ASF | WMV2 (`150 kbps`) | WMAv2 44.1 kHz 2ch | — | 416,953 | ASF File & Stream Properties GUIDs |
| [sample_10s.flac](sample_10s.flac) | FLAC | — | FLAC 48 kHz 2ch | — | 169,899 | `STREAMINFO` + Vorbis metadata |
| [sample_10s.mp3](sample_10s.mp3) | MP3 | — | MP3 128 kbps 44.1 kHz 2ch | — | 160,995 | ID3v2.3 tags + MPEG1 L3 frame |
| [sample_10s.m2ts](sample_10s.m2ts) | M2TS | H.264 (`libx264`, `yuv420p`) | AC-3 48 kHz 2ch | — | 356,352 | 192-byte BDAV stride |
| [sample_10s_eac3.mkv](sample_10s_eac3.mkv) | MKV | HEVC (`libx265`, `yuv420p`) | E-AC-3 48 kHz 6ch (`eng`) | — | 587,090 | `A_EAC3` 5.1 surround, > 256 KiB |
| [sample_10s_av1_opus.mkv](sample_10s_av1_opus.mkv) | MKV | AV1 (`libsvtav1`, `yuv420p`) | Opus 48 kHz 2ch (`eng`) | — | 175,237 | `V_AV1` + `A_OPUS` |
| [sample_10s_mono.mp4](sample_10s_mono.mp4) | MP4 | H.264 (`libx264`, `yuv420p`) | AAC 48 kHz 1ch (`eng`) | — | 127,190 | `+faststart`, mono audio |
| [sample_10s_mov.mov](sample_10s_mov.mov) | MOV | H.264 (`libx264`, `yuv420p`) | AAC 48 kHz 2ch (`eng`) | — | 200,975 | QuickTime `qt  ` brand |
| [sample_10s_hdr10.mkv](sample_10s_hdr10.mkv) | MKV | HEVC 10-bit (`bt2020`, `smpte2084`) | AAC 48 kHz 2ch | — | 194,163 | HDR10 metadata |
| [sample_10s_hlg_3d.mkv](sample_10s_hlg_3d.mkv) | MKV | HEVC 10-bit (`arib-std-b67`, SBS 3D) | AAC 48 kHz 2ch | — | 188,014 | HLG + Stereo 3D SBS |
| [sample_2s_truehd_dts.mkv](sample_2s_truehd_dts.mkv) | MKV | H.264 (`libx264`, `yuv420p`) | TrueHD 2ch + DTS 2ch | — | 450,087 | `A_TRUEHD` + `A_DTS` (2 s to stay compact) |
| [sample_10s_minimal.iso](sample_10s_minimal.iso) | ISO 9660 | — | — | — | 34,816 | Minimal `CD001` at `0x8001` |
| [sample_10s.opus](sample_10s.opus) | Ogg/Opus | — | Opus 48 kHz 2ch | — | 134,803 | Vorbis comments for `AudioTagReader` |
| [sample_10s_cover.mp3](sample_10s_cover.mp3) | MP3 | — | MP3 128 kbps 44.1 kHz 2ch | — | 161,220 | ID3v2.4 + embedded PNG `APIC` |
| [sample_10s_letterbox.mp4](sample_10s_letterbox.mp4) | MP4 | H.264 (`320x240`, `320x136` active) | AAC 48 kHz 2ch | — | 193,197 | 2.35:1 letterbox for aspect tests |
| [sample_10s.eng.srt](sample_10s.eng.srt) | SRT | — | — | External sidecar (`eng`) | 117 | Sidecar matching `sample_10s.mp4` |
| [sample_10s.webm](sample_10s.webm) | WebM | VP8 (`libvpx`, `yuv420p`) | Opus 48 kHz 2ch | — | 245,518 | WebM EBML container |
| [sample_10s.h264](sample_10s.h264) | Raw H.264 | H.264 (`libx264`, Annex-B) | — | — | 34,521 | Raw elementary stream |
| [sample_10s_hevc_movtext.mp4](sample_10s_hevc_movtext.mp4) | MP4 | HEVC (`libx265`, `yuv420p`) | AAC 48 kHz 2ch (`eng`) | `mov_text` (`eng`) | 142,535 | `+faststart`, HEVC + embedded `mov_text` |
| [sample_10s_vp9.webm](sample_10s_vp9.webm) | WebM | VP9 (`libvpx-vp9`, `yuv420p`) | Opus 48 kHz 2ch | — | 190,277 | VP9 in WebM |
| [sample_10s_mpeg2.vob](sample_10s_mpeg2.vob) | VOB / MPEG-PS | MPEG-2 (`mpeg2video`, `25 fps`) | AC-3 48 kHz 2ch | — | 626,688 | DVD-style `.vob` stream |
| [sample_10s.ogg](sample_10s.ogg) | Ogg/Vorbis | — | Vorbis 48 kHz 2ch | — | 35,214 | Vorbis comments for `AudioTagReader` |
| [sample_10s.wav](sample_10s.wav) | WAV | — | PCM `s16le` 11.025 kHz 1ch | — | 220,578 | Matches `BuiltinWavDecoder` / audio FP rate |
| [sample_10s_alac.m4a](sample_10s_alac.m4a) | M4A | — | ALAC 48 kHz 2ch | — | 191,329 | Lossless ALAC in MP4 audio container |
| [sample_10s_attached_pic.mp4](sample_10s_attached_pic.mp4) | MP4 | H.264 (`libx264`) + MJPEG `attached_pic` | AAC 48 kHz 2ch (`eng`) | — | 153,974 | `+faststart`, embedded 64x64 JPEG cover |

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

# MP4 (tail moov > 256 KiB): H.264 220k CBR + AAC 2ch
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libx264 -b:v 220k -minrate 220k -maxrate 220k -bufsize 440k \
  -pix_fmt yuv420p -c:a aac -ar 48000 -ac 2 -metadata:s:a:0 language=eng \
  sample_10s_tail_moov.mp4

# FLV: H.264 + AAC (AMF0 onMetaData)
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libx264 -pix_fmt yuv420p \
  -c:a aac -ar 44100 -ac 2 -f flv \
  sample_10s.flv

# WMV / ASF: WMV2 + WMAv2
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v wmv2 -b:v 150k -c:a wmav2 -ar 44100 -ac 2 \
  sample_10s.wmv

# FLAC: 48 kHz stereo with metadata
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:a flac -ar 48000 -ac 2 \
  -metadata title="Sample Tone" -metadata artist="TFM" \
  sample_10s.flac

# MP3: 128 kbps 44.1 kHz stereo with ID3v2.3 tags
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:a libmp3lame -b:a 128k -ar 44100 -ac 2 -id3v2_version 3 \
  -metadata title="Sample Tone" -metadata artist="TFM" \
  sample_10s.mp3

# M2TS: H.264 + AC-3 (192-byte BDAV stride)
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libx264 -pix_fmt yuv420p \
  -c:a ac3 -ar 48000 -ac 2 -mpegts_m2ts_mode 1 -f mpegts \
  sample_10s.m2ts

# MKV: HEVC + E-AC-3 5.1 (6ch)
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libx265 -pix_fmt yuv420p \
  -c:a eac3 -ar 48000 -ac 6 -metadata:s:a:0 language=eng \
  sample_10s_eac3.mkv

# MKV: AV1 + Opus
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libsvtav1 -preset 10 -pix_fmt yuv420p \
  -c:a libopus -ar 48000 -ac 2 -metadata:s:a:0 language=eng \
  sample_10s_av1_opus.mkv

# MP4 (faststart): H.264 + AAC 1ch (mono)
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libx264 -pix_fmt yuv420p \
  -c:a aac -ar 48000 -ac 1 -metadata:s:a:0 language=eng \
  -movflags +faststart sample_10s_mono.mp4

# MOV (QuickTime): H.264 + AAC 2ch
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libx264 -pix_fmt yuv420p \
  -c:a aac -ar 48000 -ac 2 -metadata:s:a:0 language=eng \
  -movflags +faststart sample_10s_mov.mov

# MKV: HDR10 (HEVC 10-bit, bt2020/smpte2084)
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i "testsrc=duration=10:size=320x240:rate=10,setparams=color_primaries=bt2020:color_trc=smpte2084:colorspace=bt2020nc" \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libx265 -pix_fmt yuv420p10le \
  -color_primaries bt2020 -color_trc smpte2084 -colorspace bt2020nc \
  -x265-params "hdr-opt=1:repeat-headers=1:colorprim=bt2020:transfer=smpte2084:colormatrix=bt2020nc" \
  -c:a aac -ar 48000 -ac 2 sample_10s_hdr10.mkv

# MKV: HLG + Stereo 3D SBS
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i "testsrc=duration=10:size=320x240:rate=10,setparams=color_primaries=bt2020:color_trc=arib-std-b67:colorspace=bt2020nc" \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libx265 -pix_fmt yuv420p10le \
  -color_primaries bt2020 -color_trc arib-std-b67 -colorspace bt2020nc \
  -metadata:s:v:0 stereo_mode=left_right \
  -c:a aac -ar 48000 -ac 2 sample_10s_hlg_3d.mkv

# MKV (2 s): H.264 + TrueHD + DTS
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=2:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=2 \
  -f lavfi -i sine=frequency=880:duration=2 \
  -t 2 -map 0:v -map 1:a -map 2:a -c:v libx264 -pix_fmt yuv420p \
  -c:a:0 truehd -strict -2 -ar 48000 -ac 2 \
  -c:a:1 dca -strict -2 -ar 48000 -ac 2 sample_2s_truehd_dts.mkv

# Minimal ISO 9660 image (CD001 at 0x8001)
python -c "buf = bytearray(0x8800); buf[0x8000] = 1; buf[0x8001:0x8006] = b'CD001'; buf[0x8006] = 1; open('sample_10s_minimal.iso', 'wb').write(buf)"

# Opus: 48 kHz stereo with Vorbis comments
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:a libopus -ar 48000 -ac 2 \
  -metadata title="Sample Opus" -metadata artist="TFM" -metadata album="Fixtures" \
  sample_10s.opus

# MP3: ID3v2.4 with embedded 64x64 PNG cover art
ffmpeg -y -hide_banner -loglevel error -f lavfi -i color=c=blue:s=64x64 -frames:v 1 cover.png
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i sine=frequency=440:duration=10 -i cover.png \
  -map 0:a -map 1:v -t 10 -c:a libmp3lame -b:a 128k -ar 44100 -ac 2 \
  -c:v png -disposition:v:0 attached_pic -id3v2_version 4 \
  -metadata title="Cover Tone" -metadata artist="TFM" sample_10s_cover.mp3

# MP4: 2.35:1 letterbox inside 320x240
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i "testsrc=duration=10:size=320x136:rate=10,pad=320:240:0:52:black" \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libx264 -pix_fmt yuv420p \
  -c:a aac -ar 48000 -ac 2 -movflags +faststart sample_10s_letterbox.mp4

# WebM: VP8 + Opus 2ch
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libvpx -b:v 150k -pix_fmt yuv420p \
  -c:a libopus -b:a 64k -ar 48000 -ac 2 sample_10s.webm

# Raw H.264 Annex-B elementary stream
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -t 10 -c:v libx264 -pix_fmt yuv420p -f h264 sample_10s.h264

# MP4 (faststart): HEVC + AAC 2ch + embedded mov_text subtitle
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -i sample_10s.eng.srt \
  -t 10 -map 0:v -map 1:a -map 2:s \
  -c:v libx265 -pix_fmt yuv420p \
  -c:a aac -ar 48000 -ac 2 -metadata:s:a:0 language=eng \
  -c:s mov_text -metadata:s:s:0 language=eng \
  -movflags +faststart sample_10s_hevc_movtext.mp4

# WebM: VP9 + Opus 2ch
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v libvpx-vp9 -b:v 150k -pix_fmt yuv420p \
  -c:a libopus -b:a 64k -ar 48000 -ac 2 sample_10s_vp9.webm

# VOB / MPEG-PS: MPEG-2 + AC-3 2ch
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=25 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:v mpeg2video -b:v 300k -pix_fmt yuv420p \
  -c:a ac3 -b:a 128k -ar 48000 -ac 2 -f vob sample_10s_mpeg2.vob

# Ogg/Vorbis: 48 kHz stereo with Vorbis comments
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:a libvorbis -ar 48000 -ac 2 -q:a 3 \
  -metadata title="Sample Vorbis" -metadata artist="TFM" -metadata album="Fixtures" \
  sample_10s.ogg

# WAV: 11.025 kHz mono PCM s16le
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:a pcm_s16le -ar 11025 -ac 1 sample_10s.wav

# M4A: ALAC 48 kHz stereo
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i sine=frequency=440:duration=10 \
  -t 10 -c:a alac -ar 48000 -ac 2 \
  -metadata title="Sample ALAC" -metadata artist="TFM" -metadata album="Fixtures" \
  sample_10s_alac.m4a

# MP4 (faststart): H.264 + AAC 2ch + embedded 64x64 MJPEG attached_pic
ffmpeg -y -hide_banner -loglevel error -f lavfi -i color=c=blue:s=64x64 -frames:v 1 _tmp_cover.jpg
ffmpeg -y -hide_banner -loglevel error \
  -f lavfi -i testsrc=duration=10:size=320x240:rate=10 \
  -f lavfi -i sine=frequency=440:duration=10 \
  -i _tmp_cover.jpg \
  -map 0:v -map 1:a -map 2:v \
  -t 10 -c:v:0 libx264 -pix_fmt yuv420p \
  -c:a aac -ar 48000 -ac 2 -metadata:s:a:0 language=eng \
  -c:v:1 copy -disposition:v:1 attached_pic \
  -movflags +faststart sample_10s_attached_pic.mp4
rm -f _tmp_cover.jpg
```
