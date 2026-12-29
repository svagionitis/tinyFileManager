/// @file ArtworkDownloader.cpp
/// @brief Implementation of ArtworkDownloader ranking, naming templates, and atomic saving.
#include "ArtworkDownloader.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "IFileSystem.h"
#include "IHttpClient.h"
#include "IMediaDecoder.h"
#include "IScraper.h"
#include "MediaValueObjects.h"
#include "MediaEntities.h"
#include "MovieSetArtwork.h"
#include "ProcessPipe.h"
#include "RenamerEngine.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

namespace {

std::string joinFsPath(std::string_view dir, std::string_view rel) {
    std::string out{dir};
    if (!out.empty() && out.back() != '/' && out.back() != '\\') {
        out.push_back('/');
    }
    out.append(rel);
    return out;
}

std::string parentDirOf(std::string_view path) {
    const std::size_t slash{path.find_last_of("/\\")};
    if (slash == std::string_view::npos) {
        return {};
    }
    return std::string{path.substr(0U, slash)};
}

std::uint32_t parseQualityP(std::string_view q) noexcept {
    std::uint32_t acc{0U};
    for (char ch : q) {
        if (tfm::file::isAsciiDigit(ch)) {
            acc = (acc * 10U) + static_cast<std::uint32_t>(ch - '0');
            if (acc > 10000U) {
                return 10000U;
            }
        } else if (acc > 0U) {
            break;
        }
    }
    return acc;
}

std::uint64_t artworkScore(const ArtworkCandidate& c,
                           std::string_view prefLang,
                           const ArtworkQualityPolicy& policy,
                           bool useAspectBonus) noexcept {
    std::uint64_t score{0U};
    const bool isLangMatch{!prefLang.empty() && tfm::file::equalsIgnoreCase(c.language, prefLang)};
    const bool isTextless{c.language.empty()};
    const bool preferTextlessHere{
        policy.preferTextless &&
        (c.kind == tfm::media::ArtworkKind::Fanart ||
         c.kind == tfm::media::ArtworkKind::ExtraFanart ||
         c.kind == tfm::media::ArtworkKind::Thumb ||
         c.kind == tfm::media::ArtworkKind::ExtraThumbs)};

    if (preferTextlessHere && isTextless) {
        score += 1000000000ULL;
    } else if (isLangMatch) {
        score += 1000000000ULL;
    } else if (isTextless) {
        // Textless artwork ranks second after exact language match.
        score += 500000000ULL;
    }

    if (useAspectBonus) {
        const float targetAspect{
            (policy.targetAspectRatio > 0.0F) ? policy.targetAspectRatio
                                              : ArtworkDownloader::defaultAspectTarget(c.kind)};
        if (targetAspect > 0.0F && c.width > 0U && c.height > 0U) {
            const float ratio{static_cast<float>(c.width) / static_cast<float>(c.height)};
            const float relErr{std::fabs(ratio - targetAspect) / targetAspect};
            if (relErr <= 0.10F) {
                score += 250000000ULL;
            }
        }
    }

    const std::uint64_t pixels{
        static_cast<std::uint64_t>(c.width) * static_cast<std::uint64_t>(c.height)};
    const std::uint64_t cappedPixels{(pixels > 40000000ULL) ? 40000000ULL : pixels};
    score += cappedPixels * 4ULL;
    score += static_cast<std::uint64_t>(c.likes) * 1000ULL;

    if (c.providerId.has_value()) {
        const std::string_view pid{c.providerId->view()};
        if ((c.kind == tfm::media::ArtworkKind::ClearLogo ||
             c.kind == tfm::media::ArtworkKind::DiscArt ||
             c.kind == tfm::media::ArtworkKind::ClearArt ||
             c.kind == tfm::media::ArtworkKind::CharacterArt) &&
            pid == "fanart") {
            score += 2000000ULL;
        } else if (pid == "tmdb") {
            score += 1000000ULL;
        }
    }
    return score;
}

std::uint64_t trailerScore(const TrailerResult& t, std::string_view prefLang) noexcept {
    std::uint64_t score{0U};
    if (t.official) {
        score += 1000000ULL;
    }
    if (!prefLang.empty() && tfm::file::equalsIgnoreCase(t.language, prefLang)) {
        score += 500000ULL;
    }
    score += static_cast<std::uint64_t>(parseQualityP(t.quality)) * 100ULL;
    if (tfm::file::equalsIgnoreCase(t.site, "youtube")) {
        score += 50ULL;
    }
    return score;
}

ArtworkError resolveTargetPath(tfm::file::IFileSystem& fs,
                               std::string_view targetDir,
                               std::string_view tmpl,
                               std::string_view stem,
                               tfm::media::ArtworkKind kind,
                               std::string_view lang,
                               std::string_view ext,
                               ArtworkCollisionPolicy policy,
                               std::string& outFullPath) {
    std::string rel{};
    const ArtworkError rErr{ArtworkDownloader::renderName(tmpl, stem, kind, lang, ext, 0U, rel)};
    if (rErr != ArtworkError::Ok) {
        return rErr;
    }

    std::string full{joinFsPath(targetDir, rel)};
    if (!fs.exists(full)) {
        outFullPath = std::move(full);
        return ArtworkError::Ok;
    }

    if (policy == ArtworkCollisionPolicy::Overwrite) {
        outFullPath = std::move(full);
        return ArtworkError::Ok;
    }
    if (policy == ArtworkCollisionPolicy::SkipExisting) {
        return ArtworkError::AlreadyExists;
    }

    // AppendIndex: try `<stem>-1.<ext>` .. `<stem>-99.<ext>`.
    const std::size_t dot{rel.find_last_of('.')};
    const std::string base{(dot == std::string::npos) ? rel : rel.substr(0U, dot)};
    const std::string suffix{(dot == std::string::npos) ? std::string{} : rel.substr(dot)};
    for (std::uint32_t idx{1U}; idx <= 99U; ++idx) {
        const std::string candRel{base + "-" + std::to_string(idx) + suffix};
        const std::string candFull{joinFsPath(targetDir, candRel)};
        if (!fs.exists(candFull)) {
            outFullPath = candFull;
            return ArtworkError::Ok;
        }
    }
    return ArtworkError::AlreadyExists;
}

} // namespace

