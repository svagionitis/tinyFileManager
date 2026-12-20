/// @file PostProcessRunner.cpp
/// @brief Implementation of zero-Qt custom post-processing script runner and JSON store.
#include "PostProcessRunner.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "CatalogExporter.h"
#include "ConfigJson.h"
#include "FileClassifier.h"
#include "MediaValueObjects.h"
#include "NfoNamingPolicy.h"

namespace tfm::media {

namespace {

[[nodiscard]] bool containsNul(std::string_view s) noexcept {
    for (const char ch : s) {
        if (ch == '\0') {
            return true;
        }
    }
    return false;
}

[[nodiscard]] std::string joinPath(std::string_view a, std::string_view b) {
    if (a.empty()) {
        return std::string{b};
    }
    if (b.empty()) {
        return std::string{a};
    }
    std::string out{a};
    while (!out.empty() && (out.back() == '/' || out.back() == '\\')) {
        out.pop_back();
    }
    while (!b.empty() && (b.front() == '/' || b.front() == '\\')) {
        b.remove_prefix(1U);
    }
    if (out.empty()) {
        return std::string{b};
    }
    out.push_back('/');
    out.append(b);
    return out;
}

[[nodiscard]] std::string_view leafName(std::string_view path) noexcept {
    std::size_t last{std::string_view::npos};
    for (std::size_t i{0U}; i < path.size(); ++i) {
        if (path[i] == '/' || path[i] == '\\') {
            last = i;
        }
    }
    return (last == std::string_view::npos) ? path : path.substr(last + 1U);
}

void populateIds(const std::vector<ExternalId>& ids, PostProcessContext& ctx) {
    for (const ExternalId& e : ids) {
        if (e.id.empty()) {
            continue;
        }
        if (e.provider == ExternalProvider::Imdb && ctx.imdb.empty()) {
            ctx.imdb = e.id;
        } else if (e.provider == ExternalProvider::Tmdb && ctx.tmdb.empty()) {
            ctx.tmdb = e.id;
        } else if (e.provider == ExternalProvider::Tvdb && ctx.tvdb.empty()) {
            ctx.tvdb = e.id;
        }
    }
}

[[nodiscard]] bool lookupToken(std::string_view tok,
                               const PostProcessContext& ctx,
                               std::string_view& outVal) noexcept {
    if (tfm::file::equalsIgnoreCase(tok, "title")) {
        outVal = ctx.title;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(tok, "originalTitle")) {
        outVal = ctx.originalTitle;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(tok, "year")) {
        outVal = ctx.year;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(tok, "path")) {
        outVal = ctx.path;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(tok, "relPath")) {
        outVal = ctx.relPath;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(tok, "dir")) {
        outVal = ctx.dir;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(tok, "filename")) {
        outVal = ctx.filename;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(tok, "stem")) {
        outVal = ctx.stem;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(tok, "ext")) {
        outVal = ctx.ext;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(tok, "imdb")) {
        outVal = ctx.imdb;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(tok, "tmdb")) {
        outVal = ctx.tmdb;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(tok, "tvdb")) {
        outVal = ctx.tvdb;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(tok, "kind")) {
        outVal = PostProcessRunner::scopeSlug(ctx.kind);
        return true;
    }
    if (tfm::file::equalsIgnoreCase(tok, "edition")) {
        outVal = ctx.edition;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(tok, "source")) {
        outVal = ctx.source;
        return true;
    }
    return false;
}

[[nodiscard]] std::uint32_t clampTimeout(std::uint32_t ms) noexcept {
    if (ms < PostProcessAction::kMinTimeoutMs) {
        return PostProcessAction::kMinTimeoutMs;
    }
    if (ms > PostProcessAction::kMaxTimeoutMs) {
        return PostProcessAction::kMaxTimeoutMs;
    }
    return ms;
}

[[nodiscard]] bool parseActionObject(ConfigJsonReader& p, PostProcessAction& out) {
    out = PostProcessAction{};
    if (!p.consumeChar('{')) {
        return false;
    }
    if (p.consumeChar('}')) {
        return !out.name.empty() && !out.command.empty();
    }
    for (;;) {
        std::string key{};
        if (!p.parseString(key) || !p.consumeChar(':')) {
            return false;
        }
        if (key == "name") {
            if (!p.parseString(out.name)) {
                return false;
            }
        } else if (key == "mode") {
            std::string s{};
            if (!p.parseString(s) || !PostProcessRunner::parseMode(s, out.mode)) {
                return false;
            }
        } else if (key == "trigger") {
            std::string s{};
            if (!p.parseString(s) || !PostProcessRunner::parseTrigger(s, out.trigger)) {
                return false;
            }
        } else if (key == "scope") {
            std::string s{};
            if (!p.parseString(s) || !PostProcessRunner::parseScope(s, out.scope)) {
                return false;
            }
        } else if (key == "enabled") {
            if (!p.parseBool(out.enabled)) {
                return false;
            }
        } else if (key == "command") {
            if (!p.parseString(out.command)) {
                return false;
            }
        } else if (key == "args") {
            if (!p.parseStringArray(out.args)) {
                return false;
            }
        } else if (key == "timeoutMs") {
            std::uint32_t v{30000U};
            if (!p.parseUint32(v)) {
                return false;
            }
            out.timeoutMs = clampTimeout(v);
        } else {
            if (!p.skipValue(2U)) {
                return false;
            }
        }
        if (p.consumeChar('}')) {
            break;
        }
        if (!p.consumeChar(',')) {
            return false;
        }
    }
    if (out.args.size() > PostProcessAction::kMaxArgs) {
        out.args.resize(PostProcessAction::kMaxArgs);
    }
    return !out.name.empty() && !out.command.empty() &&
           (out.name.size() <= PostProcessAction::kMaxNameLen) &&
           (out.command.size() <= PostProcessAction::kMaxCommandLen);
}

} // namespace

PostProcessContext PostProcessContext::fromMovie(std::string_view rootDir, const Movie& movie) {
    PostProcessContext ctx{};
    ctx.kind = PostProcessScope::Movies;
    ctx.title = movie.title;
    ctx.originalTitle = movie.originalTitle;
    if (movie.year.has_value()) {
        ctx.year = std::to_string(movie.year->value());
    }
    populateIds(movie.externalIds, ctx);
    ctx.edition = std::string{mediaEditionSlug(movie.edition)};
    ctx.source = std::string{mediaSourceSlug(movie.mediaSource)};

    std::string primaryRel{};
    for (const MediaFile& f : movie.files) {
        if (f.kind == tfm::file::MediaFileKind::Video && !f.relativePath.empty()) {
            primaryRel = f.relativePath;
            break;
        }
    }
    if (primaryRel.empty() && !movie.files.empty()) {
        primaryRel = movie.files.front().relativePath;
    }
    ctx.relPath = primaryRel;
    ctx.path = joinPath(rootDir, primaryRel);
    const std::string movieRelDir{NfoNamingPolicy::movieRootDirOf(primaryRel)};
    ctx.dir = joinPath(rootDir, movieRelDir);
    ctx.filename = std::string{leafName(primaryRel)};
    ctx.stem = std::string{tfm::file::FileClassifier::stemOf(ctx.filename)};
    ctx.ext = std::string{tfm::file::FileClassifier::extensionOf(ctx.filename)};
    return ctx;
}

PostProcessContext PostProcessContext::fromTvShow(std::string_view rootDir, const TvShow& show) {
    PostProcessContext ctx{};
    ctx.kind = PostProcessScope::TvShows;
    ctx.title = show.title;
    ctx.originalTitle = show.originalTitle;
    if (show.year.has_value()) {
        ctx.year = std::to_string(show.year->value());
    }
    populateIds(show.externalIds, ctx);
    ctx.dir = joinPath(rootDir, show.title);
    ctx.path = ctx.dir;
    return ctx;
}

PostProcessContext PostProcessContext::fromSong(std::string_view rootDir, const Song& song) {
    PostProcessContext ctx{};
    ctx.kind = PostProcessScope::Music;
    ctx.title = song.title;
    if (song.year.has_value()) {
        ctx.year = std::to_string(song.year->value());
    }
    ctx.relPath = song.file.relativePath;
    ctx.path = joinPath(rootDir, song.file.relativePath);
    ctx.dir = joinPath(rootDir, NfoNamingPolicy::movieRootDirOf(song.file.relativePath));
    ctx.filename = std::string{leafName(song.file.relativePath)};
    ctx.stem = std::string{tfm::file::FileClassifier::stemOf(ctx.filename)};
    ctx.ext = std::string{tfm::file::FileClassifier::extensionOf(ctx.filename)};
    return ctx;
}

DecodeError SystemProcessRunner::run(const std::vector<std::string>& argv,
                                     const ProcessPipeOpts& opts,
                                     const tfm::file::CancelToken& cancel,
                                     std::vector<std::uint8_t>& outBytes) {
    return runProcessPipe(argv, opts, cancel, outBytes);
}

std::string_view PostProcessRunner::modeSlug(PostProcessMode mode) noexcept {
    switch (mode) {
        case PostProcessMode::DirectCommand:
            return "direct";
        case PostProcessMode::InlinePosixShell:
            return "sh";
        case PostProcessMode::InlinePowerShell:
            return "pwsh";
    }
    return "direct";
}

bool PostProcessRunner::parseMode(std::string_view text, PostProcessMode& out) noexcept {
    if (tfm::file::equalsIgnoreCase(text, "direct") ||
        tfm::file::equalsIgnoreCase(text, "command")) {
        out = PostProcessMode::DirectCommand;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "sh") ||
        tfm::file::equalsIgnoreCase(text, "shell") ||
        tfm::file::equalsIgnoreCase(text, "bash")) {
        out = PostProcessMode::InlinePosixShell;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "pwsh") ||
        tfm::file::equalsIgnoreCase(text, "powershell")) {
        out = PostProcessMode::InlinePowerShell;
        return true;
    }
    return false;
}

