// Exports MIX archives into the local_data/resources/mix_exports/<stem>/ layout
// the runtime reads. MIX entries are addressed by filename CRC only, so the
// caller supplies candidate names (see harvest-names.py); entries without a
// known name are counted and skipped. Nested archives are kept as files and
// also expanded into <stem>/<nested stem>/.
//
// usage: MixExport <mix_exports dir> <names file> <archive.mix>...
#include "assets/archive/MixArchive.h"

#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unordered_map>

namespace fs = std::filesystem;

namespace {

constexpr int maxNestingDepth = 3;

struct ExportState {
    std::unordered_map<std::uint32_t, std::string> names;
    std::size_t named = 0;
    std::size_t unnamed = 0;
};

std::string lowercase(std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

void exportArchive(ExportState& state, const fs::path& archivePath, const fs::path& outputDir, int depth) {
    MixArchive archive;
    if (!archive.loadFromPath(archivePath)) {
        std::cerr << "MixExport: cannot read " << archivePath << ": " << archive.getErrorMessage() << '\n';
        return;
    }
    fs::create_directories(outputDir);
    std::size_t named = 0;
    std::size_t unnamed = 0;
    for (const MixEntry& entry : archive.getEntries()) {
        const auto name = state.names.find(entry.id);
        if (name == state.names.end()) {
            ++unnamed;
            continue;
        }
        ++named;
        const fs::path target = outputDir / name->second;
        std::error_code error;
        if (!fs::exists(target, error) || fs::file_size(target, error) != entry.size) {
            std::string message;
            if (!archive.extractEntryToFile(entry, target.string(), message)) {
                std::cerr << "MixExport: cannot write " << target << ": " << message << '\n';
                continue;
            }
        }
        if (depth < maxNestingDepth && target.extension() == ".mix")
            exportArchive(state, target, outputDir / target.stem(), depth + 1);
    }
    state.named += named;
    state.unnamed += unnamed;
    std::cout << archivePath.filename().string() << ": " << named << " named, " << unnamed << " unnamed\n";
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 4) {
        std::cerr << "usage: MixExport <mix_exports dir> <names file> <archive.mix>...\n";
        return 2;
    }
    ExportState state;
    std::ifstream namesFile(argv[2]);
    if (!namesFile) {
        std::cerr << "MixExport: cannot read names file " << argv[2] << '\n';
        return 1;
    }
    for (std::string line; std::getline(namesFile, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) state.names.emplace(mixFileIdFromName(line), lowercase(line));
    }
    const fs::path root = argv[1];
    for (int i = 3; i < argc; ++i) {
        const fs::path archive = argv[i];
        exportArchive(state, archive, root / lowercase(archive.stem().string()), 0);
    }
    std::cout << "MixExport: " << state.named << " named entries, " << state.unnamed << " without a known name\n";
    return 0;
}