bool ArtworkDownloader::isSafeHttpUrl(std::string_view url) noexcept {
    if (url.size() < 10U || url.size() > 2048U) {
        return false;
    }
    if (url.front() == '-') {
        return false;
    }
    const bool isHttps{(url.size() > 8U) && tfm::file::equalsIgnoreCase(url.substr(0U, 8U), "https://")};
    const bool isHttp{(url.size() > 7U) && tfm::file::equalsIgnoreCase(url.substr(0U, 7U), "http://")};
    if (!isHttps && !isHttp) {
        return false;
    }
    for (char ch : url) {
        const std::uint8_t b{static_cast<std::uint8_t>(static_cast<unsigned char>(ch))};
        if (b <= 0x20U || b >= 0x7FU) {
            return false;
        }
    }
    return true;
}

std::string_view ArtworkDownloader::sniffImageExt(const std::uint8_t* data,
                                                  std::size_t len) noexcept {
    if (data == nullptr || len < 4U) {
        return {};
    }
    // JPEG: FF D8 FF
    if (data[0] == 0xFFU && data[1] == 0xD8U && data[2] == 0xFFU) {
        return "jpg";
    }
    // PNG: 89 50 4E 47 0D 0A 1A 0A
    if (len >= 8U && data[0] == 0x89U && data[1] == 0x50U && data[2] == 0x4EU &&
        data[3] == 0x47U && data[4] == 0x0DU && data[5] == 0x0AU &&
        data[6] == 0x1AU && data[7] == 0x0AU) {
        return "png";
    }
    // WebP: RIFF....WEBP
    if (len >= 12U && data[0] == 'R' && data[1] == 'I' && data[2] == 'F' && data[3] == 'F' &&
        data[8] == 'W' && data[9] == 'E' && data[10] == 'B' && data[11] == 'P') {
        return "webp";
    }
    return {};
}

std::string_view ArtworkDownloader::artworkKindSlug(tfm::media::ArtworkKind kind) noexcept {
    switch (kind) {
        case tfm::media::ArtworkKind::Poster:
            return "poster";
        case tfm::media::ArtworkKind::Fanart:
            return "fanart";
        case tfm::media::ArtworkKind::Banner:
            return "banner";
        case tfm::media::ArtworkKind::ClearLogo:
            return "clearlogo";
        case tfm::media::ArtworkKind::Thumb:
            return "thumb";
        case tfm::media::ArtworkKind::DiscArt:
            return "discart";
        case tfm::media::ArtworkKind::ClearArt:
            return "clearart";
        case tfm::media::ArtworkKind::KeyArt:
            return "keyart";
        case tfm::media::ArtworkKind::CharacterArt:
            return "characterart";
        case tfm::media::ArtworkKind::ExtraFanart:
            return "extrafanart";
        case tfm::media::ArtworkKind::ExtraThumbs:
            return "extrathumbs";
        case tfm::media::ArtworkKind::SeasonPoster:
            return "seasonposter";
        case tfm::media::ArtworkKind::SeasonFanart:
            return "seasonfanart";
        case tfm::media::ArtworkKind::SeasonBanner:
            return "seasonbanner";
        case tfm::media::ArtworkKind::SeasonThumb:
            return "seasonthumb";
    }
    return "poster";
}