std::string_view PostProcessRunner::triggerSlug(PostProcessTrigger trigger) noexcept {
    switch (trigger) {
        case PostProcessTrigger::Manual:
            return "manual";
        case PostProcessTrigger::AfterScrape:
            return "after-scrape";
        case PostProcessTrigger::AfterRename:
            return "after-rename";
        case PostProcessTrigger::AfterNfoWrite:
            return "after-nfo";
    }
    return "manual";
}

bool PostProcessRunner::parseTrigger(std::string_view text, PostProcessTrigger& out) noexcept {
    if (tfm::file::equalsIgnoreCase(text, "manual")) {
        out = PostProcessTrigger::Manual;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "after-scrape") ||
        tfm::file::equalsIgnoreCase(text, "scrape")) {
        out = PostProcessTrigger::AfterScrape;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "after-rename") ||
        tfm::file::equalsIgnoreCase(text, "rename")) {
        out = PostProcessTrigger::AfterRename;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "after-nfo") ||
        tfm::file::equalsIgnoreCase(text, "nfo")) {
        out = PostProcessTrigger::AfterNfoWrite;
        return true;
    }
    return false;
}

std::string_view PostProcessRunner::scopeSlug(PostProcessScope scope) noexcept {
    switch (scope) {
        case PostProcessScope::All:
            return "all";
        case PostProcessScope::Movies:
            return "movies";
        case PostProcessScope::TvShows:
            return "tvshows";
        case PostProcessScope::Music:
            return "music";
    }
    return "all";
}

