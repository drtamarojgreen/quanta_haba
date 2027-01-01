#include "HabadFile.h"
#include "HababIO.h"  // crc32
#include "I18n.h"
#include "PageDocument.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <stdexcept>

namespace haba {

namespace fs = std::filesystem;

namespace {

const char kMagic[] = "\x89HABAD\r\n";  // 8 bytes; damaged by programs that change line ends
const uint16_t kPlain = 1, kFormatted = 2;  // versions
const size_t kHeaderSize = 32;
const uint32_t kMaxPage = 1u << 24;

void put(std::string& out, uint64_t v, int bytes) { for (int i = 0; i < bytes; ++i) out += static_cast<char>(v >> (8 * i)); }

uint64_t get(const char* p, int bytes) {
    uint64_t v = 0;
    for (int i = 0; i < bytes; ++i) v |= static_cast<uint64_t>(static_cast<unsigned char>(p[i])) << (8 * i);
    return v;
}

uint32_t checksum(const std::string& s) { return hg::crc32(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }

std::string throughLinks(const std::string& path) {
    std::error_code ec;
    fs::path p = fs::weakly_canonical(fs::u8path(path), ec);
    return ec ? path : p.u8string();
}

}  // namespace

bool hasExtension(const std::string& path, const std::string& extension) {
    std::string e = fs::u8path(path).extension().u8string();
    std::transform(e.begin(), e.end(), e.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    return e == extension;
}

bool isHabadFile(const std::string& path) {
    std::ifstream f(fs::u8path(path), std::ios::binary);
    char magic[8] = {};
    return f.read(magic, 8) && std::memcmp(magic, kMagic, 8) == 0;
}

// ------------------------------------------------------------------ writing
HabadWriter::HabadWriter(const std::string& path, HabadKind kind, size_t pages, uint64_t bytes, bool formatted)
    : file_(throughLinks(path)), pagesLeft_(pages), bytesLeft_(bytes), formatted_(formatted) {
    out_.assign(kMagic, 8);
    put(out_, formatted ? kFormatted : kPlain, 2);
    put(out_, 0, 2);
    put(out_, static_cast<uint8_t>(kind), 4);
    put(out_, pages, 4);
    put(out_, bytes, 8);
    put(out_, checksum(out_), 4);
}

void HabadWriter::page(const RichText& text) {
    if (pagesLeft_ == 0 || text.size() > bytesLeft_ || text.size() > kMaxPage) throw std::runtime_error(tr("The stored pages are damaged."));
    --pagesLeft_;
    bytesLeft_ -= text.size();
    auto part = [&](const std::string& data) {
        put(out_, data.size(), 4);
        put(out_, checksum(data), 4);
        out_ += data;
    };
    part(text.text());
    if (formatted_) part(text.format());
    if (out_.size() < (1u << 18)) return;
    file_.write(out_);
    out_.clear();
}

void HabadWriter::commit() {
    if (pagesLeft_ || bytesLeft_) throw std::runtime_error(tr("The stored pages are damaged."));  // never replace the file with less
    file_.write(out_);
    file_.commit();
}

// ------------------------------------------------------------------ reading
void HabadReader::damaged() const { throw std::runtime_error(format(tr("{path} is damaged."), {{"path", path_}})); }

HabadReader::HabadReader(const std::string& path) : path_(path), in_(fs::u8path(path), std::ios::binary) {
    if (!in_) throw std::runtime_error(format(tr("Could not load file: {error}"), {{"error", path}}));
    std::string h(kHeaderSize, '\0');
    in_.read(&h[0], static_cast<std::streamsize>(h.size()));
    if (in_.gcount() < 8 || h.compare(0, 8, kMagic, 8) != 0)
        throw std::runtime_error(format(tr("{path} is not a binary Haba document."), {{"path", path}}));
    if (!in_ || checksum(h.substr(0, kHeaderSize - 4)) != get(&h[kHeaderSize - 4], 4)) damaged();
    uint64_t kind = get(&h[12], 4);
    uint64_t version = get(&h[8], 2);
    if (version < kPlain || version > kFormatted || (kind != 1 && kind != 2))
        throw std::runtime_error(format(tr("{path} was saved by a newer version of the editor."), {{"path", path}}));
    kind_ = static_cast<HabadKind>(kind);
    formatted_ = version == kFormatted;
    pagesLeft_ = get(&h[16], 4);
    bytesLeft_ = get(&h[20], 8);
}

std::string HabadReader::part(uint64_t most) {
    char head[8];
    if (!in_.read(head, 8)) damaged();
    uint64_t size = get(head, 4);
    if (size > most) damaged();
    std::string data(size, '\0');
    if ((size > 0 && !in_.read(&data[0], static_cast<std::streamsize>(size))) || checksum(data) != get(head + 4, 4)) damaged();
    return data;
}

bool HabadReader::next(RichText& page) {
    if (pagesLeft_ == 0) {
        if (bytesLeft_ != 0 || in_.peek() != std::ifstream::traits_type::eof()) damaged();
        return false;
    }
    page = RichText(part(std::min<uint64_t>(bytesLeft_, kMaxPage)));
    if (formatted_ && !page.setFormat(part(kMaxPage))) damaged();
    --pagesLeft_;
    bytesLeft_ -= page.size();
    return true;
}

// ------------------------------------------------------------------ whole documents
void writeHabad(const std::string& path, HabadKind kind, const std::string& text) {
    std::vector<std::string> pages = paginate(text);
    HabadWriter w(path, kind, pages.size(), text.size());
    for (const auto& p : pages) w.page(p);
    w.commit();
}

std::string readHabad(const std::string& path, HabadKind* kind) {
    HabadReader r(path);
    if (kind) *kind = r.kind();
    std::string text;
    RichText page;
    while (r.next(page)) text += page.text();
    return text;
}

}  // namespace haba