bool ArtworkDownloader::parseArtworkKind(std::string_view slug,
                                         tfm::media::ArtworkKind& outKind) noexcept {
    if (tfm::file::equalsIgnoreCase(slug, "poster") || tfm::file::equalsIgnoreCase(slug, "cover")) {
        outKind = tfm::media::ArtworkKind::Poster;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "fanart") || tfm::file::equalsIgnoreCase(slug, "backdrop")) {
        outKind = tfm::media::ArtworkKind::Fanart;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "banner")) {
        outKind = tfm::media::ArtworkKind::Banner;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "clearlogo") || tfm::file::equalsIgnoreCase(slug, "logo")) {
        outKind = tfm::media::ArtworkKind::ClearLogo;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "thumb") || tfm::file::equalsIgnoreCase(slug, "landscape")) {
        outKind = tfm::media::ArtworkKind::Thumb;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "discart") || tfm::file::equalsIgnoreCase(slug, "cdart")) {
        outKind = tfm::media::ArtworkKind::DiscArt;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "clearart") ||
        tfm::file::equalsIgnoreCase(slug, "hdclearart") ||
        tfm::file::equalsIgnoreCase(slug, "art")) {
        outKind = tfm::media::ArtworkKind::ClearArt;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "keyart")) {
        outKind = tfm::media::ArtworkKind::KeyArt;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "characterart") ||
        tfm::file::equalsIgnoreCase(slug, "character")) {
        outKind = tfm::media::ArtworkKind::CharacterArt;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "extrafanart")) {
        outKind = tfm::media::ArtworkKind::ExtraFanart;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "extrathumbs")) {
        outKind = tfm::media::ArtworkKind::ExtraThumbs;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "seasonposter") ||
        tfm::file::equalsIgnoreCase(slug, "season-poster")) {
        outKind = tfm::media::ArtworkKind::SeasonPoster;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "seasonfanart") ||
        tfm::file::equalsIgnoreCase(slug, "season-fanart")) {
        outKind = tfm::media::ArtworkKind::SeasonFanart;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "seasonbanner") ||
        tfm::file::equalsIgnoreCase(slug, "season-banner")) {
        outKind = tfm::media::ArtworkKind::SeasonBanner;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "seasonthumb") ||
        tfm::file::equalsIgnoreCase(slug, "season-thumb")) {
        outKind = tfm::media::ArtworkKind::SeasonThumb;
        return true;
    }
    return false;
}

ArtworkError ArtworkDownloader::renderName(std::string_view tmpl,
                                           std::string_view stem,
                                           tfm::media::ArtworkKind kind,
                                           std::string_view lang,
                                           std::string_view ext,
                                           std::uint32_t index,
                                           std::string& outRelPath) {
    outRelPath.clear();
    if (tmpl.empty() || tmpl.size() > kMaxTemplateLen || ext.empty()) {
        return ArtworkError::InvalidTemplate;
    }

    std::string rendered{};
    rendered.reserve(tmpl.size() + 32U);
    std::size_t pos{0U};
    std::size_t tokenCount{0U};

    while (pos < tmpl.size()) {
        if (tmpl[pos] == '$' && (pos + 1U) < tmpl.size() && tmpl[pos + 1U] == '{') {
            if (tokenCount >= 16U) {
                return ArtworkError::InvalidTemplate;
            }
            const std::size_t close{tmpl.find('}', pos + 2U)};
            if (close == std::string_view::npos) {
                return ArtworkError::InvalidTemplate;
            }
            const std::string_view tok{tmpl.substr(pos + 2U, close - (pos + 2U))};
            ++tokenCount;

            if (tok == "stem") {
                rendered.append(stem.empty() ? std::string_view{"media"} : stem);
            } else if (tok == "kind") {
                rendered.append(artworkKindSlug(kind));
            } else if (tok == "lang") {
                rendered.append(lang);
            } else if (tok == "ext") {
                rendered.append(ext);
            } else if (tok == "index") {
                if (index > 0U) {
                    rendered.append(std::to_string(index));
                }
            } else {
                return ArtworkError::InvalidTemplate;
            }
            pos = close + 1U;
            continue;
        }
        if (tmpl[pos] == '\\') {
            return ArtworkError::InvalidTemplate;
        }
        rendered.push_back(tmpl[pos]);
        ++pos;
    }

    // Reject path traversal segments before sanitization.
    std::string built{};
    std::size_t segStart{0U};
    while (segStart < rendered.size()) {
        const std::size_t slash{rendered.find('/', segStart)};
        const std::size_t segEnd{(slash == std::string::npos) ? rendered.size() : slash};
        const std::string_view rawSeg{rendered.data() + segStart, segEnd - segStart};
        if (rawSeg.empty() || rawSeg == "." || rawSeg == "..") {
            return ArtworkError::InvalidTemplate;
        }
        const std::string safeSeg{tfm::file::RenamerEngine::sanitizeSegment(rawSeg)};
        if (safeSeg.empty()) {
            return ArtworkError::InvalidTemplate;
        }
        if (!built.empty()) {
            built.push_back('/');
        }
        built.append(safeSeg);
        if (slash == std::string::npos) {
            break;
        }
        segStart = slash + 1U;
    }

    const std::optional<tfm::file::RelativePath> validated{tfm::file::RelativePath::create(built)};
    if (!validated.has_value()) {
        return ArtworkError::InvalidTemplate;
    }
    outRelPath = validated->str();
    return ArtworkError::Ok;
}

