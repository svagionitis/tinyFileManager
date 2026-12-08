/// @file CliParser.cpp
/// @brief Implementation of strict zero-regex CliParser.
#include "CliParser.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"
#include "SyncTypes.h"

namespace tfm::cli {

namespace {

[[nodiscard]] CliParseResult usageErr(std::string msg) {
    CliParseResult res{};
    res.code = CliExitCode::UsageError;
    res.errorMessage = std::move(msg);
    return res;
}

[[nodiscard]] bool parseU16(std::string_view text, std::uint16_t& out) noexcept {
    if (text.empty()) {
        return false;
    }
    std::uint32_t acc{0U};
    for (const char ch : text) {
        if (!tfm::file::isAsciiDigit(ch)) {
            return false;
        }
        acc = (acc * 10U) + static_cast<std::uint32_t>(ch - '0');
        if (acc > 65535U) {
            return false;
        }
    }
    out = static_cast<std::uint16_t>(acc);
    return true;
}

[[nodiscard]] bool parseLibraryKind(std::string_view v, LibraryKind& out) noexcept {
    if (tfm::file::equalsIgnoreCase(v, "files")) {
        out = LibraryKind::Files;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "movies")) {
        out = LibraryKind::Movies;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "tvshows")) {
        out = LibraryKind::TvShows;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "music")) {
        out = LibraryKind::Music;
        return true;
    }
    return false;
}

[[nodiscard]] bool parseNfoKind(std::string_view v, NfoTargetKind& out) noexcept {
    if (tfm::file::equalsIgnoreCase(v, "movie")) {
        out = NfoTargetKind::Movie;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "tvshow")) {
        out = NfoTargetKind::TvShow;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "episode")) {
        out = NfoTargetKind::Episode;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "artist")) {
        out = NfoTargetKind::Artist;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "album")) {
        out = NfoTargetKind::Album;
        return true;
    }
    return false;
}

[[nodiscard]] bool parseTransport(std::string_view v,
                                  tfm::sync::SyncChannelKind& out) noexcept {
    if (tfm::file::equalsIgnoreCase(v, "folder")) {
        out = tfm::sync::SyncChannelKind::LocalFolder;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "mqtt")) {
        out = tfm::sync::SyncChannelKind::Mqtt;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "tcp")) {
        out = tfm::sync::SyncChannelKind::DirectTcp;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "http")) {
        out = tfm::sync::SyncChannelKind::HttpRest;
        return true;
    }
    return false;
}

[[nodiscard]] bool parseVariant(std::string_view v, tfm::sync::SyncVariant& out) noexcept {
    if (tfm::file::equalsIgnoreCase(v, "twoway")) {
        out = tfm::sync::SyncVariant::TwoWay;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "mirror")) {
        out = tfm::sync::SyncVariant::Mirror;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "update")) {
        out = tfm::sync::SyncVariant::Update;
        return true;
    }
    return false;
}

[[nodiscard]] bool parseConflict(std::string_view v,
                                 tfm::sync::ConflictPolicy& out) noexcept {
    if (tfm::file::equalsIgnoreCase(v, "manual")) {
        out = tfm::sync::ConflictPolicy::ManualQueue;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "keepboth")) {
        out = tfm::sync::ConflictPolicy::KeepBoth;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "local")) {
        out = tfm::sync::ConflictPolicy::LocalWins;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "remote")) {
        out = tfm::sync::ConflictPolicy::RemoteWins;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(v, "newest")) {
        out = tfm::sync::ConflictPolicy::NewestMtime;
        return true;
    }
    return false;
}

} // namespace

std::string CliParser::usageText() {
    return
        "tinyFileManager CLI (tfm-cli)\n"
        "Usage:\n"
        "  tfm-cli init <dir> [--type files|movies|tvshows|music] [--json]\n"
        "  tfm-cli scan <dir> [--hash] [--probe] [--json]\n"
        "  tfm-cli nfo <validate|read> <file> [--kind movie|tvshow|episode|artist|album] [--json]\n"
        "  tfm-cli rename <dir> --template <tpl> [--title <t>] [--year <y>] [--dry-run|--apply] [--json]\n"
        "  tfm-cli scrape --title <t> [--year <y>] [--provider <id>] [--json]\n"
        "  tfm-cli sync once --local <dir> --transport <folder|mqtt|tcp|http> --target <dst>\n"
        "               [--variant twoway|mirror|update] [--conflict manual|keepboth|local|remote|newest] [--json]\n"
        "  tfm-cli --version | --help\n";
}