bool PostProcessRunner::parseScope(std::string_view text, PostProcessScope& out) noexcept {
    if (tfm::file::equalsIgnoreCase(text, "all")) {
        out = PostProcessScope::All;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "movies") ||
        tfm::file::equalsIgnoreCase(text, "movie")) {
        out = PostProcessScope::Movies;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "tvshows") ||
        tfm::file::equalsIgnoreCase(text, "tv") ||
        tfm::file::equalsIgnoreCase(text, "tvshow")) {
        out = PostProcessScope::TvShows;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "music") ||
        tfm::file::equalsIgnoreCase(text, "song")) {
        out = PostProcessScope::Music;
        return true;
    }
    return false;
}

bool PostProcessRunner::matchesAction(const PostProcessAction& action,
                                      PostProcessTrigger trigger,
                                      PostProcessScope entityScope) noexcept {
    if (!action.enabled || action.trigger != trigger) {
        return false;
    }
    return (action.scope == PostProcessScope::All) || (action.scope == entityScope);
}

bool PostProcessRunner::renderArg(std::string_view tmpl,
                                  const PostProcessContext& ctx,
                                  std::string& outArg,
                                  std::string& outError) {
    outArg.clear();
    outError.clear();
    if (containsNul(tmpl)) {
        outError = "Argument template contains NUL byte";
        return false;
    }

    std::size_t pos{0U};
    while (pos < tmpl.size()) {
        if ((tmpl[pos] == '$') && ((pos + 1U) < tmpl.size()) && (tmpl[pos + 1U] == '{')) {
            const std::size_t close{tmpl.find('}', pos + 2U)};
            if (close == std::string_view::npos) {
                outError = "Unterminated ${token} in argument template";
                outArg.clear();
                return false;
            }
            const std::string_view tok{tmpl.substr(pos + 2U, close - (pos + 2U))};
            std::string_view val{};
            if (!lookupToken(tok, ctx, val)) {
                outError = "Unknown post-process token: ${" + std::string{tok} + "}";
                outArg.clear();
                return false;
            }
            if (containsNul(val)) {
                outError = "Resolved token value contains NUL byte";
                outArg.clear();
                return false;
            }
            if ((outArg.size() + val.size()) > kMaxRenderedArgBytes) {
                outError = "Rendered argument exceeds 4096 byte limit";
                outArg.clear();
                return false;
            }
            outArg.append(val);
            pos = close + 1U;
        } else {
            if ((outArg.size() + 1U) > kMaxRenderedArgBytes) {
                outError = "Rendered argument exceeds 4096 byte limit";
                outArg.clear();
                return false;
            }
            outArg.push_back(tmpl[pos]);
            ++pos;
        }
    }
    return true;
}