std::string ArtworkDownloader::selectTemplate(const ArtworkNamingConfig& cfg,
                                              tfm::media::ArtworkKind kind,
                                              ScraperMediaKind mediaKind) {
    if (mediaKind == ScraperMediaKind::Album && kind == tfm::media::ArtworkKind::Poster) {
        return cfg.albumCoverTemplate;
    }
    const bool keepLayoutTemplate{
        (kind == tfm::media::ArtworkKind::ExtraFanart) ||
        (kind == tfm::media::ArtworkKind::ExtraThumbs) ||
        (kind == tfm::media::ArtworkKind::SeasonPoster) ||
        (kind == tfm::media::ArtworkKind::SeasonFanart) ||
        (kind == tfm::media::ArtworkKind::SeasonBanner) ||
        (kind == tfm::media::ArtworkKind::SeasonThumb)};
    if (cfg.useStemPrefix && !keepLayoutTemplate) {
        return "${stem}-${kind}.${ext}";
    }
    switch (kind) {
        case tfm::media::ArtworkKind::Poster:
            return cfg.posterTemplate;
        case tfm::media::ArtworkKind::Fanart:
            return cfg.fanartTemplate;
        case tfm::media::ArtworkKind::Banner:
            return cfg.bannerTemplate;
        case tfm::media::ArtworkKind::ClearLogo:
            return cfg.clearLogoTemplate;
        case tfm::media::ArtworkKind::Thumb:
            return cfg.thumbTemplate;
        case tfm::media::ArtworkKind::DiscArt:
            return cfg.discArtTemplate;
        case tfm::media::ArtworkKind::ClearArt:
            return cfg.clearArtTemplate;
        case tfm::media::ArtworkKind::KeyArt:
            return cfg.keyArtTemplate;
        case tfm::media::ArtworkKind::CharacterArt:
            return cfg.characterArtTemplate;
        case tfm::media::ArtworkKind::ExtraFanart:
            return cfg.extraFanartTemplate;
        case tfm::media::ArtworkKind::ExtraThumbs:
            return cfg.extraThumbsTemplate;
        case tfm::media::ArtworkKind::SeasonPoster:
            return cfg.seasonPosterTemplate;
        case tfm::media::ArtworkKind::SeasonFanart:
            return cfg.seasonFanartTemplate;
        case tfm::media::ArtworkKind::SeasonBanner:
            return cfg.seasonBannerTemplate;
        case tfm::media::ArtworkKind::SeasonThumb:
            return cfg.seasonThumbTemplate;
    }
    return cfg.posterTemplate;
}

float ArtworkDownloader::defaultAspectTarget(tfm::media::ArtworkKind kind) noexcept {
    switch (kind) {
        case tfm::media::ArtworkKind::Poster:
        case tfm::media::ArtworkKind::KeyArt:
        case tfm::media::ArtworkKind::SeasonPoster:
            return 0.667F;
        case tfm::media::ArtworkKind::Fanart:
        case tfm::media::ArtworkKind::ExtraFanart:
        case tfm::media::ArtworkKind::Thumb:
        case tfm::media::ArtworkKind::ExtraThumbs:
        case tfm::media::ArtworkKind::SeasonFanart:
        case tfm::media::ArtworkKind::SeasonThumb:
            return 1.778F;
        case tfm::media::ArtworkKind::Banner:
        case tfm::media::ArtworkKind::SeasonBanner:
            return 5.405F;
        case tfm::media::ArtworkKind::DiscArt:
            return 1.0F;
        case tfm::media::ArtworkKind::ClearLogo:
        case tfm::media::ArtworkKind::ClearArt:
        case tfm::media::ArtworkKind::CharacterArt:
            return 0.0F;
    }
    return 0.0F;
}

