#include "mag/msm_import.hpp"
#include "mag/editor.hpp"
#include <algorithm>
#include <array>
#include <initializer_list>
#include <bit>
#include <charconv>
#include <cmath>
#include <fstream>
#include <exception>
#include <limits>
#include <numbers>
#include <set>
#include <string_view>

namespace mag {
namespace {
namespace fs = std::filesystem;
constexpr std::size_t maxInput = 64 * 1024 * 1024, maxXml = 16 * 1024 * 1024;
void require(bool ok, const std::string& message) {
    if (!ok) {
        throw std::runtime_error("MSM import: " + message);
    }
}
std::string lower(std::string s) {
    for (auto& c : s) {
        if (c >= 'A' && c <= 'Z') {
            c += 'a' - 'A';
        }
    }
    return s;
}
std::string pathText(const fs::path& p) {
    const auto s = p.generic_u8string();
    return std::string(s.begin(), s.end());
}
std::string readFile(const fs::path& p, std::size_t limit) {
    std::error_code ec;
    const auto size = fs::file_size(p, ec);
    require(!ec && size <= limit, "Cannot read file or file exceeds import limit: " + pathText(p));
    std::ifstream in(p, std::ios::binary);
    std::string bytes(static_cast<std::size_t>(size), '\0');
    require(bool(in.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))),
            "Cannot read " + pathText(p));
    return bytes;
}
struct Reader {
    std::string_view b;
    std::size_t at = 0;
    std::uint32_t u() {
        require(at <= b.size() && b.size() - at >= 4,
                "Truncated BIN at offset " + std::to_string(at));
        std::uint32_t v = 0;
        for (unsigned i = 0; i < 4; ++i) {
            v |= std::uint32_t(static_cast<unsigned char>(b[at++])) << (8 * i);
        }
        return v;
    }
    float f() {
        auto v = std::bit_cast<float>(u());
        require(std::isfinite(v) && std::abs(v) <= 1000000,
                "Invalid numeric key at offset " + std::to_string(at));
        return v;
    }
    std::uint32_t mode() {
        auto v = u();
        require(v == 0 || v == 1 || v == 255,
                "Unsupported key interpolation at offset " + std::to_string(at));
        return v;
    }
    std::string str() {
        auto n = u();
        require(n <= 1024 && at <= b.size() &&
                    ((std::size_t(n) + 3) & ~std::size_t(3)) <= b.size() - at,
                "Invalid string at offset " + std::to_string(at));
        if (!n) {
            return {};
        }
        require(b[at + n - 1] == '\0', "Unterminated BIN string");
        auto s = std::string(b.substr(at, n - 1));
        at += (std::size_t(n) + 3) & ~std::size_t(3);
        require(
            std::none_of(s.begin(), s.end(), [](unsigned char c) { return c < 32 || c == 127; }),
            "Invalid BIN name");
        return s;
    }
};
struct Src {
    std::string name;
    unsigned id;
};
template <class T> struct Timed {
    float time;
    T value;
    bool hold;
};
using Scalar = std::vector<Timed<float>>;
using Names = std::vector<Timed<std::string>>;
struct Layer {
    std::string name;
    unsigned id = 0, parent = 65535, source = 0;
    float px = 0, py = 0;
    Scalar x, y, sx, sy, angle, alpha;
    std::size_t begin = 0, headerEnd = 0, byteEnd = 0;
    Names names;
    std::vector<std::pair<float, unsigned>> colors;
};
struct RawClip {
    std::string name;
    unsigned width, height;
    float loop;
    std::vector<Layer> layers;
    float end = 0;
    std::size_t begin = 0, headerEnd = 0, byteEnd = 0;
};
struct Raw {
    std::vector<Src> sources;
    std::vector<RawClip> clips;
    std::size_t prefixEnd = 0;
    bool tint = false, blend = false, partialLoop = false;
};
void channel(Scalar& c, float time, unsigned mode, float value) {
    if (mode != 255) {
        c.push_back({time, value, mode == 1});
    }
}
std::string safeReference(std::string s) {
    std::replace(s.begin(), s.end(), '\\', '/');
    require(validAssetPath(s), "Unsafe asset reference: " + s);
    return s;
}
Raw parse(std::string_view bytes) {
    Reader r{bytes};
    Raw out;
    auto ns = r.u();
    require(ns > 0 && ns <= 64, "Unsupported source table");
    std::set<unsigned> ids;
    for (unsigned i = 0; i < ns; ++i) {
        auto s = safeReference(r.str());
        require(lower(s).ends_with(".xml"), "Expected an XML source reference");
        auto id = r.u() & 65535;
        r.u(); // Source dimensions and alignment, not the texture dimensions.
        require(ids.insert(id).second, "Duplicate source ID");
        out.sources.push_back({s, id});
    }
    const auto nc = r.u();
    require(nc > 0 && nc < 128, "Invalid animation count");
    out.prefixEnd = r.at;
    std::size_t totalKeys = 0;
    for (unsigned ci = 0; ci < nc; ++ci) {
        RawClip c;
        c.begin = r.at;
        c.name = r.str();
        require(!c.name.empty(), "Empty clip name");
        const auto dim = r.u();
        c.width = dim & 65535;
        c.height = dim >> 16;
        require(c.width > 0 && c.width <= 8192 && c.height > 0 && c.height <= 8192,
                "Invalid stage dimensions");
        c.loop = r.f();
        out.partialLoop |= c.loop > 0;
        require(r.u() <= 1, "Unsupported clip flags");
        const auto count = r.u();
        require(count <= 1024, "Too many layers");
        c.headerEnd = r.at;
        std::set<unsigned> layerIds;
        for (unsigned li = 0; li < count; ++li) {
            Layer l;
            l.begin = r.at;
            l.name = r.str();
            require(!l.name.empty(), "Empty layer name");
            require(r.u() == 1, "Unsupported non-sprite layer type");
            out.blend |= r.u() != 0;
            const auto hierarchy = r.u();
            l.parent = hierarchy & 65535;
            l.id = hierarchy >> 16;
            require(layerIds.insert(l.id).second, "Duplicate layer ID");
            l.source = r.u() & 65535;
            r.u(); // Logical layer width/height; XML defines actual crop geometry.
            l.px = r.f();
            l.py = r.f();
            require(r.str().empty(), "Unsupported layer metadata");
            l.headerEnd = r.at;
            const auto nk = r.u();
            totalKeys += nk;
            require(nk > 0 && nk <= 100000 && totalKeys <= 500000,
                    "Invalid or excessive key count");
            float last = -1;
            for (unsigned ki = 0; ki < nk; ++ki) {
                const auto color = r.u();
                const auto time = r.f();
                require(time >= 0 && time >= last && time <= 1600, "Invalid key time");
                last = time;
                c.end = std::max(c.end, time);
                if (ki == 0) {
                    require(color == 0, "Unsupported initial key layout");
                    const float x = r.f(), y = r.f();
                    const auto pm = r.mode();
                    const float sx = r.f(), sy = r.f();
                    const auto sm = r.mode();
                    const float angle = r.f();
                    const auto am = r.mode();
                    const float alpha = r.f();
                    const auto vm = r.mode();
                    auto name = r.str();
                    channel(l.x, time, pm, x);
                    channel(l.y, time, pm, y);
                    channel(l.sx, time, sm, sx);
                    channel(l.sy, time, sm, sy);
                    channel(l.angle, time, am, angle);
                    channel(l.alpha, time, 0, alpha);
                    if (vm != 255) {
                        l.names.push_back({time, std::move(name), vm == 1});
                    }
                } else {
                    out.tint |= color != 0xffffffffu;
                    if (color != 0xffffffffu) {
                        l.colors.emplace_back(time, color);
                    }
                    const auto pm = r.mode();
                    const float x = r.f(), y = r.f();
                    const auto sm = r.mode();
                    const float sx = r.f(), sy = r.f();
                    const auto am = r.mode();
                    const float angle = r.f();
                    const auto om = r.mode();
                    const float alpha = r.f();
                    const auto vm = r.mode();
                    if (vm == 255) {
                        require(r.u() == 1 && r.str().empty(),
                                "Unsupported unchanged-sprite record");
                    } else {
                        l.names.push_back({time, r.str(), vm == 1});
                    }
                    channel(l.x, time, pm, x);
                    channel(l.y, time, pm, y);
                    channel(l.sx, time, sm, sx);
                    channel(l.sy, time, sm, sy);
                    channel(l.angle, time, am, angle);
                    channel(l.alpha, time, om, alpha);
                }
            }
            require(r.u() == 0xffffffffu,
                    "Unsupported layer trailer (possibly a different MSM BIN revision)");
            l.byteEnd = r.at;
            c.layers.push_back(std::move(l));
        }
        c.byteEnd = r.at;
        out.clips.push_back(std::move(c));
    }
    require(r.at == bytes.size(), "Unexpected trailing BIN data (unsupported revision)");
    return out;
}
// Resolve only relative paths inside the selected BIN folder, XML folder or known data roots.
// The Steam layout has exact sibling folders; no broad filesystem search is necessary.
bool regular(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}
std::vector<fs::path> roots(const fs::path& bin, const fs::path& hint, const fs::path& xml = {}) {
    std::vector<fs::path> out;
    auto add = [&](fs::path p) {
        if (!p.empty() && std::find(out.begin(), out.end(), p) == out.end()) {
            out.push_back(std::move(p));
        }
    };
    add(bin.parent_path());
    if (!xml.empty()) {
        add(xml.parent_path());
    }
    for (auto p : {bin.parent_path(), xml.parent_path()}) {
        if (p.empty()) {
            continue;
        }
        if (lower(pathText(p.filename())) == "xml_bin" ||
            lower(pathText(p.filename())) == "xml_resources") {
            add(p.parent_path());
        }
    }
    add(hint);
    return out;
}
fs::path resolve(const std::string& name, MsmAssetKind kind,
                 const std::vector<fs::path>& directories,
                 const std::map<std::string, fs::path>& overrides, bool preferAvif = true) {
    if (auto it = overrides.find(name); it != overrides.end()) {
        if (regular(it->second)) {
            return fs::absolute(it->second).lexically_normal();
        }
        throw MsmAssetError(kind, name, "Selected file does not exist: " + pathText(it->second));
    }
    const auto safe = safeReference(name);
    const auto relative = fs::path(std::u8string(safe.begin(), safe.end()));
    std::vector<fs::path> candidates;
    for (const auto& root : directories) {
        candidates.push_back(root / relative);
        candidates.push_back(root / relative.filename());
        if (kind == MsmAssetKind::Xml) {
            candidates.push_back(root / "xml_resources" / relative);
            candidates.push_back(root / "xml" / relative);
        } else {
            candidates.push_back(root / "gfx" / "monsters" / relative.filename());
        }
    }
    // Steam XML often retains a .png path even after the actual atlas moved to AVIF.
    if (preferAvif && kind == MsmAssetKind::Texture &&
        lower(pathText(relative.extension())) == ".png") {
        for (auto p : candidates) {
            p.replace_extension(".avif");
            if (regular(p)) {
                return fs::absolute(p).lexically_normal();
            }
        }
    }
    for (const auto& p : candidates) {
        if (regular(p)) {
            return fs::absolute(p).lexically_normal();
        }
    }
    throw MsmAssetError(kind, name, "Could not locate " + name);
}
using Attr = std::map<std::string, std::string>;
std::string decodeAttr(std::string_view s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') {
            out += s[i];
            continue;
        }
        auto e = s.find(';', i + 1);
        require(e != s.npos && e - i <= 6, "Unsupported XML entity");
        auto ent = s.substr(i, e - i + 1);
        if (ent == "&amp;") {
            out += '&';
        } else if (ent == "&quot;") {
            out += '"';
        } else if (ent == "&apos;") {
            out += '\'';
        } else if (ent == "&lt;") {
            out += '<';
        } else if (ent == "&gt;") {
            out += '>';
        } else {
            require(false, "Unsupported XML entity");
        }
        i = e;
    }
    return out;
}
bool space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}
Attr attributes(std::string_view s) {
    Attr a;
    std::size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && space(s[i])) {
            ++i;
        }
        if (i == s.size() || s[i] == '/') {
            break;
        }
        auto start = i;
        while (i < s.size() && !space(s[i]) && s[i] != '=') {
            ++i;
        }
        require(i > start, "Invalid XML attribute");
        auto key = std::string(s.substr(start, i - start));
        while (i < s.size() && space(s[i])) {
            ++i;
        }
        require(i < s.size() && s[i++] == '=', "Invalid XML attribute");
        while (i < s.size() && space(s[i])) {
            ++i;
        }
        require(i < s.size() && (s[i] == '"' || s[i] == '\''), "Unquoted XML attribute");
        auto quote = s[i++];
        auto end = s.find(quote, i);
        require(end != s.npos, "Unterminated XML attribute");
        require(a.emplace(std::move(key), decodeAttr(s.substr(i, end - i))).second,
                "Duplicate XML attribute");
        i = end + 1;
    }
    return a;
}
std::string attr(const Attr& a, const char* name, std::string fallback = {}) {
    auto it = a.find(name);
    return it == a.end() ? std::move(fallback) : it->second;
}
float number(const Attr& a, const char* name, float fallback = 0) {
    auto it = a.find(name);
    if (it == a.end()) {
        return fallback;
    }
    float f = 0;
    const auto& s = it->second;
    auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), f);
    require(ec == std::errc{} && end == s.data() + s.size() && std::isfinite(f) &&
                std::abs(f) <= 1000000,
            "Invalid XML number: " + std::string(name));
    return f;
}
unsigned integer(const Attr& a, const char* name) {
    float v = number(a, name);
    require(v >= 0 && v <= 8192 && v == std::floor(v),
            "Invalid XML crop/dimension: " + std::string(name));
    return static_cast<unsigned>(v);
}
struct Region {
    std::string name;
    Crop crop;
    float ox = 0, oy = 0;
    bool rotated = false;
};
struct SheetInfo {
    Atlas atlas;
    float scale = 1;
    std::map<std::string, Region> regions;
    bool polygon = false;
};
std::string spriteName(std::string n) {
    n = lower(std::move(n));
    if (n.ends_with(".png")) {
        n.resize(n.size() - 4);
    }
    return n;
}
SheetInfo readAtlas(const fs::path& xml, const fs::path& bin, const MsmOptions& options,
                    const MsmImageSize& imageSize, Project& project) {
    const auto bytes = readFile(xml, maxXml);
    std::string_view s = bytes;
    SheetInfo sheet;
    std::string image;
    std::size_t at = 0;
    while ((at = s.find('<', at)) != s.npos) {
        if (s.substr(at, 4) == "<!--") {
            auto e = s.find("-->", at + 4);
            require(e != s.npos, "Unterminated XML comment");
            at = e + 3;
            continue;
        }
        if (s.substr(at, 2) == "<?") {
            auto e = s.find("?>", at + 2);
            require(e != s.npos, "Invalid XML declaration");
            at = e + 2;
            continue;
        }
        require(s.substr(at, 2) != "<!", "XML declarations/DTD are not supported");
        auto end = at + 1;
        char quote = 0;
        for (; end < s.size(); ++end) {
            char c = s[end];
            if (quote) {
                if (c == quote) {
                    quote = 0;
                }
            } else if (c == '"' || c == '\'') {
                quote = c;
            } else if (c == '>') {
                break;
            }
        }
        require(end < s.size(), "Unterminated XML element");
        auto body = s.substr(at + 1, end - at - 1);
        at = end + 1;
        auto split = body.find_first_of(" \t\r\n/");
        auto tag = body.substr(0, split);
        if (tag == "TextureAtlas") {
            require(image.empty(), "Multiple atlas roots");
            auto a = attributes(body.substr(tag.size()));
            image = safeReference(attr(a, "imagePath"));
            sheet.atlas.path = image;
            sheet.atlas.width = integer(a, "width");
            sheet.atlas.height = integer(a, "height");
            require(sheet.atlas.width && sheet.atlas.height, "Missing XML texture dimensions");
            sheet.scale = lower(attr(a, "hires")) == "true" ? 0.5f : 1.0f;
        } else if (tag == "sprite" || tag == "SubTexture") {
            require(!image.empty(), "Sprite outside TextureAtlas");
            auto a = attributes(body.substr(tag.size()));
            auto name = attr(a, "n", attr(a, "name"));
            require(!name.empty() && name.size() <= 1024 && sheet.regions.size() < 10000,
                    "Invalid sprite name/count");
            Region r;
            r.name = name;
            r.crop = {integer(a, "x"), integer(a, "y"), integer(a, tag == "sprite" ? "w" : "width"),
                      integer(a, tag == "sprite" ? "h" : "height")};
            r.ox = number(a, "oX", -number(a, "frameX"));
            r.oy = number(a, "oY", -number(a, "frameY"));
            r.rotated = lower(attr(a, "r", attr(a, "rotated"))) == "y" ||
                        lower(attr(a, "rotated")) == "true";
            require(r.crop.width && r.crop.height && r.crop.x <= sheet.atlas.width &&
                        r.crop.y <= sheet.atlas.height &&
                        r.crop.width <= sheet.atlas.width - r.crop.x &&
                        r.crop.height <= sheet.atlas.height - r.crop.y,
                    "Crop outside XML atlas: " + name);
            require(sheet.regions.emplace(spriteName(name), r).second,
                    "Duplicate sprite name: " + name);
        } else if (tag == "vertices" || tag == "verticesUV" || tag == "triangles") {
            sheet.polygon = true;
        }
    }
    require(!image.empty() && !sheet.regions.empty(), "No TextureAtlas sprites found");
    auto file = resolve(image, MsmAssetKind::Texture, roots(bin, options.dataRoot, xml),
                        options.textureOverrides);
    auto probe = [&](const fs::path& selected) {
        std::pair<unsigned, unsigned> size;
        try {
            size = imageSize(selected);
        } catch (const std::exception& e) {
            throw MsmAssetError(MsmAssetKind::Texture, image,
                                "Cannot decode " + pathText(selected) + ": " + e.what());
        }
        if (size.first != sheet.atlas.width || size.second != sheet.atlas.height) {
            throw MsmAssetError(MsmAssetKind::Texture, image,
                                "XML requires " + std::to_string(sheet.atlas.width) + " x " +
                                    std::to_string(sheet.atlas.height) + " px; selected image is " +
                                    std::to_string(size.first) + " x " +
                                    std::to_string(size.second) + " px.");
        }
    };
    try {
        probe(file);
    } catch (const MsmAssetError&) {
        // A damaged or wrong-sized AVIF should not block a valid original PNG.
        if (options.textureOverrides.contains(image) ||
            lower(pathText(file.extension())) != ".avif" || !lower(image).ends_with(".png")) {
            throw;
        }
        auto firstError = std::current_exception();
        try {
            auto png = resolve(image, MsmAssetKind::Texture, roots(bin, options.dataRoot, xml),
                               options.textureOverrides, false);
            probe(png);
            file = std::move(png);
        } catch (const MsmAssetError&) {
            std::rethrow_exception(firstError);
        }
    }
    project.textureSources[sheet.atlas.path] = pathText(file);
    return sheet;
}
float sample(const Scalar& c, float t, float fallback) {
    if (c.empty()) {
        return fallback;
    }
    auto next = std::upper_bound(c.begin(), c.end(), t + 0.00005f,
                                 [](float val, const auto& key) { return val < key.time; });
    if (next == c.begin()) {
        return next->value;
    }
    auto& a = *std::prev(next);
    if (next == c.end() || a.hold || next->time <= a.time) {
        return a.value;
    }
    return std::lerp(a.value, next->value,
                     std::clamp((t - a.time) / (next->time - a.time), 0.0f, 1.0f));
}
struct NumberedName {
    std::string prefix;
    unsigned index = 0, digits = 0;
};
std::optional<NumberedName> numbered(const std::string& name) {
    auto normalized = spriteName(name);
    auto pos = normalized.size();
    while (pos > 0 && normalized[pos - 1] >= '0' && normalized[pos - 1] <= '9') {
        --pos;
    }
    if (pos == normalized.size() || pos == 0 || normalized.size() - pos > 6) {
        return {};
    }
    unsigned index = 0;
    auto [end, ec] =
        std::from_chars(normalized.data() + pos, normalized.data() + normalized.size(), index);
    if (ec != std::errc{} || end != normalized.data() + normalized.size()) {
        return {};
    }
    return NumberedName{normalized.substr(0, pos), index,
                        static_cast<unsigned>(normalized.size() - pos)};
}
std::string numberedName(const NumberedName& n, unsigned value) {
    std::string suffix = std::to_string(value);
    if (suffix.size() < n.digits) {
        suffix.insert(0, n.digits - suffix.size(), '0');
    }
    return n.prefix + suffix;
}
std::string sampleName(const Names& c, float t, const SheetInfo& sheet) {
    if (c.empty()) {
        return {};
    }
    auto next = std::upper_bound(c.begin(), c.end(), t + 0.00005f,
                                 [](float val, const auto& key) { return val < key.time; });
    if (next == c.begin()) {
        return spriteName(next->value);
    }
    auto& prev = *std::prev(next);
    if (!prev.hold && next != c.end() && next->time > prev.time) {
        auto a = numbered(prev.value), b = numbered(next->value);
        if (a && b && a->prefix == b->prefix && a->index != b->index) {
            const auto span = int(b->index) - int(a->index);
            auto advance =
                std::min(std::abs(span) - 1,
                         int(std::clamp((t - prev.time) / (next->time - prev.time), 0.0f, 1.0f) *
                             std::abs(span)));
            auto candidate = numberedName(
                *a, static_cast<unsigned>(int(a->index) + (span > 0 ? advance : -advance)));
            if (sheet.regions.contains(candidate)) {
                return candidate;
            }
        }
    }
    return spriteName(prev.value);
}
bool same(const Pose& a, const Pose& b) {
    return a.x == b.x && a.y == b.y && a.rotation == b.rotation && a.scaleX == b.scaleX &&
           a.scaleY == b.scaleY && a.opacity == b.opacity;
}
void key(KeyTrack& track, std::size_t frame, std::optional<Pose> pose) {
    if (!track.empty()) {
        const auto& prev = track.rbegin()->second;
        if (!prev && !pose) {
            return;
        }
        if (prev && pose && same(*prev, *pose)) {
            return;
        }
    }
    track[frame] = pose;
    track.curves[frame] = {Ease::Hold};
}
std::string unique(std::set<std::string>& used, std::string s) {
    if (s.size() > 950) {
        s.resize(950);
    }
    auto base = s;
    for (unsigned i = 2; !used.insert(s).second; ++i) {
        s = base + " " + std::to_string(i);
    }
    return s;
}
// MSM's source channels are independent; the MAG pose track uses one easing
// curve for all channels. Fit and verify against every sampled frame, splitting
// where a shared curve cannot reproduce the original motion.
constexpr std::array<double, 6> curveTolerance{0.15, 0.15, 0.001, 0.001, 0.001, 0.001};
std::array<double, 6> channels(const Pose& p) {
    return {p.x, p.y, p.rotation, p.scaleX, p.scaleY, p.opacity};
}
double poseError(const Pose& a, const Pose& b) {
    const auto x = channels(a), y = channels(b);
    double error = 0;
    for (unsigned i = 0; i < x.size(); ++i) {
        error = std::max(error, std::abs(x[i] - y[i]) / curveTolerance[i]);
    }
    return error;
}
KeyTrack fitTrack(const KeyTrack& source, std::size_t frameCount,
                  const std::set<std::size_t>& hardCuts) {
    if (source.size() < 3 || frameCount < 3) {
        return source;
    }
    std::vector<std::optional<Pose>> samples(frameCount);
    auto next = source.begin();
    auto pose = next->second;
    for (std::size_t i = 0; i < frameCount; ++i) {
        while (next != source.end() && next->first <= i) {
            pose = next->second;
            ++next;
        }
        samples[i] = pose;
    }
    KeyTrack out;
    auto add = [&](std::size_t frame, Curve curve = {}) {
        out[frame] = samples[frame];
        out.curves[frame] = curve;
    };
    auto fit = [&](auto&& self, std::size_t lo, std::size_t hi, int depth) -> void {
        if (lo == hi) {
            add(lo, {Ease::Hold});
            return;
        }
        if (hi == lo + 1) {
            add(lo, {Ease::Linear});
            add(hi);
            return;
        }
        const auto& a = *samples[lo];
        const auto& b = *samples[hi];
        auto evaluate = [&](const Curve& curve) {
            double worst = 0;
            std::size_t at = lo + (hi - lo) / 2;
            for (auto f = lo + 1; f < hi; ++f) {
                const auto t = float(f - lo) / float(hi - lo);
                const auto error = poseError(interpolate(a, b, easeValue(curve, t)), *samples[f]);
                if (error > worst) {
                    worst = error;
                    at = f;
                }
            }
            return std::pair{worst, at};
        };
        Curve best{Ease::Linear};
        auto [error, split] = evaluate(best);
        if (error > 1) {
            // Fit cubic progress with fixed linear time handles and two free
            // value handles, weighted by the per-channel error budget.
            const auto start = channels(a), end = channels(b);
            double aa = 0, ab = 0, bb = 0, ay = 0, by = 0;
            for (auto f = lo + 1; f < hi; ++f) {
                const double t = double(f - lo) / double(hi - lo), u = 1 - t;
                const double h1 = 3 * u * u * t, h2 = 3 * u * t * t, base = t * t * t;
                const auto target = channels(*samples[f]);
                for (unsigned c = 0; c < start.size(); ++c) {
                    const auto delta = (end[c] - start[c]) / curveTolerance[c];
                    const auto residual = (target[c] - start[c]) / curveTolerance[c] - delta * base;
                    const auto x = delta * h1, y = delta * h2;
                    aa += x * x;
                    ab += x * y;
                    bb += y * y;
                    ay += x * residual;
                    by += y * residual;
                }
            }
            const auto det = aa * bb - ab * ab;
            if (det > 1e-12 && std::isfinite(det)) {
                Curve bezier{Ease::Bezier};
                bezier.x1 = 1.0f / 3;
                bezier.x2 = 2.0f / 3;
                bezier.y1 = float(std::clamp((ay * bb - by * ab) / det, -2.0, 3.0));
                bezier.y2 = float(std::clamp((by * aa - ay * ab) / det, -2.0, 3.0));
                auto [candidate, at] = evaluate(bezier);
                if (candidate < error) {
                    best = bezier;
                    error = candidate;
                    split = at;
                }
            }
        }
        if (error <= 1) {
            if (same(a, b)) {
                best = {Ease::Hold};
            }
            add(lo, best);
            add(hi);
            return;
        }
        // Bound pathological tracks. Adjacent keys always reproduce exact samples.
        if (depth >= 20) {
            for (auto f = lo; f <= hi; ++f) {
                add(f, {Ease::Hold});
            }
            return;
        }
        const auto minimum = std::max<std::size_t>(1, (hi - lo) / 8);
        split = std::clamp(split, lo + minimum, hi - minimum);
        self(self, lo, split, depth + 1);
        self(self, split, hi, depth + 1);
    };
    for (std::size_t begin = 0; begin < frameCount;) {
        std::size_t end = begin + 1;
        while (end < frameCount && samples[end].has_value() == samples[begin].has_value()) {
            ++end;
        }
        if (!samples[begin]) {
            add(begin, {Ease::Hold});
        } else {
            auto at = begin;
            for (auto cut = hardCuts.upper_bound(begin); cut != hardCuts.end() && *cut < end;
                 ++cut) {
                fit(fit, at, *cut - 1, 0);
                add(*cut - 1, {Ease::Hold});
                at = *cut;
            }
            fit(fit, at, end - 1, 0);
            // Constant trailing run needs no extra endpoint key.
            if (out.size() >= 2 && out.rbegin()->first == end - 1) {
                auto last = std::prev(out.end()), prev = std::prev(last);
                if (prev->second && last->second && same(*prev->second, *last->second)) {
                    out.curves[prev->first] = {Ease::Hold};
                    out.curves.erase(last->first);
                    out.erase(last);
                }
            }
        }
        begin = end;
    }
    // No benefit? Keep exact discrete source keys. If a fit is accepted, verify
    // actual MAG interpolation, including hidden transitions, not just our model.
    if (out.size() >= source.size()) {
        return source;
    }
    auto left = out.begin(), right = std::next(left);
    for (std::size_t f = 0; f < frameCount; ++f) {
        while (right != out.end() && right->first <= f) {
            left = right;
            ++right;
        }
        auto actual = left->second;
        if (actual && right != out.end() && right->second) {
            actual = sampleSegment(out, left, right, f);
        }
        if (bool(actual) != bool(samples[f]) ||
            (actual && poseError(*actual, *samples[f]) > 1.00001)) {
            return source;
        }
    }
    return out;
}
void addCuts(std::set<std::size_t>& cuts, const Scalar& track, unsigned fps, std::size_t frames) {
    for (std::size_t i = 1; i < track.size(); ++i) {
        if (!track[i - 1].hold || track[i - 1].value == track[i].value) {
            continue;
        }
        // Consecutive native frame samples often use Hold even for smooth motion.
        // There is no unsampled interval to preserve between adjacent samples;
        // the bounded fitter still checks every frame (and retains sharp jumps).
        if (track[i].time - track[i - 1].time <= 1.01f / fps) {
            continue;
        }
        const auto frame =
            std::clamp(std::ceil(double(track[i].time) * fps - 0.003), 0.0, double(frames - 1));
        cuts.insert(static_cast<std::size_t>(frame));
    }
}
std::size_t authoredKeys(const Animation& a) {
    std::size_t count = 0;
    for (const auto& t : a.boneKeys) {
        count += t.size();
    }
    for (const auto& t : a.spriteKeys) {
        count += t.size();
    }
    return count;
}
void simplifyMsm(Clip& clip, const RawClip& raw, const std::vector<unsigned>& layerBones) {
    auto& a = clip.animation;
    std::vector<std::set<std::size_t>> alphaCuts(a.bones.size());
    for (std::size_t i = 0; i < raw.layers.size(); ++i) {
        auto bi = layerBones[i];
        const auto& l = raw.layers[i];
        std::set<std::size_t> cuts;
        for (auto channel : {&l.x, &l.y, &l.sx, &l.sy, &l.angle}) {
            addCuts(cuts, *channel, a.fps, a.frames.size());
        }
        addCuts(alphaCuts[bi], l.alpha, a.fps, a.frames.size());
        a.boneKeys[bi] = fitTrack(a.boneKeys[bi], a.frames.size(), cuts);
        bakeTrack(a, {true, bi}, a.boneKeys[bi]);
    }
    for (unsigned i = 0; i < a.sprites.size(); ++i) {
        a.spriteKeys[i] = fitTrack(a.spriteKeys[i], a.frames.size(), alphaCuts[a.sprites[i].bone]);
        bakeTrack(a, {false, i}, a.spriteKeys[i]);
    }
}
bool containsAny(const std::string& name, std::initializer_list<std::string_view> words) {
    auto normalized = lower(name);
    return std::any_of(words.begin(), words.end(),
                       [&](auto w) { return normalized.find(w) != std::string::npos; });
}
// Gather native artwork names before converting any clip. A native layer's
// texture source is fixed, so only share names within the same source + layer.
std::set<std::string> layerArtwork(const Layer& l, const SheetInfo& sheet) {
    std::set<std::string> names;
    for (const auto& k : l.names) {
        if (!k.value.empty()) {
            names.insert(spriteName(k.value));
        }
    }
    for (std::size_t k = 1; k < l.names.size(); ++k) {
        if (l.names[k - 1].hold) {
            continue;
        }
        auto first = numbered(l.names[k - 1].value), last = numbered(l.names[k].value);
        if (!first || !last || first->prefix != last->prefix) {
            continue;
        }
        const auto lo = std::min(first->index, last->index),
                   hi = std::max(first->index, last->index);
        if (hi - lo <= 1000) {
            for (auto index = lo; index <= hi; ++index) {
                auto name = numberedName(*first, index);
                if (sheet.regions.contains(name)) {
                    names.insert(std::move(name));
                }
            }
        }
    }
    return names;
}
using LayerIdentity = std::pair<unsigned, std::string>;
struct SharedDial {
    std::set<std::string> artwork;
    std::vector<std::string> states; // Empty string is the hidden state.
    std::optional<std::string> neutral;
    bool hidden = false;
};
using DialCatalog = std::map<LayerIdentity, SharedDial>;
using DialBindings = std::map<unsigned, const SharedDial*>;
DialCatalog collectDials(const Raw& raw, const std::vector<SheetInfo>& sheets,
                         const std::map<unsigned, unsigned>& sourceIndex) {
    DialCatalog result;
    std::set<LayerIdentity> ambiguous;
    // Default pose uses the first nonempty Idle (or first nonempty clip).
    std::size_t preferred = 0;
    for (std::size_t i = 0; i < raw.clips.size(); ++i) {
        if (!raw.clips[i].layers.empty()) {
            preferred = i;
            break;
        }
    }
    for (std::size_t i = 0; i < raw.clips.size(); ++i) {
        if (!raw.clips[i].layers.empty() && lower(raw.clips[i].name) == "idle") {
            preferred = i;
            break;
        }
    }
    for (std::size_t ci = 0; ci < raw.clips.size(); ++ci) {
        const auto& c = raw.clips[ci];
        std::map<std::string, unsigned> counts;
        for (const auto& l : c.layers) {
            ++counts[l.name];
        }
        for (const auto& l : c.layers) {
            const LayerIdentity id{l.source, l.name};
            // Duplicate names cannot be matched reliably across clips. Leave
            // them as independent local dials instead of conflating artwork.
            if (counts[l.name] != 1) {
                ambiguous.insert(id);
                result.erase(id);
                continue;
            }
            if (ambiguous.contains(id)) {
                continue;
            }
            auto si = sourceIndex.find(l.source);
            require(si != sourceIndex.end(), "Unknown texture source ID");
            const auto& sheet = sheets[si->second];
            auto& dial = result[id];
            const auto artwork = layerArtwork(l, sheet);
            for (const auto& name : artwork) {
                if (sheet.regions.contains(name)) {
                    dial.artwork.insert(name);
                }
            }
            // Existing dial serialization limits one dial to 1024 effects.
            // Oversized groups remain local, rather than expanding every clip.
            if (dial.artwork.size() > 1024) {
                ambiguous.insert(id);
                result.erase(id);
                continue;
            }
            const auto first = sampleName(l.names, 0, sheet);
            const bool invisible = !sheet.regions.contains(first) || sample(l.alpha, 0, 100) <= 0;
            if (!dial.neutral || ci == preferred) {
                dial.neutral = invisible ? "" : first;
            }
            // Include a hidden slot across ALL clips if any native state can
            // disappear. Tiny alpha also accounts for curve-fitting tolerance.
            dial.hidden |= invisible ||
                           std::any_of(l.names.begin(), l.names.end(),
                                       [&](const auto& k) {
                                           return !sheet.regions.contains(spriteName(k.value));
                                       }) ||
                           std::any_of(l.alpha.begin(), l.alpha.end(),
                                       [](const auto& k) { return k.value <= 0.101f; });
        }
    }
    for (auto it = result.begin(); it != result.end();) {
        auto& dial = it->second;
        if (ambiguous.contains(it->first) || dial.artwork.size() < 2 ||
            dial.artwork.size() > 1024) {
            it = result.erase(it);
            continue;
        }
        dial.states.assign(dial.artwork.begin(), dial.artwork.end());
        if (dial.hidden) {
            dial.states.emplace_back();
        }
        auto neutral = std::find(dial.states.begin(), dial.states.end(), *dial.neutral);
        if (neutral != dial.states.end()) {
            std::rotate(dial.states.begin(), neutral, std::next(neutral));
        }
        ++it;
    }
    return result;
}
// Each existing layer is a mutually exclusive sprite switch. Encode observed
// states into one dial, with adjacent keys at transitions to avoid an unintended
// interpolation through intermediate expressions.
void inferMsmDials(Clip& clip, const std::vector<Pose>& references, bool rest,
                   const DialBindings& bindings = {},
                   const std::vector<std::string>& resources = {}) {
    auto& a = clip.animation;
    std::vector<std::vector<unsigned>> groups(a.bones.size());
    for (unsigned i = 0; i < a.sprites.size(); ++i) {
        groups[a.sprites[i].bone].push_back(i);
    }
    for (unsigned bone = 0; bone < groups.size(); ++bone) {
        auto variants = groups[bone];
        if (variants.size() < 2 || variants.size() > 1024 || clip.smart.size() >= 128) {
            continue;
        }
        std::vector<unsigned> states(a.frames.size(), noBone);
        std::vector<std::optional<Pose>> first(a.sprites.size());
        std::vector<bool> variable(a.sprites.size());
        bool invalid = false;
        for (std::size_t f = 0; f < a.frames.size(); ++f) {
            for (const auto& spr : a.frames[f].sprites) {
                if (a.sprites[spr.sprite].bone != bone || spr.pose.opacity <= 0) {
                    continue;
                }
                if (states[f] != noBone) {
                    invalid = true;
                    break;
                }
                states[f] = spr.sprite;
                auto& p = first[spr.sprite];
                if (!p) {
                    p = spr.pose;
                } else if (!same(*p, spr.pose)) {
                    variable[spr.sprite] = true;
                }
            }
            if (invalid) {
                break;
            }
        }
        if (invalid) {
            continue;
        }
        unsigned swaps = 0;
        for (std::size_t f = 1; f < states.size(); ++f) {
            swaps += states[f] != states[f - 1];
        }
        const bool expression =
            containsAny(a.bones[bone].name,
                        {"mouth", "eye", "blink", "lid", "face", "brow", "hand", "expression"});
        auto binding = bindings.find(bone);
        if (binding != bindings.end()) {
            // Remap the project-wide artwork order to this clip's local sprite IDs.
            // A clip starting on the second expression must key that value, not
            // redefine zero and all the visibility thresholds.
            std::map<std::string, unsigned> byName;
            for (auto id : variants) {
                byName.emplace(spriteName(resources.at(id)), id);
            }
            variants.clear();
            for (const auto& state : binding->second->states) {
                if (state.empty()) {
                    variants.push_back(noBone);
                } else {
                    variants.push_back(byName.at(state));
                }
            }
            // In case numerical fitting introduced a fully hidden sample, keep
            // the original track rather than changing the shared state ordering.
            if (std::any_of(states.begin(), states.end(), [&](auto state) {
                    return std::find(variants.begin(), variants.end(), state) == variants.end();
                })) {
                continue;
            }
        } else {
            if (!rest && swaps < 2 && !(expression && variants.size() >= 2 && swaps >= 1)) {
                continue;
            }
            if (std::find(states.begin(), states.end(), noBone) != states.end()) {
                variants.push_back(noBone);
            }
            auto neutral = std::find(variants.begin(), variants.end(), states.front());
            if (neutral == variants.end()) {
                continue;
            }
            std::rotate(variants.begin(), neutral, std::next(neutral));
        }
        auto value = [&](unsigned id) {
            return float(std::find(variants.begin(), variants.end(), id) - variants.begin()) /
                   float(variants.size() - 1);
        };
        SmartControl dial;
        dial.name = a.bones[bone].name + " variants";
        dial.keys = {{0, value(states[0])}};
        for (std::size_t f = 1; f < states.size(); ++f) {
            if (states[f] != states[f - 1]) {
                if (f > 1) {
                    dial.keys[f - 1] = value(states[f - 1]);
                }
                dial.keys[f] = value(states[f]);
            }
        }
        for (unsigned id : variants) {
            if (id == noBone) {
                continue; // A gap is represented by no active interval.
            }
            SmartEffect effect;
            effect.target = a.sprites[id].name;
            effect.visibility = 3;
            effect.reference = first[id].value_or(references.at(id));
            if (effect.reference.opacity <= 0) {
                effect.reference.opacity = 1;
            }
            const auto index =
                double(std::find(variants.begin(), variants.end(), id) - variants.begin());
            const auto denominator = double(variants.size() - 1);
            // Adjacent intervals share the exact same rounded boundary.
            effect.rangeStart = float(std::max(0.0, (index - 0.5) / denominator));
            effect.rangeEnd = float(std::min(1.0, (index + 0.5) / denominator));
            dial.effects.push_back(effect);
            if (!variable[id]) {
                // The dial is the sole visibility track for fixed artwork.
                a.spriteKeys[id] = {{0, std::nullopt}};
                a.spriteKeys[id].curves[0] = {Ease::Hold};
                bakeTrack(a, {false, id}, a.spriteKeys[id]);
            }
        }
        clip.smart.push_back(std::move(dial));
    }
}
// Conservative two-link IK inference. Do not add bones or alter the source
// hierarchy, because native BIN export depends on its original indices.
void inferMsmIk(Clip& clip, bool rest) {
    auto& a = clip.animation;
    const std::size_t n = a.frames.size();
    if (!n || (!rest && n < 4)) {
        return;
    }
    std::set<unsigned> claimed;
    const double drift = std::clamp(double(std::min(a.width, a.height)) * 0.0005, 0.15, 0.55);
    const auto minFrames =
        std::max<std::size_t>(4, static_cast<std::size_t>(std::ceil(a.fps * 0.12)));
    for (unsigned tip = 0; tip < a.bones.size(); ++tip) {
        if (a.bones[tip].parent == noBone) {
            continue;
        }
        const auto mid = a.bones[tip].parent, root = a.bones[mid].parent;
        if (root == noBone || claimed.contains(root) || claimed.contains(mid) ||
            claimed.contains(tip)) {
            continue;
        }
        // Do not infer nested or overlapping rotating chains that would solve
        // differently when both are enabled, even if each matches on its own.
        auto ancestorOf = [&](unsigned ancestor, unsigned child) {
            for (auto at = child; at != noBone; at = a.bones[at].parent) {
                if (at == ancestor) {
                    return true;
                }
            }
            return false;
        };
        if (std::any_of(claimed.begin(), claimed.end(), [&](unsigned other) {
                return ancestorOf(other, root) || ancestorOf(root, other);
            })) {
            continue;
        }
        const auto named = containsAny(a.bones[tip].name, {"foot", "ankle", "toe", "heel", "hand",
                                                           "claw", "anchor", "target", "ik"});
        const auto limb = [&](unsigned id) {
            return containsAny(a.bones[id].name,
                               {"leg", "arm", "knee", "elbow", "limb", "shin", "thigh"});
        };
        const bool explicitTarget =
            containsAny(a.bones[tip].name, {"anchor", "target", " ik", "ik_"}) ||
            lower(a.bones[tip].name).starts_with("ik ");
        // A foot may have toe or decorative children. Explicitly named IK
        // anchors can also be attached to generically named source bones.
        if (!named || (!explicitTarget && (!limb(mid) || !limb(root)))) {
            continue;
        }
        std::vector<Pose> targets;
        targets.reserve(n);
        for (const auto& f : a.frames) {
            targets.push_back(footTarget(a, f, tip));
        }
        KeyTrack pins;
        for (std::size_t start = 0; start < n;) {
            std::size_t end = start + 1;
            const auto pin = targets[start];
            while (end < n && targets[end].opacity == pin.opacity &&
                   std::hypot(targets[end].x - pin.x, targets[end].y - pin.y) <= drift) {
                ++end;
            }
            if (rest || end - start >= minFrames) {
                bool moving = rest, valid = true;
                const auto& original = a.frames[start].bones;
                for (auto f = start; f < end; ++f) {
                    const auto& bones = a.frames[f].bones;
                    moving |= std::abs(bones[root].rotation - original[root].rotation) > 0.01f ||
                              std::abs(bones[mid].rotation - original[mid].rotation) > 0.01f ||
                              std::hypot(bones[root].x - original[root].x,
                                         bones[root].y - original[root].y) > 0.5f;
                    // No stretchy, singular or sheared layers are automatically constrained.
                    const auto& u = bones[root];
                    if (u.scaleX <= 0.00001f || std::abs(u.scaleX - u.scaleY) >= 0.00001f ||
                        std::hypot(bones[mid].x, bones[mid].y) < 1e-4 ||
                        std::hypot(bones[tip].x, bones[tip].y) < 1e-4) {
                        valid = false;
                        break;
                    }
                }
                if (moving && valid) {
                    try {
                        for (auto f = start; f < end; ++f) {
                            const auto result =
                                solveIK(a, f, tip, pin.x, pin.y, pin.opacity > 0.5f);
                            const auto& bones = a.frames[f].bones;
                            // Check reconstructed angles and geometry against the authored motion.
                            auto compatible = [](const Pose& p, const Pose& q) {
                                return std::abs(p.rotation - q.rotation) <= 0.008f &&
                                       std::abs(p.x - q.x) <= 0.1f && std::abs(p.y - q.y) <= 0.1f &&
                                       std::abs(p.scaleX - q.scaleX) <= 0.001f &&
                                       std::abs(p.scaleY - q.scaleY) <= 0.001f;
                            };
                            if (!result.reachable || !compatible(result.root, bones[root]) ||
                                !compatible(result.middle, bones[mid])) {
                                valid = false;
                                break;
                            }
                        }
                    } catch (const std::exception&) {
                        valid = false;
                    }
                    if (valid) {
                        pins[start] = pin;
                        pins.curves[start] = {Ease::Hold};
                        if (end < n) {
                            pins[end] = std::nullopt;
                            pins.curves[end] = {Ease::Hold};
                        }
                    }
                }
            }
            start = end;
        }
        if (!pins.empty()) {
            clip.ik[tip] = std::move(pins);
            claimed.insert(root);
            claimed.insert(mid);
        }
    }
}
Clip convert(const RawClip& raw, const std::vector<SheetInfo>& sheets,
             const std::map<unsigned, unsigned>& sourceIndex, unsigned fps, std::size_t& budget,
             bool& missing, std::vector<unsigned>* layerBones = nullptr,
             std::vector<std::string>* resourceNames = nullptr,
             std::vector<Pose>* spriteReferences = nullptr, const DialCatalog* catalog = nullptr,
             DialBindings* bindings = nullptr) {
    Clip clip;
    clip.name = raw.name;
    auto& a = clip.animation;
    a.width = raw.width;
    a.height = raw.height;
    a.fps = fps;
    a.loop = raw.loop >= 0;
    const auto n = raw.layers.size();
    const auto frames = std::max<std::size_t>(
        1, static_cast<std::size_t>(std::ceil(double(raw.end) * fps - 0.0001)) + 1);
    require(frames <= 100000, "Animation exceeds frame limit");
    require(frames * (n + 1) <= 2000000 - budget, "Combined animation exceeds import budget");

    for (const auto& s : sheets) {
        a.atlases.push_back(s.atlas);
    }
    std::map<unsigned, std::size_t> ids;
    for (std::size_t i = 0; i < n; ++i) {
        ids[raw.layers[i].id] = i;
    }
    std::vector<unsigned> order(n, noBone), marked(n, 0);
    std::set<std::string> boneNames, spriteNames;
    auto bone = [&](auto&& self, std::size_t i) -> unsigned {
        if (order[i] != noBone) {
            return order[i];
        }
        require(marked[i] == 0, "Cyclic layer hierarchy");
        marked[i] = 1;
        const auto& l = raw.layers[i];
        unsigned parent = noBone;
        if (l.parent != 65535) {
            auto it = ids.find(l.parent);
            require(it != ids.end(), "Missing parent layer: " + l.name);
            parent = self(self, it->second);
        }
        auto id = static_cast<unsigned>(a.bones.size());
        a.bones.push_back({unique(boneNames, l.name), parent});
        order[i] = id;
        return id;
    };
    for (std::size_t i = 0; i < n; ++i) {
        bone(bone, i);
    }
    if (layerBones) {
        *layerBones = order;
    }
    struct Variant {
        unsigned sprite;
        Pose pose;
    };
    std::vector<std::map<std::string, Variant>> variants(n);
    // Source layer 0 is the frontmost. Reverse layer definitions to match MAG back-to-front.
    for (std::size_t i = n; i-- > 0;) {
        const auto& l = raw.layers[i];
        auto si = sourceIndex.find(l.source);
        require(si != sourceIndex.end(), "Unknown texture source ID");
        const auto& sheet = sheets[si->second];
        auto names = layerArtwork(l, sheet);
        if (catalog) {
            auto shared = catalog->find({l.source, l.name});
            if (shared != catalog->end()) {
                names.insert(shared->second.artwork.begin(), shared->second.artwork.end());
                if (bindings) {
                    (*bindings)[order[i]] = &shared->second;
                }
            }
        }
        for (const auto& name : names) {
            auto region = sheet.regions.find(name);
            if (region == sheet.regions.end()) {
                missing = true;
                continue;
            }
            const auto& r = region->second;
            float px = l.px / sheet.scale - r.ox, py = l.py / sheet.scale - r.oy;
            Pose pose;
            pose.scaleX = pose.scaleY = sheet.scale;
            if (r.rotated) {
                const auto old = px;
                px = float(r.crop.width) - py;
                py = old;
                pose.rotation = -std::numbers::pi_v<float> / 2;
            }
            auto label = names.size() > 1 ? l.name + ":" + name : l.name;
            const auto id = static_cast<unsigned>(a.sprites.size());
            require(id < 10000, "Too many sprite variants");
            a.sprites.push_back({unique(spriteNames, label), si->second, order[i], r.crop, px, py});
            variants[i].emplace(name, Variant{id, pose});
            if (spriteReferences) {
                spriteReferences->push_back(pose);
            }
            if (resourceNames) {
                auto original = std::find_if(l.names.begin(), l.names.end(), [&](const auto& k) {
                    return spriteName(k.value) == name;
                });
                auto spelling = r.name;
                if (original != l.names.end()) {
                    spelling = original->value;
                } else if (!l.names.empty() && lower(l.names.front().value).ends_with(".png")) {
                    if (!lower(spelling).ends_with(".png")) {
                        spelling += ".png";
                    }
                } else if (lower(spelling).ends_with(".png")) {
                    spelling.resize(spelling.size() - 4);
                }
                resourceNames->push_back(std::move(spelling));
            }
        }
    }
    require(frames * (n + a.sprites.size() + 1) <= 2000000 - budget,
            "Combined animation exceeds import budget");
    budget += frames * (n + a.sprites.size() + 1);
    a.boneKeys.resize(n);
    a.spriteKeys.resize(a.sprites.size());
    a.frames.resize(frames);
    // Keep discrete holds and exact sampled curves through MAG's editable track system.
    std::vector<std::optional<Pose>> visible(a.sprites.size());
    for (std::size_t f = 0; f < frames; ++f) {
        auto& dest = a.frames[f];
        dest.bones.resize(n);
        std::fill(visible.begin(), visible.end(), std::nullopt);
        const auto t = std::min(raw.end, float(f) / float(fps));
        for (std::size_t i = 0; i < n; ++i) {
            const auto& l = raw.layers[i];
            Pose p;
            p.x = sample(l.x, t, 0);
            p.y = sample(l.y, t, 0);
            if (l.parent != 65535) {
                const auto& parent = raw.layers[ids.at(l.parent)];
                p.x -= parent.px;
                p.y -= parent.py;
            }
            p.scaleX = sample(l.sx, t, 100) / 100;
            p.scaleY = sample(l.sy, t, 100) / 100;
            p.rotation = sample(l.angle, t, 0) * std::numbers::pi_v<float> / 180;
            dest.bones[order[i]] = p;
            key(a.boneKeys[order[i]], f, p);
            auto v = variants[i].find(sampleName(l.names, t, sheets[sourceIndex.at(l.source)]));
            if (v != variants[i].end()) {
                auto sprite = v->second.pose;
                sprite.opacity = std::clamp(sample(l.alpha, t, 100) / 100, 0.0f, 1.0f);
                visible[v->second.sprite] = sprite;
            }
        }
        for (unsigned j = 0; j < a.sprites.size(); ++j) {
            if (visible[j]) {
                dest.sprites.push_back({j, *visible[j]});
            }
            key(a.spriteKeys[j], f, visible[j]);
        }
    }
    initialize(a);
    return clip;
}
} // namespace
MsmAssetError::MsmAssetError(MsmAssetKind kind, std::string reference, const std::string& message)
    : std::runtime_error(message), kind(kind), reference(std::move(reference)) {}
