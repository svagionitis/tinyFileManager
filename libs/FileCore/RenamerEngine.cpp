/// @file RenamerEngine.cpp
/// @brief Implementation of safe token-based RenamerEngine with dry-run preview and rollback.
#include "RenamerEngine.h"

#include <cstddef>
#include <cstdint>

#include <array>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "RenameJournal.h"
#include "FileClassifier.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "IFileSystem.h"
#include "RenamerRenderer.h"

namespace tfm::file {

namespace {

bool isWindowsReserved(std::string_view name) noexcept {
    static constexpr std::array<std::string_view, 22U> kReserved{
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"
    };

    // Windows treats reserved names with extensions (e.g. "CON.txt") as reserved too.
    const std::size_t dot{name.find('.')};
    const std::string_view base{(dot == std::string_view::npos) ? name : name.substr(0U, dot)};
    for (std::string_view res : kReserved) {
        if (equalsIgnoreCase(base, res)) {
            return true;
        }
    }
    return false;
}

std::string formatZeroPadded(std::uint16_t value, std::size_t width) {
    std::string num{std::to_string(value)};
    if (num.size() < width) {
        num.insert(0U, width - num.size(), '0');
    }
    return num;
}

std::string toLowerKey(std::string_view path) {
    std::string out{};
    out.reserve(path.size());
    for (char ch : path) {
        out.push_back(toLowerAscii((ch == '\\') ? '/' : ch));
    }
    return out;
}

std::string joinPath(std::string_view root, std::string_view rel) {
    if (rel.empty()) {
        return std::string{root};
    }
    std::string out{root};
    if (!out.empty() && out.back() != '/' && out.back() != '\\') {
        out.push_back('/');
    }
    out.append(rel);
    return out;
}

std::string parentOf(std::string_view path) {
    const std::size_t slash{path.find_last_of("/\\")};
    if (slash == std::string_view::npos) {
        return std::string{};
    }
    return std::string{path.substr(0U, slash)};
}

std::string resolveSidecarName(std::string_view oldPrimaryStem,
                               std::string_view newPrimaryStem,
                               std::string_view sidecarFileName) {
    const std::string_view sideStem{FileClassifier::stemOf(sidecarFileName)};
    const std::string_view sideExt{FileClassifier::extensionOf(sidecarFileName)};

    std::string outName{};
    if (equalsIgnoreCase(sideStem, oldPrimaryStem)) {
        outName = std::string{newPrimaryStem};
    } else if (sideStem.size() > oldPrimaryStem.size() &&
               equalsIgnoreCase(sideStem.substr(0U, oldPrimaryStem.size()), oldPrimaryStem)) {
        const char sep{sideStem[oldPrimaryStem.size()]};
        if (sep == '.' || sep == '-' || sep == '_') {
            outName = std::string{newPrimaryStem};
            outName.append(sideStem.substr(oldPrimaryStem.size()));
        } else {
            outName = std::string{sideStem};
        }
    } else {
        // Folder-level sidecars such as movie.nfo or poster.jpg keep their standard name.
        outName = std::string{sideStem};
    }

    if (!sideExt.empty()) {
        outName.push_back('.');
        outName.append(sideExt);
    }
    return outName;
}

} // namespace

std::string RenamerEngine::sanitizeSegment(std::string_view raw) {
    std::string out{};
    out.reserve(raw.size());

    for (char ch : raw) {
        const std::uint8_t byte{static_cast<std::uint8_t>(ch)};
        if (byte < 0x20U) {
            continue;
        }
        if (ch == '<' || ch == '>' || ch == ':' || ch == '"' ||
            ch == '/' || ch == '\\' || ch == '|' || ch == '?' || ch == '*') {
            out.push_back('_');
            continue;
        }
        out.push_back(ch);
    }

    // Trim trailing spaces and dots (disallowed on Windows filesystems).
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) {
        out.pop_back();
    }
    while (!out.empty() && out.front() == ' ') {
        out.erase(out.begin());
    }

    if (!out.empty() && isWindowsReserved(out)) {
        out.push_back('_');
    }
    return out;
}