bool PostProcessRunner::buildArgv(const PostProcessAction& action,
                                  const PostProcessContext& ctx,
                                  std::vector<std::string>& outArgv,
                                  std::string& outError) {
    outArgv.clear();
    outError.clear();
    if (action.command.empty()) {
        outError = "Post-process command is empty";
        return false;
    }
    if (containsNul(action.command) || action.command.size() > PostProcessAction::kMaxCommandLen) {
        outError = "Post-process command is invalid or exceeds size limit";
        return false;
    }

    std::vector<std::string> renderedArgs{};
    renderedArgs.reserve(action.args.size());
    std::size_t count{0U};
    for (const std::string& argTmpl : action.args) {
        if (count >= PostProcessAction::kMaxArgs) {
            break;
        }
        ++count;
        std::string rendered{};
        if (!renderArg(argTmpl, ctx, rendered, outError)) {
            return false;
        }
        renderedArgs.push_back(std::move(rendered));
    }

    if (action.mode == PostProcessMode::DirectCommand) {
        outArgv.push_back(action.command);
        for (std::string& a : renderedArgs) {
            outArgv.push_back(std::move(a));
        }
        return true;
    }

    if (action.mode == PostProcessMode::InlinePosixShell) {
        // Positional parameters ($1, $2, ...) prevent shell injection from untrusted titles/paths.
        outArgv.emplace_back("/bin/sh");
        outArgv.emplace_back("-c");
        outArgv.push_back(action.command);
        outArgv.emplace_back("--");
        for (std::string& a : renderedArgs) {
            outArgv.push_back(std::move(a));
        }
        return true;
    }

    // InlinePowerShell: prefer pwsh, fallback to powershell.
    std::string psExe{"pwsh"};
    std::string resolved{};
    if (findExecutableInPath("pwsh", resolved)) {
        psExe = resolved;
    } else if (findExecutableInPath("powershell", resolved)) {
        psExe = resolved;
    }
    outArgv.push_back(std::move(psExe));
    outArgv.emplace_back("-NoProfile");
    outArgv.emplace_back("-NonInteractive");
    outArgv.emplace_back("-Command");
    outArgv.push_back(action.command);
    for (std::string& a : renderedArgs) {
        outArgv.push_back(std::move(a));
    }
    return true;
}