bool ArtworkDownloader::meetsQuality(const ArtworkCandidate& candidate,
                                     const ArtworkQualityPolicy& policy) noexcept {
    const bool hasBounds{policy.minWidth > 0U || policy.minHeight > 0U ||
                         policy.minAspectRatio > 0.0F || policy.maxAspectRatio > 0.0F};
    if (!hasBounds) {
        return true;
    }
    if (candidate.width == 0U || candidate.height == 0U) {
        return !policy.rejectUnknownDimensions;
    }
    if (policy.minWidth > 0U && candidate.width < policy.minWidth) {
        return false;
    }
    if (policy.minHeight > 0U && candidate.height < policy.minHeight) {
        return false;
    }
    const float ratio{static_cast<float>(candidate.width) / static_cast<float>(candidate.height)};
    if (policy.minAspectRatio > 0.0F && ratio < policy.minAspectRatio) {
        return false;
    }
    if (policy.maxAspectRatio > 0.0F && ratio > policy.maxAspectRatio) {
        return false;
    }
    return true;
}

void ArtworkDownloader::filterArtwork(std::vector<ArtworkCandidate>& candidates,
                                      const ArtworkQualityPolicy& policy) {
    candidates.erase(
        std::remove_if(candidates.begin(), candidates.end(),
                       [&policy](const ArtworkCandidate& c) { return !meetsQuality(c, policy); }),
        candidates.end());
}

void ArtworkDownloader::rankArtwork(std::vector<ArtworkCandidate>& candidates,
                                    LanguageCode preferredLang) {
    ArtworkQualityPolicy defaultPolicy{};
    defaultPolicy.preferTextless = false;
    const std::string_view lang{preferredLang.view()};
    std::stable_sort(candidates.begin(), candidates.end(),
                     [lang, &defaultPolicy](const ArtworkCandidate& a, const ArtworkCandidate& b) {
                         const std::uint64_t sa{artworkScore(a, lang, defaultPolicy, false)};
                         const std::uint64_t sb{artworkScore(b, lang, defaultPolicy, false)};
                         if (sa != sb) {
                             return sa > sb;
                         }
                         return a.url < b.url;
                     });
}

void ArtworkDownloader::rankArtwork(std::vector<ArtworkCandidate>& candidates,
                                    LanguageCode preferredLang,
                                    const ArtworkQualityPolicy& policy) {
    const std::string_view lang{preferredLang.view()};
    std::stable_sort(candidates.begin(), candidates.end(),
                     [lang, &policy](const ArtworkCandidate& a, const ArtworkCandidate& b) {
                         const std::uint64_t sa{artworkScore(a, lang, policy, true)};
                         const std::uint64_t sb{artworkScore(b, lang, policy, true)};
                         if (sa != sb) {
                             return sa > sb;
                         }
                         if (a.voteAverage != b.voteAverage) {
                             return a.voteAverage > b.voteAverage;
                         }
                         return a.url < b.url;
                     });
}

void ArtworkDownloader::rankTrailers(std::vector<TrailerResult>& trailers,
                                     LanguageCode preferredLang) {
    const std::string_view lang{preferredLang.view()};
    std::stable_sort(trailers.begin(), trailers.end(),
                     [lang](const TrailerResult& a, const TrailerResult& b) {
                         const std::uint64_t sa{trailerScore(a, lang)};
                         const std::uint64_t sb{trailerScore(b, lang)};
                         if (sa != sb) {
                             return sa > sb;
                         }
                         return a.name < b.name;
                     });
}

ScraperError ArtworkDownloader::aggregateArtwork(
    const std::vector<IArtworkScraper*>& providers,
    const tfm::media::ExternalId& extId,
    ScraperMediaKind kind,
    LanguageCode lang,
    std::vector<ArtworkCandidate>& outCandidates) {
    outCandidates.clear();
    std::set<std::string> seenUrls{};
    ScraperError lastErr{ScraperError::NotFound};
    bool anyOk{false};

    for (IArtworkScraper* prov : providers) {
        if (prov == nullptr) {
            continue;
        }
        std::vector<ArtworkCandidate> batch{};
        const ScraperError err{
            prov->fetchArtworkCandidates(extId, kind, ScrapeOptions::withLanguage(lang), batch)};
        if (err != ScraperError::Ok) {
            lastErr = err;
            continue;
        }
        anyOk = true;
        for (ArtworkCandidate& c : batch) {
            if (!isSafeHttpUrl(c.url)) {
                continue;
            }
            if (seenUrls.insert(c.url).second) {
                outCandidates.push_back(std::move(c));
            }
        }
    }

    if (!anyOk) {
        return lastErr;
    }
    rankArtwork(outCandidates, lang);
    return ScraperError::Ok;
}