bool isZeroRating(std::string_view text) noexcept {
    if (text.empty()) {
        return true;
    }
    bool sawDigit{false};
    for (const char ch : text) {
        if (ch == '0' || ch == '.') {
            if (ch == '0') {
                sawDigit = true;
            }
            continue;
        }
        return false;
    }
    return sawDigit;
}

bool resolveToken(const RenameMetadata& meta,
                  std::string_view ext,
                  std::string_view token,
                  std::string& outValue) {
    outValue.clear();
    if (token == "title") {
        outValue.assign(meta.title);
    } else if (token == "showTitle") {
        outValue.assign(meta.showTitle.empty() ? meta.title : meta.showTitle);
    } else if (token == "episodeTitle") {
        outValue.assign(meta.episodeTitle);
    } else if (token == "artist") {
        outValue.assign(meta.artist);
    } else if (token == "album") {
        outValue.assign(meta.album);
    } else if (token == "originalTitle") {
        outValue.assign(meta.originalTitle);
    } else if (token == "sortTitle") {
        outValue.assign(meta.sortTitle.empty() ? meta.title : meta.sortTitle);
    } else if (token == "movieSet") {
        outValue.assign(meta.movieSet);
    } else if (token == "edition") {
        outValue.assign(meta.edition);
    } else if (token == "mediaSource") {
        outValue.assign(meta.mediaSource);
    } else if (token == "imdb") {
        outValue.assign(meta.imdb);
    } else if (token == "tmdb") {
        outValue.assign(meta.tmdb);
    } else if (token == "certification") {
        outValue.assign(meta.certification);
    } else if (token == "rating") {
        outValue.assign(meta.rating);
    } else if (token == "year") {
        if (meta.year > 0U) {
            outValue = std::to_string(meta.year);
        }
    } else if (token == "season") {
        outValue = std::to_string(meta.season);
    } else if ((token == "season:02") || (token == "season02")) {
        outValue = formatZeroPadded(meta.season, 2U);
    } else if (token == "episode") {
        outValue = std::to_string(meta.episode);
    } else if ((token == "episode:02") || (token == "episode02")) {
        outValue = formatZeroPadded(meta.episode, 2U);
    } else if (token == "track") {
        outValue = std::to_string(meta.track);
    } else if ((token == "track:02") || (token == "track02")) {
        outValue = formatZeroPadded(meta.track, 2U);
    } else if (token == "disc") {
        outValue = std::to_string(meta.disc);
    } else if (token == "disc:02") {
        outValue = formatZeroPadded(meta.disc, 2U);
    } else if (token == "resolution") {
        outValue.assign(meta.resolution);
    } else if (token == "codec") {
        outValue.assign(meta.codec);
    } else if (token == "hdr") {
        outValue.assign(meta.hdr);
    } else if (token == "bitdepth") {
        outValue.assign(meta.bitDepth);
    } else if (token == "audiocodec") {
        outValue.assign(meta.audioCodec);
    } else if (token == "audiochannels") {
        outValue.assign(meta.audioChannels);
    } else if (token == "audiolangs") {
        outValue.assign(meta.audioLangs);
    } else if (token == "sublangs") {
        outValue.assign(meta.subLangs);
    } else if (token == "ext") {
        outValue.assign(ext);
    } else {
        return false;
    }
    return true;
}

bool isTokenTruthy(const RenameMetadata& meta,
                   std::string_view ext,
                   std::string_view rawToken,
                   bool& outValid) {
    bool negate{false};
    std::string_view token{rawToken};
    if (!token.empty() && (token.front() == '!')) {
        negate = true;
        token.remove_prefix(1U);
    }
    if (token.empty()) {
        outValid = false;
        return false;
    }

    bool truthy{false};
    if (token == "year") {
        truthy = (meta.year > 0U);
    } else if (token == "season") {
        truthy = (meta.season > 0U);
    } else if (token == "episode") {
        truthy = (meta.episode > 0U);
    } else if (token == "track") {
        truthy = (meta.track > 0U);
    } else if (token == "disc") {
        truthy = (meta.disc > 0U);
    } else if (token == "rating") {
        truthy = !isZeroRating(meta.rating);
    } else {
        std::string resolved{};
        if (!resolveToken(meta, ext, token, resolved)) {
            outValid = false;
            return false;
        }
        truthy = !resolved.empty();
    }

    outValid = true;
    return negate ? !truthy : truthy;
}

