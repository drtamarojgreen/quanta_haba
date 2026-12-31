#include <cstdio>
#include <string>
#include <vector>
#include "habagfx_c.h"
#include "fact_utils.h"

using namespace Sorrel::Sdd::Util;

namespace {
std::string readAll(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}
void writeAll(const fs::path& p, const std::string& data) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out << data;
}
}  // namespace

/**
 * @Card: habab_format_verification
 * @Is habab_round_trip_operational == true
 * @Results habab_magic_present, habab_round_trip_operational, habab_corruption_detected,
 *          habab_truncation_detected, habab_all_document_types_supported
 */
void habab_format_card(Card& card) {
    fs::path dir = fs::temp_directory_path() / "sorrel_sdd_habab";
    std::error_code ec;
    fs::create_directories(dir, ec);
    fs::path file = dir / "scene.habab";

    HgDoc* doc = hg_doc_new(HG_DOC_ANIM3D);
    int a = hg3_add_primitive(doc, HG_PRIM_ICOSPHERE, 2, "Ball");
    hg3_add_primitive(doc, HG_PRIM_CUBE, 2, "Box");
    float xf[9] = {1.5f, 0, -2, 0, 45, 0, 1, 2, 1};
    hg3_node_set_transform(doc, a, xf);
    hg_key_set(doc, HG_TARGET_NODE, a, 0, 10.0f, 3.0f, HG_INTERP_LINEAR);
    bool saved = hg_doc_save(doc, file.string().c_str()) == 0;
    std::string bytes = readAll(file);
    card.measure("habab_file_size_bytes", static_cast<long long>(bytes.size()));
    bool magic = bytes.size() >= 8 && bytes.compare(0, 8, std::string("\x89HABAB\r\n", 8)) == 0;
    card.result("habab_magic_present", magic);

    HgDoc* back = hg_doc_load(file.string().c_str());
    bool round = false;
    if (back) {
        float t[9];
        hg3_node_get_transform(back, a, t);
        float v = 0;
        hg_eval_property(back, HG_TARGET_NODE, a, 0, 10.0f, &v);
        round = hg_doc_type(back) == HG_DOC_ANIM3D && hg3_node_count(back) == 2 && t[0] == 1.5f && t[7] == 2.0f && v == 3.0f;
        hg_doc_free(back);
    }
    card.result("habab_round_trip_operational", saved && round);

    // Flip one byte in the middle: the chunk CRC must reject the file.
    std::string bad = bytes;
    bad[bad.size() / 2] = static_cast<char>(bad[bad.size() / 2] ^ 0x5A);
    writeAll(dir / "corrupt.habab", bad);
    HgDoc* corrupt = hg_doc_load((dir / "corrupt.habab").string().c_str());
    card.result("habab_corruption_detected", corrupt == nullptr);
    if (corrupt) hg_doc_free(corrupt);

    writeAll(dir / "truncated.habab", bytes.substr(0, bytes.size() * 2 / 3));
    HgDoc* cut = hg_doc_load((dir / "truncated.habab").string().c_str());
    card.result("habab_truncation_detected", cut == nullptr);
    if (cut) hg_doc_free(cut);

    bool all = true;
    for (int type : {HG_DOC_2D, HG_DOC_3D, HG_DOC_ANIM2D, HG_DOC_ANIM3D}) {
        HgDoc* d = hg_doc_new(type);
        fs::path p = dir / ("type" + std::to_string(type) + ".habab");
        bool ok = d && hg_doc_save(d, p.string().c_str()) == 0;
        HgDoc* r = ok ? hg_doc_load(p.string().c_str()) : nullptr;
        all = all && r && hg_doc_type(r) == type;
        if (r) hg_doc_free(r);
        if (d) hg_doc_free(d);
    }
    card.result("habab_all_document_types_supported", all);
    hg_doc_free(doc);
    fs::remove_all(dir, ec);
}

int main() {
    Card card("habab_format.facts", "habab_format");
    card.begin("habab_format_verification");
    habab_format_card(card);
    return card.exitCode();
}