ArtworkError ArtworkDownloader::downloadArtwork(IHttpClient& http,
                                                tfm::file::IFileSystem& fs,
                                                std::string_view targetDir,
                                                std::string_view stem,
                                                const ArtworkCandidate& candidate,
                                                ScraperMediaKind mediaKind,
                                                const ArtworkNamingConfig& cfg,
                                                ArtworkCollisionPolicy policy,
                                                std::string& outSavedPath) {
    outSavedPath.clear();
    if (!isSafeHttpUrl(candidate.url)) {
        return ArtworkError::InvalidUrl;
    }

    HttpRequest req{};
    req.url = candidate.url;
    req.maxBodyBytes = kMaxArtworkBytes;
    HttpResponse resp{};
    if (!http.get(req, resp) || resp.statusCode < 200U || resp.statusCode >= 300U) {
        return ArtworkError::NetworkError;
    }
    if (resp.body.empty() || resp.body.size() > kMaxArtworkBytes) {
        return ArtworkError::InvalidImage;
    }

    const std::uint8_t* const rawPtr{reinterpret_cast<const std::uint8_t*>(resp.body.data())};
    const std::string_view ext{sniffImageExt(rawPtr, resp.body.size())};
    if (ext.empty()) {
        return ArtworkError::InvalidImage;
    }

    const std::string tmpl{selectTemplate(cfg, candidate.kind, mediaKind)};
    std::string destPath{};
    const ArtworkError pErr{resolveTargetPath(
        fs, targetDir, tmpl, stem, candidate.kind, candidate.language, ext, policy, destPath)};
    if (pErr != ArtworkError::Ok) {
        return pErr;
    }

    const std::string parent{parentDirOf(destPath)};
    if (!parent.empty() && !fs.exists(parent)) {
        if (fs.createDirs(parent) != tfm::file::FileError::Ok) {
            return ArtworkError::IoError;
        }
    }

    std::vector<std::uint8_t> bytes{};
    bytes.reserve(resp.body.size());
    for (char ch : resp.body) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    if (fs.writeAtomic(destPath, bytes) != tfm::file::FileError::Ok) {
        return ArtworkError::IoError;
    }
    outSavedPath = std::move(destPath);
    return ArtworkError::Ok;
}

ArtworkError ArtworkDownloader::saveTrailerStrm(tfm::file::IFileSystem& fs,
                                                std::string_view targetDir,
                                                std::string_view stem,
                                                const TrailerResult& trailer,
                                                const ArtworkNamingConfig& cfg,
                                                ArtworkCollisionPolicy policy,
                                                std::string& outSavedPath) {
    outSavedPath.clear();
    if (!isSafeHttpUrl(trailer.url)) {
        return ArtworkError::InvalidUrl;
    }

    std::string destPath{};
    const ArtworkError pErr{resolveTargetPath(
        fs, targetDir, cfg.trailerTemplate, stem, tfm::media::ArtworkKind::Thumb,
        trailer.language, "strm", policy, destPath)};
    if (pErr != ArtworkError::Ok) {
        return pErr;
    }

    const std::string parent{parentDirOf(destPath)};
    if (!parent.empty() && !fs.exists(parent)) {
        if (fs.createDirs(parent) != tfm::file::FileError::Ok) {
            return ArtworkError::IoError;
        }
    }

    const std::string content{trailer.url + "\n"};
    std::vector<std::uint8_t> bytes{};
    bytes.reserve(content.size());
    for (char ch : content) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    if (fs.writeAtomic(destPath, bytes) != tfm::file::FileError::Ok) {
        return ArtworkError::IoError;
    }
    outSavedPath = std::move(destPath);
    return ArtworkError::Ok;
}