struct BranchBounds final {
    std::size_t elseStart{std::string_view::npos};
    std::size_t elseEnd{std::string_view::npos};
    std::size_t endStart{std::string_view::npos};
    std::size_t endAfter{std::string_view::npos};
};

bool findBranchDelims(std::string_view tmpl, std::size_t bodyStart, BranchBounds& out) {
    std::size_t pos{bodyStart};
    std::size_t nesting{0U};

    while (pos < tmpl.size()) {
        if ((tmpl[pos] == '$') && ((pos + 1U) < tmpl.size()) && (tmpl[pos + 1U] == '{')) {
            const std::size_t close{tmpl.find('}', pos + 2U)};
            if (close == std::string_view::npos) {
                return false;
            }
            const std::string_view expr{tmpl.substr(pos + 2U, close - (pos + 2U))};
            if (expr.rfind("if ", 0U) == 0U) {
                ++nesting;
            } else if (expr == "else") {
                if (nesting == 0U) {
                    if (out.elseStart != std::string_view::npos) {
                        return false;
                    }
                    out.elseStart = pos;
                    out.elseEnd = close + 1U;
                }
            } else if (expr == "end") {
                if (nesting == 0U) {
                    out.endStart = pos;
                    out.endAfter = close + 1U;
                    return true;
                }
                --nesting;
            }
            pos = close + 1U;
            continue;
        }
        ++pos;
    }
    return false;
}

RenameError evalRange(std::string_view tmpl,
                      const RenameMetadata& meta,
                      std::string_view ext,
                      std::size_t depth,
                      std::size_t& tokenCount,
                      std::string& outRendered) {
    if (depth > RenamerEngine::kMaxIfDepth) {
        return RenameError::InvalidTemplate;
    }

    std::size_t pos{0U};
    while (pos < tmpl.size()) {
        if ((tmpl[pos] == '$') && ((pos + 1U) < tmpl.size()) && (tmpl[pos + 1U] == '{')) {
            if (tokenCount >= RenamerEngine::kMaxTokenCount) {
                return RenameError::InvalidTemplate;
            }
            const std::size_t close{tmpl.find('}', pos + 2U)};
            if (close == std::string_view::npos) {
                return RenameError::InvalidTemplate;
            }

            const std::string_view expr{tmpl.substr(pos + 2U, close - (pos + 2U))};
            ++tokenCount;

            if ((expr == "else") || (expr == "end")) {
                return RenameError::InvalidTemplate;
            }

            if (expr.rfind("if ", 0U) == 0U) {
                if ((depth + 1U) > RenamerEngine::kMaxIfDepth) {
                    return RenameError::InvalidTemplate;
                }
                BranchBounds bounds{};
                if (!findBranchDelims(tmpl, close + 1U, bounds)) {
                    return RenameError::InvalidTemplate;
                }
                bool valid{false};
                const bool taken{isTokenTruthy(meta, ext, expr.substr(3U), valid)};
                if (!valid) {
                    return RenameError::InvalidTemplate;
                }
                const std::string_view thenBody{
                    (bounds.elseStart == std::string_view::npos)
                        ? tmpl.substr(close + 1U, bounds.endStart - (close + 1U))
                        : tmpl.substr(close + 1U, bounds.elseStart - (close + 1U))};
                const std::string_view elseBody{
                    (bounds.elseStart == std::string_view::npos)
                        ? std::string_view{}
                        : tmpl.substr(bounds.elseEnd, bounds.endStart - bounds.elseEnd)};
                const std::string_view chosen{taken ? thenBody : elseBody};
                const RenameError subErr{
                    evalRange(chosen, meta, ext, depth + 1U, tokenCount, outRendered)};
                if (subErr != RenameError::Ok) {
                    return subErr;
                }
                pos = bounds.endAfter;
                continue;
            }

            const std::size_t semi{expr.find(';')};
            const std::string_view token{
                (semi == std::string_view::npos) ? expr : expr.substr(0U, semi)};
            std::string value{};
            if (!resolveToken(meta, ext, token, value)) {
                return RenameError::InvalidTemplate;
            }
            if (semi != std::string_view::npos) {
                const std::string_view chain{expr.substr(semi + 1U)};
                if (!RenamerRenderer::applyChain(value, chain)) {
                    return RenameError::InvalidTemplate;
                }
            }
            if ((outRendered.size() + value.size()) > RenamerEngine::kMaxOutputLen) {
                return RenameError::InvalidTemplate;
            }
            outRendered.append(value);
            pos = close + 1U;
            continue;
        }

        if (outRendered.size() >= RenamerEngine::kMaxOutputLen) {
            return RenameError::InvalidTemplate;
        }
        outRendered.push_back(tmpl[pos]);
        ++pos;
    }

    return RenameError::Ok;
}