CliParseResult CliParser::parse(const std::vector<std::string>& args) {
    CliParseResult res{};
    if (args.empty()) {
        res.request.command = CliCommandKind::Help;
        return res;
    }

    const std::string_view cmd{args[0U]};
    if ((cmd == "--help") || (cmd == "-h") || (cmd == "help")) {
        res.request.command = CliCommandKind::Help;
        return res;
    }
    if ((cmd == "--version") || (cmd == "-v") || (cmd == "version")) {
        res.request.command = CliCommandKind::Version;
        return res;
    }

    if (cmd == "init") {
        res.request.command = CliCommandKind::Init;
    } else if (cmd == "scan") {
        res.request.command = CliCommandKind::Scan;
    } else if (cmd == "nfo") {
        res.request.command = CliCommandKind::Nfo;
    } else if (cmd == "rename") {
        res.request.command = CliCommandKind::Rename;
    } else if (cmd == "scrape") {
        res.request.command = CliCommandKind::Scrape;
    } else if (cmd == "sync") {
        res.request.command = CliCommandKind::Sync;
    } else {
        return usageErr("Unknown command: " + std::string{cmd});
    }

    std::vector<std::string> positionals{};
    for (std::size_t i{1U}; i < args.size(); ++i) {
        const std::string_view tok{args[i]};
        auto needVal = [&](std::string_view flag) -> const std::string* {
            if (i + 1U >= args.size()) {
                res = usageErr("Missing value for " + std::string{flag});
                return nullptr;
            }
            ++i;
            return &args[i];
        };

        if (tok == "--json") {
            res.request.jsonOutput = true;
        } else if (tok == "--hash") {
            res.request.computeHash = true;
        } else if (tok == "--probe") {
            res.request.probeMedia = true;
        } else if (tok == "--dry-run") {
            res.request.applyChanges = false;
        } else if (tok == "--apply") {
            res.request.applyChanges = true;
        } else if (tok == "--type") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!parseLibraryKind(*v, res.request.libraryKind)) {
                return usageErr("Invalid --type: " + *v);
            }
        } else if (tok == "--kind") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!parseNfoKind(*v, res.request.nfoKind)) {
                return usageErr("Invalid --kind: " + *v);
            }
        } else if (tok == "--template") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.templateStr = *v;
        } else if (tok == "--title") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.title = *v;
        } else if (tok == "--year") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!parseU16(*v, res.request.year)) {
                return usageErr("Invalid --year: " + *v);
            }
        } else if (tok == "--provider") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.provider = *v;
        } else if (tok == "--local") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.targetDir = *v;
        } else if (tok == "--target") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.remoteTarget = *v;
        } else if (tok == "--transport") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!parseTransport(*v, res.request.transport)) {
                return usageErr("Invalid --transport: " + *v);
            }
        } else if (tok == "--variant") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!parseVariant(*v, res.request.syncVariant)) {
                return usageErr("Invalid --variant: " + *v);
            }
        } else if (tok == "--conflict") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            if (!parseConflict(*v, res.request.conflictPolicy)) {
                return usageErr("Invalid --conflict: " + *v);
            }
        } else if (tok == "--node") {
            const std::string* v{needVal(tok)};
            if (v == nullptr) {
                return res;
            }
            res.request.nodeId = *v;
        } else if (!tok.empty() && (tok[0U] == '-')) {
            return usageErr("Unknown flag: " + std::string{tok});
        } else {
            positionals.push_back(std::string{tok});
        }
    }

    switch (res.request.command) {
        case CliCommandKind::Init:
            if (positionals.size() != 1U) {
                return usageErr("Expected <dir> argument");
            }
            res.request.targetDir = positionals[0U];
            break;
        case CliCommandKind::Scan:
            if (positionals.empty()) {
                return usageErr("Expected at least one <dir> argument");
            }
            res.request.targetDir = positionals[0U];
            res.request.scanDirs = positionals;
            break;
        case CliCommandKind::Nfo:
            if (positionals.size() != 2U) {
                return usageErr("Expected `nfo <validate|read> <file>`");
            }
            if (positionals[0U] == "validate") {
                res.request.nfoAction = NfoAction::Validate;
            } else if (positionals[0U] == "read") {
                res.request.nfoAction = NfoAction::Read;
            } else {
                return usageErr("Invalid nfo action: " + positionals[0U]);
            }
            res.request.filePath = positionals[1U];
            break;
        case CliCommandKind::Rename:
            if (positionals.size() != 1U) {
                return usageErr("Expected <dir> argument for rename");
            }
            if (res.request.templateStr.empty()) {
                return usageErr("Missing required --template flag");
            }
            res.request.targetDir = positionals[0U];
            break;
        case CliCommandKind::Scrape:
            if (res.request.title.empty()) {
                return usageErr("Missing required --title flag");
            }
            break;
        case CliCommandKind::Sync:
            if (positionals.empty() || (positionals[0U] != "once")) {
                return usageErr("Expected `sync once` subcommand");
            }
            if (res.request.targetDir.empty() || res.request.remoteTarget.empty()) {
                return usageErr("Missing required --local and --target flags");
            }
            break;
        case CliCommandKind::Help:
        case CliCommandKind::Version:
            break;
    }

    return res;
}

} // namespace tfm::cli