ArtworkError ArtworkDownloader::downloadTrailerDirect(IHttpClient& http,
                                                      tfm::file::IFileSystem& fs,
                                                      std::string_view targetDir,
                                                      std::string_view stem,
                                                      const TrailerResult& trailer,
                                                      const ArtworkNamingConfig& cfg,
                                                      ArtworkCollisionPolicy policy,
                                                      std::string& outSavedPath) {
    outSavedPath.clear();
    if (!isSafeHttpUrl(trailer.url)) {
        return ArtworkError::InvalidUrl;
    }

    HttpRequest req{};
    req.url = trailer.url;
    req.maxBodyBytes = kMaxTrailerBytes;
    HttpResponse resp{};
    if (!http.get(req, resp) || resp.statusCode < 200U || resp.statusCode >= 300U) {
        return ArtworkError::NetworkError;
    }
    if (resp.body.empty() || resp.body.size() > kMaxTrailerBytes) {
        return ArtworkError::InvalidImage;
    }

    std::string destPath{};
    const ArtworkError pErr{resolveTargetPath(
        fs, targetDir, cfg.trailerTemplate, stem, tfm::media::ArtworkKind::Thumb,
        trailer.language, "mp4", policy, destPath)};
    if (pErr != ArtworkError::Ok) {
        return pErr;
    }

    const std::string parent{parentDirOf(destPath)};
    if (!parent.empty() && !fs.exists(parent)) {
        if (fs.createDirs(parent) != tfm::file::FileError::Ok) {
            return ArtworkError::IoError;
        }
    }

    std::vector<std::uint8_t> bytes{};
    bytes.reserve(resp.body.size());
    for (char ch : resp.body) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    if (fs.writeAtomic(destPath, bytes) != tfm::file::FileError::Ok) {
        return ArtworkError::IoError;
    }
    outSavedPath = std::move(destPath);
    return ArtworkError::Ok;
}

ScraperError ArtworkDownloader::aggregateTrailers(
    const std::vector<ITrailerScraper*>& providers,
    const tfm::media::ExternalId& extId,
    ScraperMediaKind kind,
    LanguageCode lang,
    std::vector<TrailerResult>& outTrailers) {
    outTrailers.clear();
    std::set<std::string> seenUrls{};
    ScraperError lastErr{ScraperError::NotFound};
    bool anyOk{false};

    for (ITrailerScraper* prov : providers) {
        if (prov == nullptr) {
            continue;
        }
        std::vector<TrailerResult> batch{};
        const ScraperError err{
            prov->fetchTrailersForKind(extId, kind, ScrapeOptions::withLanguage(lang), batch)};
        if (err != ScraperError::Ok) {
            lastErr = err;
            continue;
        }
        anyOk = true;
        for (TrailerResult& tr : batch) {
            if (!isSafeHttpUrl(tr.url)) {
                continue;
            }
            if (seenUrls.insert(tr.url).second) {
                outTrailers.push_back(std::move(tr));
            }
        }
    }

    if (!anyOk) {
        return lastErr;
    }
    rankTrailers(outTrailers, lang);
    return ScraperError::Ok;
}

std::vector<std::string> ArtworkDownloader::buildYtDlpArgv(std::string_view exePath,
                                                           std::string_view url,
                                                           std::string_view outTmpPath,
                                                           const YtDlpOptions& opts) {
    std::uint32_t maxH{opts.maxHeight};
    if (maxH < 240U) {
        maxH = 240U;
    } else if (maxH > 2160U) {
        maxH = 2160U;
    }
    const std::string hStr{std::to_string(maxH)};
    const std::string fmtExpr{
        "bestvideo[height<=" + hStr + "][ext=mp4]+bestaudio[ext=m4a]/"
        "best[height<=" + hStr + "][ext=mp4]/best[ext=mp4]/best"};

    return {
        std::string{exePath},
        "--no-playlist",
        "--no-exec",
        "--no-warnings",
        "--restrict-filenames",
        "-f",
        fmtExpr,
        "--merge-output-format",
        "mp4",
        "-o",
        std::string{outTmpPath},
        "--",
        std::string{url}
    };
}