RenameError RenamerEngine::renderTemplate(std::string_view tmpl,
                                          const RenameMetadata& meta,
                                          std::string_view ext,
                                          std::string& outRendered) {
    outRendered.clear();
    if (tmpl.empty() || tmpl.size() > kMaxTemplateLen) {
        return RenameError::InvalidTemplate;
    }

    std::size_t tokenCount{0U};
    const RenameError err{evalRange(tmpl, meta, ext, 0U, tokenCount, outRendered)};
    if (err != RenameError::Ok) {
        return err;
    }
    return outRendered.empty() ? RenameError::InvalidTemplate : RenameError::Ok;
}

RenamePlan RenamerEngine::buildPlan(const RenameRequest& req, const IFileSystem& fs) {
    RenamePlan plan{};
    const std::string_view oldPrimaryName{req.primaryRel.fileName()};
    const std::string_view oldPrimaryStem{FileClassifier::stemOf(oldPrimaryName)};
    const std::string_view primaryExt{FileClassifier::extensionOf(oldPrimaryName)};

    std::string renderedStem{};
    const RenameError stemErr{renderTemplate(req.fileTemplate, req.meta, primaryExt, renderedStem)};
    if (stemErr != RenameError::Ok) {
        plan.error = stemErr;
        plan.detail = "Invalid file template";
        return plan;
    }

    const std::string safeStem{sanitizeSegment(renderedStem)};
    if (safeStem.empty()) {
        plan.error = RenameError::InvalidPath;
        plan.detail = "Rendered filename is empty after sanitization";
        return plan;
    }

    std::string targetRelDir{req.primaryRel.parentView()};
    if (!req.dirTemplate.empty()) {
        std::string renderedDir{};
        const RenameError dirErr{renderTemplate(req.dirTemplate, req.meta, primaryExt, renderedDir)};
        if (dirErr != RenameError::Ok) {
            plan.error = dirErr;
            plan.detail = "Invalid directory template";
            return plan;
        }

        // Sanitize each path segment individually to preserve '/' hierarchy.
        std::string builtDir{};
        std::size_t segStart{0U};
        while (segStart < renderedDir.size()) {
            const std::size_t slash{renderedDir.find('/', segStart)};
            const std::size_t segEnd{(slash == std::string::npos) ? renderedDir.size() : slash};
            const std::string seg{sanitizeSegment(
                std::string_view{renderedDir.data() + segStart, segEnd - segStart})};
            if (!seg.empty()) {
                if (!builtDir.empty()) {
                    builtDir.push_back('/');
                }
                builtDir.append(seg);
            }
            if (slash == std::string::npos) {
                break;
            }
            segStart = slash + 1U;
        }

        const std::optional<RelativePath> validDir{RelativePath::create(builtDir)};
        if (!validDir.has_value()) {
            plan.error = RenameError::InvalidPath;
            plan.detail = "Rendered directory failed RelativePath validation";
            return plan;
        }
        targetRelDir = validDir->str();
    }

    std::string newPrimaryFile{safeStem};
    if (!primaryExt.empty()) {
        newPrimaryFile.push_back('.');
        newPrimaryFile.append(primaryExt);
    }

    const std::string newPrimaryRelStr{
        targetRelDir.empty() ? newPrimaryFile : (targetRelDir + "/" + newPrimaryFile)};
    const std::optional<RelativePath> validPrimary{RelativePath::create(newPrimaryRelStr)};
    if (!validPrimary.has_value()) {
        plan.error = RenameError::InvalidPath;
        plan.detail = "Rendered primary path failed RelativePath validation";
        return plan;
    }

    std::set<std::string> sourceLowerSet{};
    sourceLowerSet.insert(toLowerKey(joinPath(req.rootDir, req.primaryRel.view())));
    for (const RelativePath& sc : req.sidecarRels) {
        sourceLowerSet.insert(toLowerKey(joinPath(req.rootDir, sc.view())));
    }

    std::set<std::string> targetLowerSet{};
    auto addMove = [&](const std::string& fromFull, const std::string& toFull) -> bool {
        const std::string toKey{toLowerKey(toFull)};
        if (!targetLowerSet.insert(toKey).second) {
            plan.error = RenameError::Collision;
            plan.detail = "Case-insensitive collision between planned destinations";
            return false;
        }
        if (sourceLowerSet.find(toKey) == sourceLowerSet.end() && fs.exists(toFull)) {
            plan.error = RenameError::Collision;
            plan.detail = "Destination already exists on filesystem";
            return false;
        }
        if (fromFull != toFull) {
            plan.items.push_back(RenameItem{fromFull, toFull});
        }
        return true;
    };

    if (!addMove(joinPath(req.rootDir, req.primaryRel.view()),
                 joinPath(req.rootDir, validPrimary->view()))) {
        plan.items.clear();
        return plan;
    }

    for (const RelativePath& sc : req.sidecarRels) {
        const std::string newScName{resolveSidecarName(oldPrimaryStem, safeStem, sc.fileName())};
        const std::string safeScName{sanitizeSegment(newScName)};
        const std::string newScRelStr{
            targetRelDir.empty() ? safeScName : (targetRelDir + "/" + safeScName)};
        const std::optional<RelativePath> validSc{RelativePath::create(newScRelStr)};
        if (!validSc.has_value()) {
            plan.error = RenameError::InvalidPath;
            plan.detail = "Rendered sidecar path failed RelativePath validation";
            plan.items.clear();
            return plan;
        }
        if (!addMove(joinPath(req.rootDir, sc.view()), joinPath(req.rootDir, validSc->view()))) {
            plan.items.clear();
            return plan;
        }
    }

    return plan;
}