bool isMsmBin(const fs::path& path) {
    try {
        std::ifstream in(path, std::ios::binary);
        char b[1032]{};
        in.read(b, sizeof b);
        Reader r{std::string_view(b, static_cast<std::size_t>(in.gcount()))};
        const auto n = r.u();
        if (n == 0 || n > 64) {
            return false;
        }
        auto name = r.str();
        return lower(name).ends_with(".xml") && validAssetPath(name);
    } catch (...) {
        return false;
    }
}
MsmImport importMsm(const fs::path& path, const MsmOptions& options,
                    const MsmImageSize& imageSize) {
    require(options.fps >= 1 && options.fps <= 240, "Invalid sample FPS");
    auto input = fs::absolute(path).lexically_normal();
    auto raw = parse(readFile(input, maxInput));
    MsmImport result;
    std::vector<SheetInfo> sheets;
    std::map<unsigned, unsigned> sourceIndex;
    bool polygon = false, missing = false;
    for (const auto& source : raw.sources) {
        auto xml = resolve(source.name, MsmAssetKind::Xml, roots(input, options.dataRoot),
                           options.xmlOverrides);
        sourceIndex[source.id] = static_cast<unsigned>(sheets.size());
        sheets.push_back(readAtlas(xml, input, options, imageSize, result.project));
        polygon |= sheets.back().polygon;
    }
    const auto catalog =
        options.inferControls ? collectDials(raw, sheets, sourceIndex) : DialCatalog{};
    result.sharedDials = catalog.size();
    std::size_t budget = 0;
    std::vector<std::vector<Pose>> references;
    std::vector<std::vector<std::string>> resources;
    std::vector<DialBindings> bindings;
    for (const auto& c : raw.clips) {
        std::vector<unsigned> layerBones;
        references.emplace_back();
        resources.emplace_back();
        bindings.emplace_back();
        auto clip = convert(c, sheets, sourceIndex, options.fps, budget, missing, &layerBones,
                            &resources.back(), &references.back(), &catalog, &bindings.back());
        result.sampledKeys += authoredKeys(clip.animation);
        if (options.simplifyKeys) {
            simplifyMsm(clip, c, layerBones);
        }
        clip.name =
            uniqueClipName(result.project, clip.name == defaultPoseName ? "Default" : clip.name);
        if (lower(clip.name) == "idle" && !clip.animation.bones.empty()) {
            result.project.active = static_cast<unsigned>(result.project.clips.size());
        }
        result.layers += c.layers.size();
        result.project.clips.push_back(std::move(clip));
    }
    result.clips = result.project.clips.size();
    if (result.project.clips[result.project.active].animation.bones.empty()) {
        for (unsigned i = 0; i < result.project.clips.size(); ++i) {
            if (!result.project.clips[i].animation.bones.empty()) {
                result.project.active = i;
                break;
            }
        }
    }
    const auto restSource = defaultPoseSource(result.project);
    auto restReferences = references.at(restSource);
    auto restResources = resources.at(restSource);
    auto restBindings = bindings.at(restSource);
    auto poseIndex = ensureDefaultPose(result.project);
    auto& rest = result.project.clips[poseIndex].animation;
    std::set<std::string> used;
    for (const auto& sp : rest.sprites) {
        used.insert(sp.name);
    }
    // Include alternate artwork from matching layers in other clips, hidden at rest.
    // Do not conflate unrelated hierarchies that happen to reuse a layer name.
    for (std::size_t ci = 0; ci < result.clips; ++ci) {
        const auto& other = result.project.clips[ci].animation;
        for (std::size_t si = 0; si < other.sprites.size(); ++si) {
            const auto& sp = other.sprites[si];
            auto src = sp.bone;
            auto it = std::find_if(rest.bones.begin(), rest.bones.end(), [&](const auto& b) {
                return src != noBone && b.name == other.bones[src].name;
            });
            if (it == rest.bones.end()) {
                continue;
            }
            auto dest = static_cast<unsigned>(it - rest.bones.begin());
            // Shared variants already use the correct default-pose anchor and
            // atlas. Do not copy duplicates with another clip's pivot.
            if (restBindings.contains(dest)) {
                continue;
            }
            auto x = src, y = dest;
            while (x != noBone && y != noBone && other.bones[x].name == rest.bones[y].name) {
                x = other.bones[x].parent;
                y = rest.bones[y].parent;
            }
            if (x != noBone || y != noBone) {
                continue;
            }
            auto exists = std::any_of(rest.sprites.begin(), rest.sprites.end(), [&](const auto& r) {
                return r.bone == dest && r.atlas == sp.atlas && r.crop.x == sp.crop.x &&
                       r.crop.y == sp.crop.y && r.crop.width == sp.crop.width &&
                       r.crop.height == sp.crop.height && r.pivotX == sp.pivotX &&
                       r.pivotY == sp.pivotY;
            });
            if (!exists && rest.sprites.size() < 10000) {
                auto copy = sp;
                copy.bone = dest;
                copy.name = unique(used, sp.name);
                rest.sprites.push_back(std::move(copy));
                rest.spriteKeys.push_back({{0, std::nullopt}});
                restReferences.push_back(references[ci][si]);
                restResources.push_back(resources[ci][si]);
            }
        }
    }
    for (std::size_t ci = 0; ci < result.project.clips.size(); ++ci) {
        auto& clip = result.project.clips[ci];
        const bool isRest = ci == poseIndex;
        if (options.inferControls) {
            inferMsmDials(clip, isRest ? restReferences : references[ci], isRest,
                          isRest ? restBindings : bindings[ci],
                          isRest ? restResources : resources[ci]);
            std::stable_sort(clip.smart.begin(), clip.smart.end(),
                             [](const auto& x, const auto& y) { return x.name < y.name; });
            inferMsmIk(clip, isRest);
            result.dials += clip.smart.size();
            result.ikTracks += clip.ik.size();
        }
        if (!isRest) {
            result.editableKeys += authoredKeys(clip.animation);
        }
    }
    if (raw.tint || raw.blend) {
        result.warnings.push_back(
            "Color tints/custom blending are not reproduced; affected effects can look different.");
    }
    if (raw.partialLoop) {
        result.warnings.push_back("Partial loop points are approximated by whole-clip looping.");
    }
    if (polygon) {
        result.warnings.push_back("Polygon atlas regions are imported as rectangular crops.");
    }
    if (missing) {
        result.warnings.push_back("Some named artwork was absent from the XML; those variants are "
                                  "hidden. Check the matching atlas/costume.");
    }
    result.warnings.push_back(
        "Original authoring controls are not stored in MSM BINs. Inferred dials, planted IK pins "
        "and fitted curves are editable estimates, not the original rig. Import preserves "
        "discrete sprite changes and falls back to sampled hold keys when a curve cannot fit.");
    // Validate all editable definitions and tracks before the editor replaces its workspace.
    (void)encodeProject(result.project, true);
    return result;
}
namespace {
struct MsmWriter {
    std::vector<std::uint8_t> bytes;
    void u(unsigned value) {
        for (unsigned i = 0; i < 4; ++i) {
            bytes.push_back(static_cast<std::uint8_t>(value >> (i * 8)));
        }
    }
    void f(float value) {
        u(std::bit_cast<unsigned>(value));
    }
    void str(const std::string& value) {
        u(static_cast<unsigned>(value.size() + 1));
        bytes.insert(bytes.end(), value.begin(), value.end());
        bytes.push_back(0);
        while (bytes.size() % 4) {
            bytes.push_back(0);
        }
    }
    void copy(std::string_view source, std::size_t begin, std::size_t end) {
        bytes.insert(bytes.end(), source.begin() + begin, source.begin() + end);
    }
};
void exportCheck(bool ok, const std::string& message) {
    if (!ok) {
        throw std::runtime_error("MSM export: " + message);
    }
}
bool sameSprite(const Sprite& a, const Sprite& b) {
    return a.name == b.name && a.atlas == b.atlas && a.bone == b.bone && a.crop.x == b.crop.x &&
           a.crop.y == b.crop.y && a.crop.width == b.crop.width && a.crop.height == b.crop.height &&
           a.pivotX == b.pivotX && a.pivotY == b.pivotY;
}
bool sameFrame(const Frame& a, const Frame& b) {
    if (a.bones.size() != b.bones.size() || a.sprites.size() != b.sprites.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.bones.size(); ++i) {
        if (!same(a.bones[i], b.bones[i])) {
            return false;
        }
    }
    for (std::size_t i = 0; i < a.sprites.size(); ++i) {
        if (a.sprites[i].sprite != b.sprites[i].sprite ||
            !same(a.sprites[i].pose, b.sprites[i].pose)) {
            return false;
        }
    }
    return true;
}
struct NativePose {
    Pose bone;
    float alpha = 0;
    std::string sprite;
};
bool sameNative(const NativePose& a, const NativePose& b) {
    return same(a.bone, b.bone) && a.alpha == b.alpha && a.sprite == b.sprite;
}
} // namespace
std::vector<std::uint8_t> exportMsm(const fs::path& original, const Project& project,
                                    const MsmOptions& options, const MsmImageSize& imageSize) {
    const auto input = fs::absolute(original).lexically_normal();
    const auto bytes = readFile(input, maxInput);
    const auto raw = parse(bytes);
    // Resolve the same original atlas definitions used during import.
    Project sourceProject;
    std::vector<SheetInfo> sheets;
    std::map<unsigned, unsigned> sourceIndex;
    for (const auto& source : raw.sources) {
        auto xml = resolve(source.name, MsmAssetKind::Xml, roots(input, options.dataRoot),
                           options.xmlOverrides);
        sourceIndex[source.id] = static_cast<unsigned>(sheets.size());
        sheets.push_back(readAtlas(xml, input, options, imageSize, sourceProject));
    }
    const auto count = std::count_if(project.clips.begin(), project.clips.end(),
                                     [](const Clip& c) { return c.name != defaultPoseName; });
    exportCheck(static_cast<std::size_t>(count) == raw.clips.size(),
                "Use the original clip list; added/deleted clips cannot be written.");
    MsmWriter out;
    out.copy(bytes, 0, raw.prefixEnd);
    const auto catalog =
        options.inferControls ? collectDials(raw, sheets, sourceIndex) : DialCatalog{};
    std::size_t budget = 0, totalKeys = 0;
    for (const auto& native : raw.clips) {
        auto label =
            uniqueClipName(sourceProject, native.name == defaultPoseName ? "Default" : native.name);
        auto found = std::find_if(project.clips.begin(), project.clips.end(),
                                  [&](const Clip& c) { return c.name == label; });
        exportCheck(found != project.clips.end(), "Missing original clip: " + label);
        const auto& clip = *found;
        exportCheck(clip.animation.fps >= 1 && clip.animation.fps <= 240, "Invalid FPS: " + label);
        bool missing = false;
        std::vector<unsigned> layerBones;
        std::vector<std::string> resources;
        std::vector<Pose> references;
        DialBindings bindings;
        const auto beforeClip = budget;
        auto originalClip = convert(native, sheets, sourceIndex, options.fps, budget, missing,
                                    &layerBones, &resources, &references, &catalog, &bindings);
        auto matchesSprites = [&](const Animation& candidate) {
            const auto& sprites = clip.animation.sprites;
            return sprites.size() == candidate.sprites.size() &&
                   std::equal(sprites.begin(), sprites.end(), candidate.sprites.begin(),
                              sameSprite);
        };
        if (!matchesSprites(originalClip.animation) && !bindings.empty()) {
            // Projects imported before shared dials retain their original local
            // sprite tables. Reconstruct that exact baseline for native export.
            layerBones.clear();
            resources.clear();
            references.clear();
            bindings.clear();
            budget = beforeClip;
            missing = false;
            originalClip = convert(native, sheets, sourceIndex, options.fps, budget, missing,
                                   &layerBones, &resources, &references);
        }
        auto rawFrames = originalClip.animation.frames;
        // Compare against the same deterministic inferred authoring baseline, as
        // well as legacy raw samples, so saving an untouched import copies the native bytes.
        if (options.simplifyKeys) {
            simplifyMsm(originalClip, native, layerBones);
        }
        if (options.inferControls) {
            inferMsmDials(originalClip, references, false, bindings, resources);
            inferMsmIk(originalClip, false);
        }
        for (std::size_t f = 0; f < originalClip.animation.frames.size(); ++f) {
            originalClip.animation.frames[f] =
                constrainedFrame(originalClip.animation, f, originalClip.ik, originalClip.smart);
        }
        originalClip.name = label;
        const auto& base = originalClip.animation;
        auto a = clip.animation;
        sourceProject.clips.push_back({label, {}});
        exportCheck(a.width == base.width && a.height == base.height &&
                        a.bones.size() == base.bones.size() &&
                        a.sprites.size() == base.sprites.size() &&
                        a.atlases.size() == base.atlases.size(),
                    "Rig/stage structure changed in " + label);
        for (std::size_t i = 0; i < a.atlases.size(); ++i) {
            exportCheck(a.atlases[i].path == base.atlases[i].path &&
                            a.atlases[i].width == base.atlases[i].width &&
                            a.atlases[i].height == base.atlases[i].height,
                        "Atlas definition changed in " + label);
        }
        for (std::size_t i = 0; i < a.bones.size(); ++i) {
            exportCheck(a.bones[i].name == base.bones[i].name &&
                            a.bones[i].parent == base.bones[i].parent,
                        "Layer hierarchy changed in " + label);
        }
        for (std::size_t i = 0; i < a.sprites.size(); ++i) {
            exportCheck(sameSprite(a.sprites[i], base.sprites[i]),
                        "Sprite crop, pivot or binding changed in " + label);
        }
        exportCheck(clip.meshes.empty(), "Mesh deformation cannot be represented in " + label);
        exportCheck(!a.frames.empty() && a.frames.size() <= 100000,
                    "Invalid frame count in " + label);
        for (unsigned i = 0; i < a.boneKeys.size(); ++i) {
            bakeTrack(a, {true, i}, a.boneKeys[i]);
        }
        for (unsigned i = 0; i < a.spriteKeys.size(); ++i) {
            bakeTrack(a, {false, i}, a.spriteKeys[i]);
        }
        auto springs = evaluateSprings(a, clip.ik, clip.smart, clip.follows, clip.springs);
        for (std::size_t i = 0; i < a.frames.size(); ++i) {
            auto f = constrainedFrame(a, i, clip.ik, clip.smart, -1, 0, clip.follows);
            applySprings(f, i, springs);
            a.frames[i] = std::move(f);
        }
        const bool sameTiming = a.fps == base.fps && a.frames.size() == base.frames.size();
        bool unchanged = sameTiming && a.loop == base.loop;
        if (unchanged) {
            for (std::size_t i = 0; i < a.frames.size() && unchanged; ++i) {
                unchanged =
                    sameFrame(a.frames[i], base.frames[i]) || sameFrame(a.frames[i], rawFrames[i]);
            }
        }
        if (unchanged) {
            out.copy(bytes, native.begin, native.byteEnd);
            continue;
        }
        exportCheck(!missing, "Cannot edit a clip with missing source artwork: " + label);
        exportCheck(!native.layers.empty(), "Cannot change timing of a layerless clip: " + label);
        const float end = sameTiming ? native.end : float(a.frames.size() - 1) / a.fps;
        exportCheck(end <= 1600, "Clip exceeds native time limit: " + label);
        // Retain original stage/flags and partial-loop offset where possible.
        if (a.loop == base.loop && (native.loop <= 0 || native.loop <= end)) {
            out.copy(bytes, native.begin, native.headerEnd);
        } else {
            // The loop word follows the aligned clip name and packed dimensions.
            const auto loopWord = native.headerEnd - 12;
            out.copy(bytes, native.begin, loopWord);
            out.f(a.loop ? std::clamp(native.loop, 0.0f, end) : -1.0f);
            out.copy(bytes, loopWord + 4, native.headerEnd);
        }
        for (const auto& f : a.frames) {
            for (std::size_t i = 1; i < f.sprites.size(); ++i) {
                exportCheck(f.sprites[i - 1].sprite < f.sprites[i].sprite,
                            "Native draw order changed in " + label);
            }
        }
        // One source layer can display only one atlas region at a time. Preserve
        // its original anchor, blending, source ID, and front-to-back order.
        for (std::size_t li = 0; li < native.layers.size(); ++li) {
            const auto& layer = native.layers[li];
            auto bi = layerBones[li];
            auto parent = std::find_if(native.layers.begin(), native.layers.end(),
                                       [&](const Layer& p) { return p.id == layer.parent; });
            std::vector<unsigned> variants;
            for (unsigned i = 0; i < a.sprites.size(); ++i) {
                if (a.sprites[i].bone == bi) {
                    variants.push_back(i);
                }
            }
            auto nativeFrame = [&](const Frame& f, std::string previous) {
                NativePose result;
                result.bone = f.bones[bi];
                if (parent != native.layers.end()) {
                    result.bone.x += parent->px;
                    result.bone.y += parent->py;
                }
                result.sprite = std::move(previous);
                if (result.sprite.empty() && !layer.names.empty()) {
                    result.sprite = layer.names.front().value;
                }
                bool visible = false;
                for (const auto& entry : f.sprites) {
                    if (a.sprites[entry.sprite].bone != bi || entry.pose.opacity <= 0) {
                        continue;
                    }
                    exportCheck(!visible, "Multiple visible variants on layer " + layer.name +
                                              " in " + label);
                    visible = true;
                    auto expected = Pose{};
                    const auto& sheet = sheets[sourceIndex.at(layer.source)];
                    const auto& region = sheet.regions.at(spriteName(resources[entry.sprite]));
                    expected.scaleX = expected.scaleY = sheet.scale;
                    if (region.rotated) {
                        expected.rotation = -std::numbers::pi_v<float> / 2;
                    }
                    auto pose = entry.pose;
                    pose.opacity = 1;
                    exportCheck(
                        same(pose, expected),
                        "Edit the layer bone rather than the individual sprite transform: " +
                            layer.name);
                    result.sprite = resources[entry.sprite];
                    result.alpha = entry.pose.opacity * 100;
                }
                return result;
            };
            // Keep untouched layers bit-identical, including native interpolation and tint.
            auto sameLayer = [&](const Frame& x, const Frame& y) {
                if (!same(x.bones[bi], y.bones[bi])) {
                    return false;
                }
                for (auto id : variants) {
                    auto get = [&](const Frame& f) -> std::optional<Pose> {
                        auto it = std::find_if(f.sprites.begin(), f.sprites.end(),
                                               [&](const auto& p) { return p.sprite == id; });
                        if (it == f.sprites.end()) {
                            return {};
                        }
                        return it->pose;
                    };
                    auto a = get(x), b = get(y);
                    if (bool(a) != bool(b) || (a && !same(*a, *b))) {
                        return false;
                    }
                }
                return true;
            };
            bool layerUnchanged = sameTiming;
            for (std::size_t i = 0; i < a.frames.size() && layerUnchanged; ++i) {
                layerUnchanged =
                    sameLayer(a.frames[i], base.frames[i]) || sameLayer(a.frames[i], rawFrames[i]);
            }
            if (layerUnchanged) {
                out.copy(bytes, layer.begin, layer.byteEnd);
                continue;
            }
            // Keep original tint records on their own clock rather than quantizing.
            std::map<float, std::pair<NativePose, unsigned>> keys;
            NativePose previous;
            for (std::size_t i = 0; i < a.frames.size(); ++i) {
                // Native layers don't support per-frame draw-order edits or inherited opacity.
                exportCheck(a.frames[i].bones[bi].opacity == 1,
                            "Bone opacity is unsupported; edit sprite opacity instead.");
                auto value = nativeFrame(a.frames[i], previous.sprite);
                auto t = std::min(end, float(i) / a.fps);
                if (i <= 1 || !sameNative(previous, value) || i + 1 == a.frames.size()) {
                    keys[t] = {value, 0xffffffffu};
                }
                previous = std::move(value);
            }
            for (const auto& [time, color] : layer.colors) {
                if (time <= 0 || time > end) {
                    continue;
                }
                auto it = keys.upper_bound(time);
                if (it == keys.begin()) {
                    continue;
                }
                auto value = std::prev(it)->second.first;
                auto [where, added] = keys.try_emplace(time, value, color);
                where->second.second = color;
            }
            exportCheck(keys.size() <= 100000 && totalKeys + keys.size() <= 500000,
                        "Too many rebaked native keys.");
            totalKeys += keys.size();
            out.copy(bytes, layer.begin, layer.headerEnd);
            out.u(static_cast<unsigned>(keys.size()));
            std::string lastName;
            bool first = true;
            for (const auto& [time, entry] : keys) {
                const auto& [value, color] = entry;
                const auto& p = value.bone;
                out.u(first ? 0 : color);
                out.f(time);
                if (!first) {
                    out.u(1);
                }
                out.f(p.x);
                out.f(p.y);
                out.u(1);
                out.f(p.scaleX * 100);
                out.f(p.scaleY * 100);
                out.u(1);
                out.f(p.rotation * 180 / std::numbers::pi_v<float>);
                out.u(1); // initial angle mode / delta opacity mode
                out.f(value.alpha);
                if (first || value.sprite != lastName) {
                    out.u(1);
                    out.str(value.sprite);
                } else {
                    out.u(255);
                    out.u(1);
                    out.u(0);
                }
                first = false;
                lastName = value.sprite;
            }
            out.u(0xffffffffu);
        }
        exportCheck(out.bytes.size() <= maxInput, "Output exceeds supported file size.");
    }
    // Run the strict native parser against the exact bytes to be saved.
    (void)parse(
        std::string_view(reinterpret_cast<const char*>(out.bytes.data()), out.bytes.size()));
    return out.bytes;
}
} // namespace mag