ArtworkError ArtworkDownloader::downloadTrailerYtDlp(tfm::file::IFileSystem& fs,
                                                     std::string_view targetDir,
                                                     std::string_view stem,
                                                     const TrailerResult& trailer,
                                                     const ArtworkNamingConfig& cfg,
                                                     ArtworkCollisionPolicy policy,
                                                     const YtDlpOptions& ytOpts,
                                                     const tfm::file::CancelToken& cancel,
                                                     std::string& outSavedPath) {
    outSavedPath.clear();
    if (!isSafeHttpUrl(trailer.url)) {
        return ArtworkError::InvalidUrl;
    }
    if (cancel.isCanceled()) {
        return ArtworkError::Canceled;
    }

    std::string destPath{};
    const ArtworkError pErr{resolveTargetPath(
        fs, targetDir, cfg.trailerTemplate, stem, tfm::media::ArtworkKind::Thumb,
        trailer.language, "mp4", policy, destPath)};
    if (pErr != ArtworkError::Ok) {
        return pErr;
    }

    std::string exePath{};
    const std::string_view candidateBin{
        ytOpts.binaryPath.empty() ? std::string_view{"yt-dlp"} : std::string_view{ytOpts.binaryPath}};
    if (!tfm::media::findExecutableInPath(candidateBin, exePath)) {
        return ArtworkError::ToolUnavailable;
    }

    const std::string parent{parentDirOf(destPath)};
    if (!parent.empty() && !fs.exists(parent)) {
        if (fs.createDirs(parent) != tfm::file::FileError::Ok) {
            return ArtworkError::IoError;
        }
    }

    const std::string tmpPath{destPath + ".tfm.part.mp4"};
    const std::vector<std::string> argv{buildYtDlpArgv(exePath, trailer.url, tmpPath, ytOpts)};
    tfm::media::ProcessPipeOpts pipeOpts{};
    pipeOpts.timeoutMs = ytOpts.timeoutMs;
    pipeOpts.maxStdoutBytes = 1024U * 1024U;
    pipeOpts.mergeStderr = true;

    std::vector<std::uint8_t> captured{};
    const tfm::media::DecodeError dErr{
        tfm::media::runProcessPipe(argv, pipeOpts, cancel, captured)};
    if (dErr == tfm::media::DecodeError::Canceled) {
        (void)fs.removeFile(tmpPath);
        return ArtworkError::Canceled;
    }
    if (dErr != tfm::media::DecodeError::Ok) {
        (void)fs.removeFile(tmpPath);
        return ArtworkError::NetworkError;
    }

    tfm::file::FileStat st{};
    if ((fs.stat(tmpPath, st) != tfm::file::FileError::Ok) || (st.sizeBytes == 0U) ||
        (st.sizeBytes > ytOpts.maxFileBytes)) {
        (void)fs.removeFile(tmpPath);
        return ArtworkError::IoError;
    }

    if (fs.renameFile(tmpPath, destPath) != tfm::file::FileError::Ok) {
        (void)fs.removeFile(tmpPath);
        return ArtworkError::IoError;
    }

    outSavedPath = std::move(destPath);
    return ArtworkError::Ok;
}

ArtworkError ArtworkDownloader::downloadSetArtwork(
    IHttpClient& http,
    tfm::file::IFileSystem& fs,
    std::string_view rootDir,
    const tfm::media::SetArtworkPolicy& policy,
    const tfm::media::MovieSet& set,
    const ArtworkCandidate& candidate,
    ArtworkCollisionPolicy collision) {
    if (!isSafeHttpUrl(candidate.url)) {
        return ArtworkError::InvalidUrl;
    }

    HttpRequest req{};
    req.url = candidate.url;
    HttpResponse resp{};
    if (!http.get(req, resp) || resp.statusCode < 200U || resp.statusCode >= 300U) {
        return ArtworkError::NetworkError;
    }
    if (resp.body.empty() || resp.body.size() > kMaxArtworkBytes) {
        return ArtworkError::InvalidImage;
    }

    const auto* bytes{reinterpret_cast<const std::uint8_t*>(resp.body.data())};
    const std::string_view ext{sniffImageExt(bytes, resp.body.size())};
    if (ext.empty()) {
        return ArtworkError::InvalidImage;
    }

    const std::string rel{
        tfm::media::MovieSetArtwork::resolvePath(policy, set, candidate.kind, ext)};
    if (rel.empty()) {
        return ArtworkError::InvalidTemplate;
    }

    std::string prefix{rootDir};
    while (!prefix.empty() && (prefix.back() == '/' || prefix.back() == '\\')) {
        prefix.pop_back();
    }
    const std::string full{prefix.empty() ? rel : (prefix + "/" + rel)};

    if (collision == ArtworkCollisionPolicy::SkipExisting && fs.exists(full)) {
        return ArtworkError::AlreadyExists;
    }

    const std::size_t slash{full.find_last_of('/')};
    if (slash != std::string::npos) {
        const std::string dir{full.substr(0U, slash)};
        if (!dir.empty()) {
            (void)fs.createDirs(dir);
        }
    }

    const std::vector<std::uint8_t> payload{bytes, bytes + resp.body.size()};
    if (fs.writeAtomic(full, payload) != tfm::file::FileError::Ok) {
        return ArtworkError::IoError;
    }
    return ArtworkError::Ok;
}

} // namespace tfm::scraper