RenameResult RenamerEngine::applyPlan(const RenamePlan& plan,
                                      IFileSystem& fs,
                                      std::string_view journalPath) {
    RenameApplyOptions opts{};
    opts.journalPath = journalPath;
    return applyPlanWithOpts(plan, fs, opts);
}

RenameResult RenamerEngine::applyPlanWithOpts(const RenamePlan& plan,
                                              IFileSystem& fs,
                                              const RenameApplyOptions& opts) {
    RenameResult result{};
    if (plan.error != RenameError::Ok) {
        result.error = plan.error;
        return result;
    }

    const std::string_view journalPath{opts.journalPath};
    const bool useJournal{!journalPath.empty() && !plan.items.empty()};
    if (useJournal) {
        // Never overwrite an unrecovered crash journal from an earlier interrupted batch.
        if (fs.exists(journalPath)) {
            result.error = RenameError::Collision;
            return result;
        }
        RenameJournal journal{};
        journal.moves.reserve(plan.items.size());
        for (const RenameItem& item : plan.items) {
            journal.moves.push_back(RenameJournalEntry{item.fromPath, item.toPath});
        }
        if (RenameJournalStore::save(fs, journalPath, journal) != FileError::Ok) {
            result.error = RenameError::IoError;
            return result;
        }
    }

    std::vector<RenameItem> completed{};
    completed.reserve(plan.items.size());

    for (const RenameItem& item : plan.items) {
        const std::string dstDir{parentOf(item.toPath)};
        if (!dstDir.empty() && !fs.exists(dstDir)) {
            if (fs.createDirs(dstDir) != FileError::Ok) {
                result.error = RenameError::IoError;
                break;
            }
        }

        // Case-only renames on Windows need an intermediate temporary name.
        FileError moveErr{FileError::Ok};
        if (equalsIgnoreCase(item.fromPath, item.toPath) && item.fromPath != item.toPath) {
            const std::string tmpPath{item.fromPath + std::string{RenameJournalStore::kCaseTmpSuffix}};
            moveErr = fs.renameFile(item.fromPath, tmpPath);
            if (moveErr == FileError::Ok) {
                moveErr = fs.renameFile(tmpPath, item.toPath);
                if (moveErr != FileError::Ok) {
                    (void)fs.renameFile(tmpPath, item.fromPath);
                }
            }
        } else {
            moveErr = fs.renameFile(item.fromPath, item.toPath);
        }

        if (moveErr != FileError::Ok) {
            result.error = RenameError::IoError;
            break;
        }

        completed.push_back(item);
    }

    if (result.error != RenameError::Ok) {
        // Roll back completed moves in reverse order; keep journal if rollback is incomplete.
        bool allReverted{true};
        for (std::size_t idx{completed.size()}; idx > 0U; --idx) {
            const RenameItem& done{completed[idx - 1U]};
            if (fs.renameFile(done.toPath, done.fromPath) != FileError::Ok) {
                allReverted = false;
            }
        }
        if (useJournal && allReverted) {
            (void)fs.removeFile(journalPath);
        }
        result.appliedCount = 0U;
        result.rolledBack = !completed.empty() && allReverted;
        return result;
    }

    if (useJournal) {
        (void)fs.removeFile(journalPath);
    }
    if (opts.cleanupEmptyDirs && !opts.rootDir.empty()) {
        std::vector<std::string> srcParents{};
        srcParents.reserve(plan.items.size());
        for (const RenameItem& item : plan.items) {
            const std::string p{parentOf(item.fromPath)};
            if (!p.empty()) {
                srcParents.push_back(p);
            }
        }
        result.removedDirs = pruneEmptyDirs(fs, opts.rootDir, srcParents);
    }
    result.appliedCount = completed.size();
    return result;
}

