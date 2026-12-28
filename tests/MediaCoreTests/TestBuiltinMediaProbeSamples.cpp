/// @file TestBuiltinMediaProbeSamples.cpp
/// @brief Integration tests probing real ffmpeg-generated sample videos via LocalFileSystem.

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include "AudioTagReader.h"
#include "BuiltinMediaProbe.h"
#include "BuiltinWavDecoder.h"
#include "CancelToken.h"
#include "IMediaDecoder.h"
#include "IMediaProbe.h"
#include "LocalFileSystem.h"
#include "MediaEntities.h"

namespace {

#ifndef TFM_SAMPLE_VIDEOS_DIR
#error "TFM_SAMPLE_VIDEOS_DIR must be defined by CMakeLists.txt"
#endif

using tfm::media::BuiltinMediaProbe;
using tfm::media::ProbeError;
using tfm::media::TechInfo;

std::string samplePath(std::string_view fileName) {
    std::string path{TFM_SAMPLE_VIDEOS_DIR};
    path.push_back('/');
    path.append(fileName);
    return path;
}

TEST(BuiltinProbeSamples, ProbesFaststartAndTailMoovMp4Consistently) {
    tfm::file::LocalFileSystem fs{};
    BuiltinMediaProbe probe{};

    TechInfo fast{};
    TechInfo tail{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s.mp4"), fast), ProbeError::Ok);
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s_nofaststart.mp4"), tail), ProbeError::Ok);

    for (const TechInfo* info : {&fast, &tail}) {
        EXPECT_EQ(info->container, "mp4");
        EXPECT_EQ(info->width, 320U);
        EXPECT_EQ(info->height, 240U);
        EXPECT_GE(info->durationMs, 9500U);
        EXPECT_LE(info->durationMs, 10500U);
        EXPECT_EQ(info->videoCodec, "avc1");
        EXPECT_EQ(info->audioCodec, "mp4a");
        EXPECT_EQ(info->audioChannels, 2U);
        EXPECT_EQ(info->sampleRateHz, 48000U);
        EXPECT_NEAR(info->aspectRatio, 320.0 / 240.0, 0.01);
        ASSERT_EQ(info->audioStreams.size(), 1U);
        EXPECT_EQ(info->audioStreams[0U].language, "eng");
    }

    EXPECT_EQ(fast.durationMs, tail.durationMs);
    EXPECT_EQ(fast.width, tail.width);
    EXPECT_EQ(fast.height, tail.height);
}

TEST(BuiltinProbeSamples, ProbesRealHevcAc3Mkv) {
    tfm::file::LocalFileSystem fs{};
    BuiltinMediaProbe probe{};
    TechInfo info{};

    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s.mkv"), info), ProbeError::Ok);
    EXPECT_EQ(info.container, "mkv");
    EXPECT_EQ(info.width, 320U);
    EXPECT_EQ(info.height, 240U);
    EXPECT_GE(info.durationMs, 9500U);
    EXPECT_LE(info.durationMs, 10500U);
    EXPECT_EQ(info.videoCodec, "V_MPEGH/ISO/HEVC");
    EXPECT_EQ(info.audioCodec, "A_AC3");
    EXPECT_EQ(info.audioChannels, 2U);
    EXPECT_EQ(info.sampleRateHz, 48000U);
    EXPECT_NEAR(info.aspectRatio, 320.0 / 240.0, 0.01);
    ASSERT_EQ(info.audioStreams.size(), 1U);
    EXPECT_EQ(info.audioStreams[0U].language, "eng");
}

TEST(BuiltinProbeSamples, ProbesRealXvidMp3Avi) {
    tfm::file::LocalFileSystem fs{};
    BuiltinMediaProbe probe{};
    TechInfo info{};

    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s.avi"), info), ProbeError::Ok);
    EXPECT_EQ(info.container, "avi");
    EXPECT_EQ(info.width, 320U);
    EXPECT_EQ(info.height, 240U);
    EXPECT_GE(info.durationMs, 9500U);
    EXPECT_LE(info.durationMs, 10500U);
    EXPECT_EQ(info.videoCodec, "XVID");
    EXPECT_EQ(info.audioCodec, "mp3");
    EXPECT_EQ(info.audioChannels, 2U);
    EXPECT_EQ(info.sampleRateHz, 44100U);
    EXPECT_NEAR(info.frameRateFps, 10.0, 0.1);
}

TEST(BuiltinProbeSamples, ProbesRealMpegTsPatPmt) {
    tfm::file::LocalFileSystem fs{};
    BuiltinMediaProbe probe{};
    TechInfo info{};

    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s.ts"), info), ProbeError::Ok);
    EXPECT_EQ(info.container, "ts");
    EXPECT_EQ(info.videoCodec, "avc1");
    EXPECT_EQ(info.audioCodec, "aac");
    ASSERT_EQ(info.audioStreams.size(), 1U);
    EXPECT_EQ(info.audioStreams[0U].codec, "aac");
}

TEST(BuiltinProbeSamples, MissingFixtureFileReturnsIoError) {
    tfm::file::LocalFileSystem fs{};
    BuiltinMediaProbe probe{};
    TechInfo info{};

    EXPECT_EQ(probe.probe(fs, samplePath("does_not_exist.mp4"), info), ProbeError::IoError);
}

TEST(BuiltinProbeSamples, ProbesH264AacSrtMkv) {
    tfm::file::LocalFileSystem fs{};
    BuiltinMediaProbe probe{};
    TechInfo info{};

    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s_h264_aac_srt.mkv"), info), ProbeError::Ok);
    EXPECT_EQ(info.container, "mkv");
    EXPECT_EQ(info.width, 320U);
    EXPECT_EQ(info.height, 240U);
    EXPECT_GE(info.durationMs, 9500U);
    EXPECT_LE(info.durationMs, 10500U);
    EXPECT_EQ(info.videoCodec, "V_MPEG4/ISO/AVC");
    EXPECT_EQ(info.audioCodec, "A_AAC");
    EXPECT_EQ(info.audioChannels, 2U);
    EXPECT_EQ(info.sampleRateHz, 48000U);
    ASSERT_EQ(info.subtitleStreams.size(), 1U);
    EXPECT_EQ(info.subtitleStreams[0U].codec, "S_TEXT/UTF8");
    EXPECT_EQ(info.subtitleStreams[0U].language, "eng");
    EXPECT_EQ(info.subtitleStreams[0U].title, "English");
}

TEST(BuiltinProbeSamples, ProbesHevc10Aac51DualAudioMultiSubMkv) {
    tfm::file::LocalFileSystem fs{};
    BuiltinMediaProbe probe{};
    TechInfo info{};

    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s_hevc10_aac51_multisub.mkv"), info),
              ProbeError::Ok);
    EXPECT_EQ(info.container, "mkv");
    EXPECT_EQ(info.width, 320U);
    EXPECT_EQ(info.height, 240U);
    EXPECT_GE(info.durationMs, 9500U);
    EXPECT_LE(info.durationMs, 10500U);
    EXPECT_EQ(info.videoCodec, "V_MPEGH/ISO/HEVC");
    ASSERT_EQ(info.audioStreams.size(), 2U);
    EXPECT_EQ(info.audioStreams[0U].codec, "A_AAC");
    EXPECT_EQ(info.audioStreams[0U].channels, 6U);
    EXPECT_EQ(info.audioStreams[0U].language, "eng");
    EXPECT_EQ(info.audioStreams[1U].codec, "A_AAC");
    EXPECT_EQ(info.audioStreams[1U].channels, 2U);
    EXPECT_EQ(info.audioStreams[1U].language, "ell");
    ASSERT_EQ(info.subtitleStreams.size(), 2U);
    EXPECT_EQ(info.subtitleStreams[0U].codec, "S_TEXT/UTF8");
    EXPECT_EQ(info.subtitleStreams[0U].language, "eng");
    EXPECT_EQ(info.subtitleStreams[1U].codec, "S_TEXT/ASS");
    EXPECT_EQ(info.subtitleStreams[1U].language, "ell");
    EXPECT_EQ(info.subtitleStreams[1U].title, "Greek ASS");
}

TEST(BuiltinProbeSamples, ProbesAac51Mp4AndAc351AviAndSidecarSrt) {
    tfm::file::LocalFileSystem fs{};
    BuiltinMediaProbe probe{};

    TechInfo mp4{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s_aac51.mp4"), mp4), ProbeError::Ok);
    EXPECT_EQ(mp4.container, "mp4");
    EXPECT_EQ(mp4.width, 320U);
    EXPECT_EQ(mp4.height, 240U);
    EXPECT_EQ(mp4.videoCodec, "avc1");
    EXPECT_EQ(mp4.audioCodec, "mp4a");
    EXPECT_EQ(mp4.audioChannels, 6U);
    EXPECT_EQ(mp4.sampleRateHz, 48000U);

    TechInfo avi{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s_ac3_51.avi"), avi), ProbeError::Ok);
    EXPECT_EQ(avi.container, "avi");
    EXPECT_EQ(avi.width, 320U);
    EXPECT_EQ(avi.height, 240U);
    EXPECT_EQ(avi.videoCodec, "XVID");
    EXPECT_EQ(avi.audioCodec, "ac3");
    EXPECT_EQ(avi.audioChannels, 6U);
    EXPECT_EQ(avi.sampleRateHz, 48000U);

    tfm::file::FileStat st{};
    EXPECT_EQ(fs.stat(samplePath("sample_10s.eng.srt"), st), tfm::file::FileError::Ok);
    EXPECT_GT(st.sizeBytes, 0U);
}

TEST(BuiltinProbeSamples, ProbesTailMoovMp4LargerThanProbeWindow) {
    tfm::file::LocalFileSystem fs{};
    tfm::file::FileStat st{};
    ASSERT_EQ(fs.stat(samplePath("sample_10s_tail_moov.mp4"), st), tfm::file::FileError::Ok);
    ASSERT_GT(st.sizeBytes, BuiltinMediaProbe::kMaxProbeBytes);

    BuiltinMediaProbe probe{};
    TechInfo info{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s_tail_moov.mp4"), info), ProbeError::Ok);
    EXPECT_EQ(info.container, "mp4");
    EXPECT_EQ(info.width, 320U);
    EXPECT_EQ(info.height, 240U);
    EXPECT_GE(info.durationMs, 9500U);
    EXPECT_LE(info.durationMs, 10500U);
    EXPECT_EQ(info.videoCodec, "avc1");
    EXPECT_EQ(info.audioCodec, "mp4a");
    EXPECT_EQ(info.audioChannels, 2U);
    EXPECT_EQ(info.sampleRateHz, 48000U);
}

TEST(BuiltinProbeSamples, ProbesRealFlvWmvFlacAndMp3) {
    tfm::file::LocalFileSystem fs{};
    BuiltinMediaProbe probe{};

    TechInfo flv{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s.flv"), flv), ProbeError::Ok);
    EXPECT_EQ(flv.container, "flv");
    EXPECT_EQ(flv.width, 320U);
    EXPECT_EQ(flv.height, 240U);
    EXPECT_GE(flv.durationMs, 9500U);
    EXPECT_LE(flv.durationMs, 10500U);
    EXPECT_EQ(flv.videoCodec, "avc1");
    EXPECT_EQ(flv.audioCodec, "aac");

    TechInfo wmv{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s.wmv"), wmv), ProbeError::Ok);
    EXPECT_EQ(wmv.container, "wmv");
    EXPECT_EQ(wmv.width, 320U);
    EXPECT_EQ(wmv.height, 240U);
    EXPECT_GE(wmv.durationMs, 9500U);
    EXPECT_LE(wmv.durationMs, 10500U);
    EXPECT_EQ(wmv.videoCodec, "WMV2");

    TechInfo flac{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s.flac"), flac), ProbeError::Ok);
    EXPECT_EQ(flac.container, "flac");
    EXPECT_EQ(flac.audioCodec, "flac");
    EXPECT_EQ(flac.audioChannels, 2U);
    EXPECT_EQ(flac.sampleRateHz, 48000U);
    EXPECT_GE(flac.durationMs, 9500U);
    EXPECT_LE(flac.durationMs, 10500U);

    TechInfo mp3{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s.mp3"), mp3), ProbeError::Ok);
    EXPECT_EQ(mp3.container, "mp3");
    EXPECT_EQ(mp3.audioCodec, "mp3");
    EXPECT_EQ(mp3.bitrateKbps, 128U);
    EXPECT_EQ(mp3.audioChannels, 2U);
    EXPECT_EQ(mp3.sampleRateHz, 44100U);
}

TEST(BuiltinProbeSamples, ProbesRealM2tsEac3Av1OpusMonoAndMov) {
    tfm::file::LocalFileSystem fs{};
    BuiltinMediaProbe probe{};

    TechInfo m2ts{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s.m2ts"), m2ts), ProbeError::Ok);
    EXPECT_EQ(m2ts.container, "m2ts");
    EXPECT_EQ(m2ts.videoCodec, "avc1");
    ASSERT_EQ(m2ts.audioStreams.size(), 1U);

    TechInfo eac3{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s_eac3.mkv"), eac3), ProbeError::Ok);
    EXPECT_EQ(eac3.container, "mkv");
    EXPECT_EQ(eac3.width, 320U);
    EXPECT_EQ(eac3.height, 240U);
    EXPECT_GE(eac3.durationMs, 9500U);
    EXPECT_LE(eac3.durationMs, 10500U);
    EXPECT_EQ(eac3.videoCodec, "V_MPEGH/ISO/HEVC");
    EXPECT_EQ(eac3.audioCodec, "A_EAC3");
    EXPECT_EQ(eac3.audioChannels, 6U);
    EXPECT_EQ(eac3.sampleRateHz, 48000U);

    TechInfo av1{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s_av1_opus.mkv"), av1), ProbeError::Ok);
    EXPECT_EQ(av1.container, "mkv");
    EXPECT_EQ(av1.width, 320U);
    EXPECT_EQ(av1.height, 240U);
    EXPECT_GE(av1.durationMs, 9500U);
    EXPECT_LE(av1.durationMs, 10500U);
    EXPECT_EQ(av1.videoCodec, "V_AV1");
    EXPECT_EQ(av1.audioCodec, "A_OPUS");
    EXPECT_EQ(av1.audioChannels, 2U);
    EXPECT_EQ(av1.sampleRateHz, 48000U);

    TechInfo mono{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s_mono.mp4"), mono), ProbeError::Ok);
    EXPECT_EQ(mono.container, "mp4");
    EXPECT_EQ(mono.videoCodec, "avc1");
    EXPECT_EQ(mono.audioCodec, "mp4a");
    EXPECT_EQ(mono.audioChannels, 1U);
    EXPECT_EQ(mono.sampleRateHz, 48000U);

    TechInfo mov{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s_mov.mov"), mov), ProbeError::Ok);
    EXPECT_EQ(mov.container, "mp4");
    EXPECT_EQ(mov.width, 320U);
    EXPECT_EQ(mov.height, 240U);
    EXPECT_EQ(mov.videoCodec, "avc1");
    EXPECT_EQ(mov.audioCodec, "mp4a");
    EXPECT_EQ(mov.audioChannels, 2U);
    EXPECT_EQ(mov.sampleRateHz, 48000U);
}

TEST(BuiltinProbeSamples, ProbesHdr10Hlg3dTrueHdDtsIsoCoverMp3AndLetterbox) {
    tfm::file::LocalFileSystem fs{};
    BuiltinMediaProbe probe{};

    TechInfo hdr10{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s_hdr10.mkv"), hdr10), ProbeError::Ok);
    EXPECT_EQ(hdr10.container, "mkv");
    EXPECT_EQ(hdr10.hdrFormat, tfm::media::HdrFormat::Hdr10);
    EXPECT_EQ(hdr10.videoCodec, "V_MPEGH/ISO/HEVC");

    TechInfo hlg3d{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s_hlg_3d.mkv"), hlg3d), ProbeError::Ok);
    EXPECT_EQ(hlg3d.container, "mkv");
    EXPECT_EQ(hlg3d.hdrFormat, tfm::media::HdrFormat::Hlg);
    EXPECT_EQ(hlg3d.stereo3D, tfm::media::Stereo3DFormat::Sbs);

    TechInfo thd{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_2s_truehd_dts.mkv"), thd), ProbeError::Ok);
    EXPECT_EQ(thd.container, "mkv");
    ASSERT_EQ(thd.audioStreams.size(), 2U);
    EXPECT_EQ(thd.audioStreams[0U].codec, "A_TRUEHD");
    EXPECT_EQ(thd.audioStreams[1U].codec, "A_DTS");

    TechInfo iso{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s_minimal.iso"), iso), ProbeError::Ok);
    EXPECT_EQ(iso.container, "iso");
    EXPECT_EQ(iso.discFormat, tfm::media::DiscFormat::IsoImage);

    TechInfo coverMp3{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s_cover.mp3"), coverMp3), ProbeError::Ok);
    EXPECT_EQ(coverMp3.container, "mp3");
    EXPECT_EQ(coverMp3.bitrateKbps, 128U);
    EXPECT_EQ(coverMp3.sampleRateHz, 44100U);

    TechInfo lbox{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s_letterbox.mp4"), lbox), ProbeError::Ok);
    EXPECT_EQ(lbox.container, "mp4");
    EXPECT_EQ(lbox.width, 320U);
    EXPECT_EQ(lbox.height, 240U);

    tfm::file::FileStat st{};
    EXPECT_EQ(fs.stat(samplePath("sample_10s.opus"), st), tfm::file::FileError::Ok);
    EXPECT_GT(st.sizeBytes, 0U);
}

TEST(BuiltinProbeSamples, ProbesWebmMovTextAttachedPicAndNewAudioVideoFixtures) {
    tfm::file::LocalFileSystem fs{};
    BuiltinMediaProbe probe{};

    // WebM (VP8 + Opus 2ch)
    TechInfo webmVp8{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s.webm"), webmVp8), ProbeError::Ok);
    EXPECT_EQ(webmVp8.container, "mkv");
    EXPECT_EQ(webmVp8.width, 320U);
    EXPECT_EQ(webmVp8.height, 240U);
    EXPECT_EQ(webmVp8.videoCodec, "V_VP8");
    ASSERT_EQ(webmVp8.audioStreams.size(), 1U);
    EXPECT_EQ(webmVp8.audioStreams[0U].codec, "A_OPUS");
    EXPECT_EQ(webmVp8.audioStreams[0U].channels, 2U);

    // WebM (VP9 + Opus 2ch)
    TechInfo webmVp9{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s_vp9.webm"), webmVp9), ProbeError::Ok);
    EXPECT_EQ(webmVp9.container, "mkv");
    EXPECT_EQ(webmVp9.width, 320U);
    EXPECT_EQ(webmVp9.height, 240U);
    EXPECT_EQ(webmVp9.videoCodec, "V_VP9");
    ASSERT_EQ(webmVp9.audioStreams.size(), 1U);
    EXPECT_EQ(webmVp9.audioStreams[0U].codec, "A_OPUS");
    EXPECT_EQ(webmVp9.audioStreams[0U].channels, 2U);

    // MP4 (HEVC + AAC 2ch + embedded mov_text subtitle)
    TechInfo movText{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s_hevc_movtext.mp4"), movText),
              ProbeError::Ok);
    EXPECT_EQ(movText.container, "mp4");
    EXPECT_EQ(movText.width, 320U);
    EXPECT_EQ(movText.height, 240U);
    EXPECT_EQ(movText.audioChannels, 2U);
    EXPECT_EQ(movText.sampleRateHz, 48000U);

    // MP4 (H.264 + AAC 2ch + embedded MJPEG attached_pic)
    TechInfo attached{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s_attached_pic.mp4"), attached),
              ProbeError::Ok);
    EXPECT_EQ(attached.container, "mp4");
    EXPECT_EQ(attached.width, 320U);
    EXPECT_EQ(attached.height, 240U);
    EXPECT_EQ(attached.audioChannels, 2U);

    // M4A (ALAC 48 kHz 2ch)
    TechInfo alac{};
    ASSERT_EQ(probe.probe(fs, samplePath("sample_10s_alac.m4a"), alac), ProbeError::Ok);
    EXPECT_EQ(alac.container, "mp4");
    EXPECT_EQ(alac.audioChannels, 2U);
    EXPECT_EQ(alac.sampleRateHz, 48000U);

    // Ogg/Vorbis metadata via AudioTagReader
    tfm::media::AudioTags oggTags{};
    ASSERT_TRUE(tfm::media::AudioTagReader::readTags(fs, samplePath("sample_10s.ogg"), oggTags));
    EXPECT_EQ(oggTags.title, "Sample Vorbis");
    EXPECT_EQ(oggTags.artist, "TFM");
    EXPECT_EQ(oggTags.album, "Fixtures");

    // WAV PCM 11.025 kHz mono via BuiltinWavDecoder
    ASSERT_TRUE(tfm::media::BuiltinWavDecoder::probeWav(fs, samplePath("sample_10s.wav")));
    tfm::file::CancelToken cancel{};
    tfm::media::AudioPcmBuffer pcm{};
    ASSERT_EQ(tfm::media::BuiltinWavDecoder::decodeAudioPcm(
                  fs, samplePath("sample_10s.wav"), 10U, cancel, pcm),
              tfm::media::DecodeError::Ok);
    EXPECT_EQ(pcm.sampleRateHz, 11025U);
    EXPECT_GT(pcm.samples.size(), 100000U);

    // Raw H.264 Annex-B and MPEG-2 VOB fixture presence / non-empty checks
    tfm::file::FileStat h264Stat{};
    EXPECT_EQ(fs.stat(samplePath("sample_10s.h264"), h264Stat), tfm::file::FileError::Ok);
    EXPECT_GT(h264Stat.sizeBytes, 0U);

    tfm::file::FileStat vobStat{};
    EXPECT_EQ(fs.stat(samplePath("sample_10s_mpeg2.vob"), vobStat), tfm::file::FileError::Ok);
    EXPECT_GT(vobStat.sizeBytes, 0U);
}

} // namespace
