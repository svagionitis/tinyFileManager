/// @file fuzz_nfo_parser.cpp
/// @brief libFuzzer harness for MediaCore NfoCodec XML parsing.
#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

#include "MediaEntities.h"
#include "NfoCodec.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if ((data == nullptr) || (size == 0U)) {
        return 0;
    }

    std::string xml{};
    xml.reserve(size);
    for (std::size_t i{0U}; i < size; ++i) {
        xml.push_back(static_cast<char>(data[i]));
    }
    const std::string_view view{xml};

    tfm::media::Movie movie{};
    static_cast<void>(tfm::media::NfoCodec::parseMovieNfo(view, movie));

    tfm::media::TvShow show{};
    static_cast<void>(tfm::media::NfoCodec::parseTvShowNfo(view, show));

    tfm::media::Episode ep{};
    static_cast<void>(tfm::media::NfoCodec::parseEpisodeNfo(view, ep));

    tfm::media::Artist artist{};
    static_cast<void>(tfm::media::NfoCodec::parseArtistNfo(view, artist));

    tfm::media::Album album{};
    static_cast<void>(tfm::media::NfoCodec::parseAlbumNfo(view, album));

    return 0;
}