std::size_t RenamerEngine::pruneEmptyDirs(IFileSystem& fs,
                                          std::string_view rootDir,
                                          const std::vector<std::string>& startDirs) {
    auto normPath = [](std::string_view p) {
        std::string out{p};
        for (char& ch : out) {
            if (ch == '\\') {
                ch = '/';
            }
        }
        while ((out.size() > 1U) && (out.back() == '/')) {
            out.pop_back();
        }
        return out;
    };

    const std::string normRoot{normPath(rootDir)};
    if (normRoot.empty()) {
        return 0U;
    }

    auto isStrictlyUnderRoot = [&normRoot](std::string_view dir) noexcept {
        if (dir.size() <= normRoot.size()) {
            return false;
        }
        if (dir.substr(0U, normRoot.size()) != normRoot) {
            return false;
        }
        return (normRoot.back() == '/') || (dir[normRoot.size()] == '/');
    };

    constexpr std::size_t kMaxPruneDepth{64U};
    std::size_t removed{0U};
    for (const std::string& rawStart : startDirs) {
        std::string cur{normPath(rawStart)};
        std::size_t depth{0U};
        while ((depth < kMaxPruneDepth) && isStrictlyUnderRoot(cur)) {
            if (!fs.exists(cur)) {
                break;
            }
            std::vector<DirEntry> entries{};
            if (fs.listDir(cur, entries) != FileError::Ok) {
                break;
            }
            bool hasRealChild{false};
            for (const DirEntry& e : entries) {
                if ((e.name != ".") && (e.name != "..")) {
                    hasRealChild = true;
                    break;
                }
            }
            if (hasRealChild) {
                break;
            }
            if (fs.removeFile(cur) != FileError::Ok) {
                break;
            }
            ++removed;
            const std::size_t slash{cur.find_last_of('/')};
            if (slash == std::string::npos) {
                break;
            }
            cur = (slash == 0U) ? std::string{"/"} : cur.substr(0U, slash);
            ++depth;
        }
    }
    return removed;
}

} // namespace tfm::file
