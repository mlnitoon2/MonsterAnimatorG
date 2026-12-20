#include "mag/msm_import.hpp"
#include "mag/editor.hpp"
#include <algorithm>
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
Clip convert(const RawClip& raw, const std::vector<SheetInfo>& sheets,
             const std::map<unsigned, unsigned>& sourceIndex, unsigned fps, std::size_t& budget,
             bool& missing, std::vector<unsigned>* layerBones = nullptr,
             std::vector<std::string>* resourceNames = nullptr) {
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
            // Only add intermediate names present in the atlas; avoid unbounded ranges.
            if (hi - lo <= 1000) {
                for (auto index = lo; index <= hi; ++index) {
                    auto name = numberedName(*first, index);
                    if (sheet.regions.contains(name)) {
                        names.insert(std::move(name));
                    }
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
    std::size_t budget = 0;
    for (const auto& c : raw.clips) {
        auto clip = convert(c, sheets, sourceIndex, options.fps, budget, missing);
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
    auto poseIndex = ensureDefaultPose(result.project);
    auto& rest = result.project.clips[poseIndex].animation;
    std::set<std::string> used;
    for (const auto& sp : rest.sprites) {
        used.insert(sp.name);
    }
    // Include alternate artwork from matching layers in other clips, hidden at rest.
    // Do not conflate unrelated hierarchies that happen to reuse a layer name.
    for (const auto& c : result.project.clips) {
        if (c.name == defaultPoseName) {
            continue;
        }
        const auto& other = c.animation;
        for (const auto& sp : other.sprites) {
            auto src = sp.bone;
            auto it = std::find_if(rest.bones.begin(), rest.bones.end(), [&](const auto& b) {
                return src != noBone && b.name == other.bones[src].name;
            });
            if (it == rest.bones.end()) {
                continue;
            }
            auto dest = static_cast<unsigned>(it - rest.bones.begin());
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
            }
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
        "Original IK, smart actions and authoring curves are not stored in this BIN. Local layer "
        "transforms are sampled into editable hold keys.");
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
        auto originalClip = convert(native, sheets, sourceIndex, options.fps, budget, missing,
                                    &layerBones, &resources);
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
                unchanged = sameFrame(a.frames[i], base.frames[i]);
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
            bool layerUnchanged = sameTiming;
            if (layerUnchanged) {
                for (std::size_t i = 0; i < a.frames.size() && layerUnchanged; ++i) {
                    if (!same(a.frames[i].bones[bi], base.frames[i].bones[bi])) {
                        layerUnchanged = false;
                        break;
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
                        auto x = get(a.frames[i]), y = get(base.frames[i]);
                        if (bool(x) != bool(y) || (x && !same(*x, *y))) {
                            layerUnchanged = false;
                            break;
                        }
                    }
                }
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
