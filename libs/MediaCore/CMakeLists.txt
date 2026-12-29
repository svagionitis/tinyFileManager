add_library(MediaCore STATIC
    BuiltinMediaProbe.h
    BuiltinMediaProbeHelpers.h
    BuiltinMediaProbe.cpp
    BuiltinMediaProbeMp4.cpp
    BuiltinMediaProbeMkv.cpp
    BuiltinMediaProbeContainers.cpp
    DiscProbeHelper.h
    DiscProbeHelper.cpp
    EpisodeOrdering.h
    EpisodeOrdering.cpp
    FieldProvenance.h
    FieldProvenance.cpp
    NativeFfmpegProbe.h
    NativeFfmpegProbe.cpp
    ExternalFfmpegProbe.h
    ExternalFfmpegProbe.cpp
    NativeGStreamerProbe.h
    NativeGStreamerProbe.cpp
    ExternalGStreamerProbe.h
    ExternalGStreamerProbe.cpp
    CompositeMediaProbe.h
    CompositeMediaProbe.cpp
    AspectRatioDetector.h
    AspectRatioDetector.cpp
    StillFrameGrabber.h
    StillFrameGrabber.cpp
    BuiltinWavDecoder.h
    BuiltinWavDecoder.cpp
    BulkMetadataEditor.h
    BulkMetadataEditor.cpp
    BatchMediaRunner.h
    BatchMediaRunner.cpp
    CatalogExporter.h
    CatalogExporter.cpp
    BackupRotator.h
    BackupRotator.cpp
    AppConfig.h
    AppConfig.cpp
    AudioTagReader.h
    AudioTagReader.cpp
    ConfigJson.h
    ConfigJson.cpp
    ModuleConfigs.h
    ModuleConfigs.cpp
    CatalogSnapshotCodec.h
    CatalogSnapshotCodec.cpp
    ExternalFfmpegDecoder.h
    ExternalFfmpegDecoder.cpp
    ExternalGStreamerDecoder.h
    ExternalGStreamerDecoder.cpp
    ExternalWhisperGenerator.h
    ExternalWhisperGenerator.cpp
    ICatalogStore.h
    HttpApiRouter.h
    HttpApiRouter.cpp
    BoundedApiJobQueue.h
    BoundedApiJobQueue.cpp
    HttpApiServer.h
    HttpApiServer.cpp
    IMediaDecoder.h
    IMediaProbe.h
    ISubtitleGenerator.h
    MediaBadgeFormatter.h
    MediaBadgeFormatter.cpp
    MediaInfoFormatter.h
    MediaInfoFormatter.cpp
    MediaInspectorBuilder.h
    MediaInspectorBuilder.cpp
    MediaDuplicateFinder.h
    MediaDuplicateFinder.cpp
    MediaFilter.h
    MediaFilter.cpp
    MediaEntities.h
    MediaFingerprinter.h
    MediaFingerprinter.cpp
    MediaLibraryIndexer.h
    MediaLibraryIndexer.cpp
    LibraryWorkspace.h
    LibraryWorkspace.cpp
    MediaScanSettings.h
    MediaScanSettings.cpp
    DataSourceRegistry.h
    DataSourceRegistry.cpp
    MediaValueObjects.h
    MediaValueObjects.cpp
    MemoryCatalogStore.h
    MemoryCatalogStore.cpp
    MissingEpisodeDetector.h
    MissingEpisodeDetector.cpp
    MissingSetMovieDetector.h
    MissingSetMovieDetector.cpp
    MovieSetArtwork.h
    MovieSetArtwork.cpp
    MovieSetGrouper.h
    MovieSetGrouper.cpp
    NativeFfmpegDecoder.h
    NativeFfmpegDecoder.cpp
    NativeGStreamerDecoder.h
    NativeGStreamerDecoder.cpp
    NativeWhisperGenerator.h
    NativeWhisperGenerator.cpp
    NfoCodec.h
    NfoCodecHelpers.h
    NfoCodec.cpp
    NfoCodecTv.cpp
    NfoCodecMusic.cpp
    NfoNamingPolicy.h
    NfoNamingPolicy.cpp
    PerceptualHash.h
    PerceptualHash.cpp
    ProcessPipe.h
    ProcessPipe.cpp
    PostProcessRunner.h
    PostProcessRunner.cpp
    SqliteCatalogStore.h
    SqliteCatalogHelpers.h
    SqliteCatalogStore.cpp
    SqliteCatalogStoreMedia.cpp
    SqliteCatalogStoreMusic.cpp
    SqliteCatalogStoreScan.cpp
    SrtCodec.h
    SrtCodec.cpp
    UiViewPrefs.h
    UiViewPrefs.cpp
    XmlLite.h
    XmlLite.cpp
)

target_include_directories(MediaCore PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(MediaCore PUBLIC
    FileCore
)

if(TFM_HAS_SQLITE3)
    target_link_libraries(MediaCore PRIVATE tfm_sqlite3)
    target_compile_definitions(MediaCore PUBLIC TFM_HAS_SQLITE3=1)
endif()

if(WIN32)
    target_link_libraries(MediaCore PRIVATE ws2_32)
endif()

if(TFM_ENABLE_FFMPEG)
    target_link_libraries(MediaCore PRIVATE TFM::FFmpeg)
    target_compile_definitions(MediaCore PUBLIC TFM_HAS_FFMPEG=1)
endif()

if(TFM_ENABLE_GSTREAMER)
    target_link_libraries(MediaCore PRIVATE TFM::GStreamer)
    target_compile_definitions(MediaCore PUBLIC TFM_HAS_GSTREAMER=1)
endif()

if(TFM_ENABLE_WHISPER)
    target_link_libraries(MediaCore PRIVATE TFM::Whisper)
    target_compile_definitions(MediaCore PUBLIC TFM_HAS_WHISPER=1)
endif()

apply_compiler_flags(MediaCore)
enforce_zero_qt(MediaCore)
