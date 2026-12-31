#include <string>
#include <sys/stat.h>
#include <vector>
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

namespace {
bool fileExists(const fs::path& p) {
    std::error_code ec;
    return fs::exists(p, ec);
}
long long fileSize(const fs::path& p) {
    std::error_code ec;
    auto n = fs::file_size(p, ec);
    return ec ? -1 : static_cast<long long>(n);
}
}  // namespace

/**
 * @Card: packaging_audit
 * @Is required_artifact_count == 5
 * @Results package_integrity_operational == true   (run after `make package`; SDD_PACKAGING=1)
 */
void packaging_audit_card(Card& card) {
    std::string build_dir = card.fact("build_directory", "build/package");
    std::string dist_dir = card.fact("dist_directory", "dist");
    std::string version = card.fact("package_version", "1.0.0");
    int required_count = std::stoi(card.fact("required_artifact_count", "5"));
    // Directories in the facts are relative to tests/sdd (the historical layout).
    fs::path base = repoPath("tests/sdd");
    std::vector<std::string> required = {"editor.py", "haba_parser.py", "haba-converter", "configuration/model_config.json", "README.md"};
    int found = 0;
    for (const auto& f : required)
        if (fileExists(base / build_dir / f)) found++;
    card.measure("required_files_found", found);
    card.measure("package_archive_size_bytes", fileSize(base / dist_dir / ("quanta-haba-" + version + ".tar.gz")));
    card.result("package_integrity_operational", found == required_count);
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage: PackagingAuditClass [LogicalCardName]" << std::endl;
        return 1;
    }
    std::string card_name = argv[1];
    Card card("packaging.facts", "packaging");
    if (card_name == "packaging_audit") {
        card.begin("packaging_audit");
        packaging_audit_card(card);
    } else {
        std::cerr << "Unknown logical card: " << card_name << std::endl;
        return 1;
    }
    return card.exitCode();
}