PostProcessResult PostProcessRunner::execute(IProcessRunner& runner,
                                             const PostProcessAction& action,
                                             const PostProcessContext& ctx,
                                             const tfm::file::CancelToken& cancel,
                                             bool dryRun) {
    PostProcessResult res{};
    res.dryRun = dryRun;

    if (!buildArgv(action, ctx, res.argv, res.errorMessage)) {
        res.status = DecodeError::MalformedStream;
        return res;
    }
    if (dryRun) {
        res.status = DecodeError::Ok;
        return res;
    }
    if (cancel.isCanceled()) {
        res.status = DecodeError::Canceled;
        res.errorMessage = "Post-process execution canceled";
        return res;
    }

    ProcessPipeOpts pipeOpts{};
    pipeOpts.timeoutMs = clampTimeout(action.timeoutMs);
    pipeOpts.maxStdoutBytes = kMaxOutputBytes;
    pipeOpts.stopOnCap = true;
    pipeOpts.mergeStderr = true;

    std::vector<std::uint8_t> raw{};
    res.status = runner.run(res.argv, pipeOpts, cancel, raw);
    res.output.reserve(raw.size());
    for (const std::uint8_t b : raw) {
        res.output.push_back(static_cast<char>(b));
    }
    if (res.status != DecodeError::Ok) {
        res.errorMessage = "Post-process command failed";
    }
    return res;
}

const PostProcessAction* PostProcessStore::findAction(std::string_view name) const noexcept {
    for (const PostProcessAction& a : actions) {
        if (tfm::file::equalsIgnoreCase(a.name, name)) {
            return &a;
        }
    }
    return nullptr;
}

bool PostProcessStore::upsertAction(PostProcessAction action) {
    if (action.name.empty() || action.command.empty() ||
        action.name.size() > PostProcessAction::kMaxNameLen ||
        action.command.size() > PostProcessAction::kMaxCommandLen) {
        return false;
    }
    action.timeoutMs = clampTimeout(action.timeoutMs);
    if (action.args.size() > PostProcessAction::kMaxArgs) {
        action.args.resize(PostProcessAction::kMaxArgs);
    }
    for (PostProcessAction& existing : actions) {
        if (tfm::file::equalsIgnoreCase(existing.name, action.name)) {
            existing = std::move(action);
            return true;
        }
    }
    if (actions.size() >= kMaxActions) {
        return false;
    }
    actions.push_back(std::move(action));
    return true;
}

bool PostProcessStore::removeAction(std::string_view name) {
    for (auto it{actions.begin()}; it != actions.end(); ++it) {
        if (tfm::file::equalsIgnoreCase(it->name, name)) {
            actions.erase(it);
            return true;
        }
    }
    return false;
}

std::string PostProcessStore::toJson(const PostProcessStore& store) {
    std::string out{};
    out.reserve(1024U);
    out.append("{\n  \"version\": ");
    out.append(std::to_string(store.version));
    out.append(",\n  \"actions\": [");
    for (std::size_t i{0U}; i < store.actions.size(); ++i) {
        const PostProcessAction& a{store.actions[i]};
        out.append(i == 0U ? "\n    {\n" : ",\n    {\n");
        out.append("      \"name\": \"");
        out.append(CatalogExporter::escapeJson(a.name));
        out.append("\",\n      \"mode\": \"");
        out.append(PostProcessRunner::modeSlug(a.mode));
        out.append("\",\n      \"trigger\": \"");
        out.append(PostProcessRunner::triggerSlug(a.trigger));
        out.append("\",\n      \"scope\": \"");
        out.append(PostProcessRunner::scopeSlug(a.scope));
        out.append("\",\n      \"enabled\": ");
        out.append(a.enabled ? "true" : "false");
        out.append(",\n      \"command\": \"");
        out.append(CatalogExporter::escapeJson(a.command));
        out.append("\",\n      \"args\": ");
        ConfigJsonWriter::appendStringArray(out, a.args);
        out.append(",\n      \"timeoutMs\": ");
        out.append(std::to_string(a.timeoutMs));
        out.append("\n    }");
    }
    out.append(store.actions.empty() ? "]\n}\n" : "\n  ]\n}\n");
    return out;
}

bool PostProcessStore::fromJson(std::string_view jsonText, PostProcessStore& outStore) {
    outStore = PostProcessStore{};
    if (jsonText.empty() || jsonText.size() > kMaxConfigBytes) {
        return false;
    }
    ConfigJsonReader p{jsonText};
    if (!p.consumeChar('{')) {
        return false;
    }
    if (p.consumeChar('}')) {
        return p.atEnd();
    }
    for (;;) {
        std::string key{};
        if (!p.parseString(key) || !p.consumeChar(':')) {
            return false;
        }
        if (key == "version") {
            if (!p.parseUint32(outStore.version)) {
                return false;
            }
        } else if (key == "actions") {
            if (!p.consumeChar('[')) {
                return false;
            }
            if (!p.consumeChar(']')) {
                for (;;) {
                    if (outStore.actions.size() >= kMaxActions) {
                        return false;
                    }
                    PostProcessAction act{};
                    if (!parseActionObject(p, act)) {
                        return false;
                    }
                    outStore.actions.push_back(std::move(act));
                    if (p.consumeChar(']')) {
                        break;
                    }
                    if (!p.consumeChar(',')) {
                        return false;
                    }
                }
            }
        } else {
            if (!p.skipValue(1U)) {
                return false;
            }
        }
        if (p.consumeChar('}')) {
            return p.atEnd();
        }
        if (!p.consumeChar(',')) {
            return false;
        }
    }
}

tfm::file::FileError PostProcessStore::load(const tfm::file::IFileSystem& fs,
                                            std::string_view filePath,
                                            PostProcessStore& outStore) {
    outStore = PostProcessStore{};
    if (!fs.exists(filePath)) {
        return tfm::file::FileError::Ok;
    }
    std::vector<std::uint8_t> raw{};
    const tfm::file::FileError err{fs.readRange(filePath, 0U, kMaxConfigBytes + 1U, raw)};
    if (err != tfm::file::FileError::Ok) {
        return err;
    }
    const std::string_view text{reinterpret_cast<const char*>(raw.data()), raw.size()};
    if (!fromJson(text, outStore)) {
        outStore = PostProcessStore{};
        return tfm::file::FileError::InvalidPath;
    }
    return tfm::file::FileError::Ok;
}

tfm::file::FileError PostProcessStore::save(tfm::file::IFileSystem& fs,
                                            std::string_view filePath,
                                            const PostProcessStore& store) {
    const std::size_t slash{filePath.find_last_of("/\\")};
    if ((slash != std::string_view::npos) && (slash > 0U)) {
        (void)fs.createDirs(filePath.substr(0U, slash));
    }
    const std::string json{toJson(store)};
    std::vector<std::uint8_t> bytes{};
    bytes.reserve(json.size());
    for (const char ch : json) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return fs.writeAtomic(filePath, bytes);
}

} // namespace tfm::media
