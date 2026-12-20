#include "mag/moho_import.hpp"
#include "mag/editor.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <limits>
#include <numeric>
#include <set>
#include <stdexcept>
#include <string_view>
#include <variant>
#include <zlib.h>

namespace mag {
namespace {
namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;
constexpr std::size_t maxDocument = 32 * 1024 * 1024;
constexpr std::size_t maxImageBytes = 256 * 1024 * 1024;
void require(bool ok, const char* reason) {
    if (!ok) {
        throw std::runtime_error(reason);
    }
}
Bytes readFile(const fs::path& file, std::size_t limit) {
    std::ifstream in(file, std::ios::binary | std::ios::ate);
    auto size = in.tellg();
    require(bool(in) && size >= 0 && static_cast<std::uint64_t>(size) <= limit,
            "Moho file is missing or exceeds the import limit.");
    Bytes b(static_cast<std::size_t>(size));
    in.seekg(0);
    require(bool(in.read(reinterpret_cast<char*>(b.data()), size)), "Cannot read Moho file.");
    return b;
}
std::uint32_t le(const Bytes& b, std::size_t off, unsigned n) {
    require(off <= b.size() && n <= b.size() - off, "Truncated Moho ZIP.");
    std::uint32_t v = 0;
    for (unsigned i = 0; i < n; ++i) {
        v |= std::uint32_t(b[off + i]) << (i * 8);
    }
    return v;
}
// Use the central directory to locate exactly Project.mohoproj. Never unpack the ZIP to disk.
Bytes documentBytes(const fs::path& file) {
    auto b = readFile(file, maxDocument);
    if (b.size() < 4 || le(b, 0, 4) != 0x04034b50) {
        return b;
    }
    require(b.size() >= 22, "Invalid Moho ZIP.");
    std::size_t e = b.size() - 22;
    const auto minimum = b.size() > 65557 ? b.size() - 65557 : 0;
    while (le(b, e, 4) != 0x06054b50 || e + 22 + le(b, e + 20, 2) != b.size()) {
        require(e > minimum, "Cannot locate Moho ZIP directory.");
        --e;
    }
    require(le(b, e + 4, 2) == 0 && le(b, e + 6, 2) == 0, "Multi-disk Moho ZIP unsupported.");
    auto count = le(b, e + 10, 2);
    std::size_t pos = le(b, e + 16, 4);
    require(count <= 4096 && pos <= e && le(b, e + 12, 4) <= e - pos,
            "Invalid Moho ZIP directory.");
    for (unsigned i = 0; i < count; ++i) {
        require(pos <= e && e - pos >= 46 && le(b, pos, 4) == 0x02014b50,
                "Invalid Moho ZIP entry.");
        auto flags = le(b, pos + 8, 2), method = le(b, pos + 10, 2);
        auto crc = le(b, pos + 16, 4), packed = le(b, pos + 20, 4), size = le(b, pos + 24, 4);
        auto nameSize = le(b, pos + 28, 2), extra = le(b, pos + 30, 2);
        auto comment = le(b, pos + 32, 2), local = le(b, pos + 42, 4);
        require(std::uint64_t(46) + nameSize + extra + comment <= e - pos,
                "Truncated Moho ZIP directory.");
        std::string_view name(reinterpret_cast<const char*>(b.data() + pos + 46), nameSize);
        pos += 46 + nameSize + extra + comment;
        if (name != "Project.mohoproj") {
            continue;
        }
        require(!(flags & 1) && (method == 0 || method == 8) && size && size <= maxDocument,
                "Unsupported or oversized Moho ZIP project.");
        require(local <= b.size() && b.size() - local >= 30 && le(b, local, 4) == 0x04034b50,
                "Invalid Moho ZIP entry header.");
        const std::size_t start =
            std::size_t(local) + 30 + le(b, local + 26, 2) + le(b, local + 28, 2);
        require(start <= b.size() && packed <= b.size() - start, "Truncated Moho ZIP data.");
        Bytes result(size);
        if (method == 0) {
            require(size == packed, "Invalid stored Moho ZIP entry.");
            std::copy_n(b.begin() + start, size, result.begin());
        } else {
            z_stream stream{};
            require(inflateInit2(&stream, -MAX_WBITS) == Z_OK, "Cannot initialize Moho ZIP.");
            stream.next_in = b.data() + start;
            stream.avail_in = packed;
            stream.next_out = result.data();
            stream.avail_out = size;
            auto rc = inflate(&stream, Z_FINISH);
            bool ok = rc == Z_STREAM_END && stream.total_out == size && stream.total_in == packed;
            inflateEnd(&stream);
            require(ok, "Invalid compressed Moho project.");
        }
        require(crc32(0, result.data(), size) == crc, "Moho ZIP CRC mismatch.");
        return result;
    }
    throw std::runtime_error("Moho ZIP does not contain Project.mohoproj.");
}

// Minimal bounded JSON reader. Null/missing fields are distinguished from data of the wrong type.
struct Json {
    using List = std::vector<Json>;
    using Object = std::map<std::string, Json, std::less<>>;
    std::variant<std::monostate, bool, double, std::string, List, Object> data;
    const Json& get(std::string_view key) const {
        static const Json empty;
        auto obj = std::get_if<Object>(&data);
        if (!obj) {
            return empty;
        }
        auto it = obj->find(key);
        return it == obj->end() ? empty : it->second;
    }
    const List& list() const {
        static const List empty;
        auto p = std::get_if<List>(&data);
        return p ? *p : empty;
    }
    std::string str(std::string fallback = {}) const {
        auto p = std::get_if<std::string>(&data);
        return p ? *p : std::move(fallback);
    }
    double num(double fallback = 0) const {
        auto p = std::get_if<double>(&data);
        return p ? *p : fallback;
    }
    bool boolean(bool fallback = false) const {
        auto p = std::get_if<bool>(&data);
        return p ? *p : fallback;
    }
    bool object() const {
        return std::holds_alternative<Object>(data);
    }
    bool null() const {
        return std::holds_alternative<std::monostate>(data);
    }
};
class Parser {
    std::string_view s;
    std::size_t at = 0, nodes = 0;
    void ws() {
        while (at < s.size() && (s[at] == ' ' || s[at] == '\r' || s[at] == '\n' || s[at] == '\t')) {
            ++at;
        }
    }
    bool take(char c) {
        ws();
        if (at < s.size() && s[at] == c) {
            ++at;
            return true;
        }
        return false;
    }
    void need(char c) {
        require(take(c), "Invalid Moho JSON syntax.");
    }
    unsigned hex() {
        unsigned v = 0;
        for (int i = 0; i < 4; ++i) {
            require(at < s.size(), "Truncated Moho JSON Unicode escape.");
            char c = s[at++];
            require((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'),
                    "Invalid Moho JSON Unicode escape.");
            v = v * 16 + (c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
        }
        return v;
    }
    static void utf8(std::string& out, unsigned v) {
        require(v <= 0x10ffff && !(v >= 0xd800 && v <= 0xdfff), "Invalid Unicode codepoint.");
        if (v < 128) {
            out += static_cast<char>(v);
        } else if (v < 2048) {
            out += static_cast<char>(0xc0 | (v >> 6));
            out += static_cast<char>(0x80 | (v & 63));
        } else {
            if (v >= 65536) {
                out += static_cast<char>(0xf0 | (v >> 18));
                out += static_cast<char>(0x80 | ((v >> 12) & 63));
            } else {
                out += static_cast<char>(0xe0 | (v >> 12));
            }
            out += static_cast<char>(0x80 | ((v >> 6) & 63));
            out += static_cast<char>(0x80 | (v & 63));
        }
    }
    std::string string() {
        need('"');
        std::string out;
        while (at < s.size()) {
            unsigned char c = s[at++];
            if (c == '"') {
                return out;
            }
            require(c >= 32, "Invalid Moho JSON string.");
            if (c != '\\') {
                out += static_cast<char>(c);
                continue;
            }
            require(at < s.size(), "Truncated Moho JSON string.");
            switch (s[at++]) {
            case '"':
                out += '"';
                break;
            case '\\':
                out += '\\';
                break;
            case '/':
                out += '/';
                break;
            case 'b':
                out += '\b';
                break;
            case 'f':
                out += '\f';
                break;
            case 'n':
                out += '\n';
                break;
            case 'r':
                out += '\r';
                break;
            case 't':
                out += '\t';
                break;
            case 'u': {
                unsigned v = hex();
                if (v >= 0xd800 && v <= 0xdbff) {
                    require(s.substr(at, 2) == "\\u", "Invalid JSON surrogate.");
                    at += 2;
                    unsigned low = hex();
                    require(low >= 0xdc00 && low <= 0xdfff, "Invalid JSON surrogate.");
                    v = 0x10000 + ((v - 0xd800) << 10) + low - 0xdc00;
                }
                utf8(out, v);
                break;
            }
            default:
                throw std::runtime_error("Invalid JSON escape.");
            }
        }
        throw std::runtime_error("Unterminated Moho JSON string.");
    }
    Json value(unsigned depth) {
        require(depth < 128 && ++nodes < 2500000, "Moho JSON is too complex.");
        ws();
        require(at < s.size(), "Truncated Moho JSON.");
        if (s[at] == '"') {
            return {string()};
        }
        if (take('{')) {
            Json::Object obj;
            if (!take('}')) {
                do {
                    auto key = string();
                    need(':');
                    require(obj.emplace(std::move(key), value(depth + 1)).second,
                            "Duplicate JSON field.");
                } while (take(','));
                need('}');
            }
            return {std::move(obj)};
        }
        if (take('[')) {
            Json::List arr;
            if (!take(']')) {
                do {
                    arr.push_back(value(depth + 1));
                } while (take(','));
                need(']');
            }
            return {std::move(arr)};
        }
        if (s.substr(at, 4) == "true") {
            at += 4;
            return {true};
        }
        if (s.substr(at, 5) == "false") {
            at += 5;
            return {false};
        }
        if (s.substr(at, 4) == "null") {
            at += 4;
            return {};
        }
        double n = 0;
        auto p = std::from_chars(s.data() + at, s.data() + s.size(), n);
        require(p.ec == std::errc{} && p.ptr != s.data() + at && std::isfinite(n),
                "Invalid Moho JSON number.");
        at = static_cast<std::size_t>(p.ptr - s.data());
        return {n};
    }

  public:
    explicit Parser(std::string_view text) : s(text) {}
    Json parse() {
        if (s.substr(0, 3) == "\xef\xbb\xbf") {
            at = 3;
        }
        auto v = value(0);
        ws();
        require(at == s.size(), "Unexpected trailing Moho JSON data.");
        return v;
    }
};
struct Action {
    std::string name, id;
    unsigned duration = 0;
    const Json* driver = nullptr;
    unsigned endpoint = 0;
    double neutral = 0, span = 0;
};
const Json& channel(const Json& ch, const Action* action) {
    if (!action) {
        return ch;
    }
    for (const auto& a : ch.get("actions").list()) {
        if ((!action->id.empty() && a.get("uuid").str() == action->id) ||
            (action->id.empty() && a.get("name").str() == action->name)) {
            if (a.get("pose").object()) {
                return a.get("pose");
            }
        }
    }
    return ch;
}
unsigned lastFrame(const Json& ch) {
    auto& w = ch.get("when").list();
    if (w.empty()) {
        return 0;
    }
    double f = w.back().num();
    require(f >= -1000000 && f <= 100000, "Moho channel is too long.");
    return static_cast<unsigned>(std::max(0.0, f));
}
struct Sample {
    const Json* a = nullptr;
    const Json* b = nullptr;
    double t = 0;
    double number(double fallback = 0) const {
        return a ? std::lerp(a->num(fallback), b->num(fallback), t) : fallback;
    }
    double coord(std::string_view k, double fallback = 0) const {
        return a ? std::lerp(a->get(k).num(fallback), b->get(k).num(fallback), t) : fallback;
    }
    bool flag(bool fallback) const {
        return a ? a->boolean(fallback) : fallback;
    }
    std::string str() const {
        return a ? a->str() : std::string{};
    }
};
Sample sample(const Json& ch, const Action* action, double frame, bool discrete = false) {
    const auto& c = channel(ch, action);
    if (action && &c == &ch) {
        frame = 0;
    }
    const auto& when = c.get("when").list();
    const auto& val = c.get("val").list();
    if (when.empty() || when.size() != val.size()) {
        return {};
    }
    auto it = std::upper_bound(when.begin(), when.end(), frame,
                               [](double a, const Json& b) { return a < b.num(); });
    auto l = it == when.begin() ? 0u : static_cast<unsigned>(it - when.begin() - 1);
    auto r = std::min<std::size_t>(l + 1, val.size() - 1);
    double t = 0;
    if (!discrete && r != l && when[r].num() > when[l].num()) {
        t = std::clamp((frame - when[l].num()) / (when[r].num() - when[l].num()), 0.0, 1.0);
        const auto& interps = c.get("interp").list();
        // Moho's smooth interpolation is approximated by smoothstep; other numeric curves
        // are sampled linearly. Boolean/string channels always use their outgoing hold.
        if (r < interps.size() && interps[r].get("im").num() == 1) {
            t = t * t * (3 - 2 * t);
        }
    }
    return {&val[l], &val[r], t};
}
struct Mat {
    double a = 1, b = 0, c = 0, d = 1, x = 0, y = 0;
};
Mat mul(Mat p, Mat q) {
    return {p.a * q.a + p.c * q.b, p.b * q.a + p.d * q.b,       p.a * q.c + p.c * q.d,
            p.b * q.c + p.d * q.d, p.a * q.x + p.c * q.y + p.x, p.b * q.x + p.d * q.y + p.y};
}
Mat inverse(Mat m) {
    const auto det = m.a * m.d - m.b * m.c;
    require(std::abs(det) > 1e-10, "Moho rest bone has a singular transform.");
    Mat p{m.d / det, -m.b / det, -m.c / det, m.a / det};
    p.x = -p.a * m.x - p.c * m.y;
    p.y = -p.b * m.x - p.d * m.y;
    return p;
}
Mat matrix(double x, double y, double angle, double sx, double sy) {
    double c = std::cos(angle), s = std::sin(angle);
    return {c * sx, s * sx, -s * sy, c * sy, x, y};
}
Mat layerMatrix(const Json& l, const Action* action, double frame) {
    auto& tr = l.get("transforms");
    auto p = sample(tr.get("translation"), action, frame);
    auto scale = sample(tr.get("scale"), action, frame);
    auto x = l.get("origin").get("x").num(), y = l.get("origin").get("y").num();
    auto sx =
        scale.coord("x", 1) * (sample(tr.get("flip_h"), action, frame, true).flag(false) ? -1 : 1);
    auto sy =
        scale.coord("y", 1) * (sample(tr.get("flip_v"), action, frame, true).flag(false) ? -1 : 1);
    auto m = matrix(p.coord("x") + x, p.coord("y") + y,
                    sample(tr.get("rotation_z"), action, frame).number(), sx, sy);
    return mul(m, matrix(-x, -y, 0, 1, 1));
}
Mat boneMatrix(const Json& b, const Action* action, double frame) {
    auto p = sample(b.get("anim_pos"), action, frame);
    auto scale = sample(b.get("anim_scale"), action, frame).number(1);
    return matrix(p.coord("x"), p.coord("y"), sample(b.get("anim_angle"), action, frame).number(),
                  scale, scale);
}
Pose pose(Mat m, double unit, double opacity = 1) {
    const double sx = std::hypot(m.a, m.b);
    const double sy = sx > 1e-10 ? (m.a * m.d - m.b * m.c) / sx : std::hypot(m.c, m.d);
    auto f = [](double x) {
        require(std::isfinite(x) && std::abs(x) <= 1e6, "Moho transform exceeds MAG limits.");
        return static_cast<float>(x);
    };
    return {f(m.x * unit), f(-m.y * unit), f(-std::atan2(m.b, m.a)),
            f(sx),         f(sy),          f(std::clamp(opacity, 0.0, 1.0))};
}
std::string pathString(const fs::path& path) {
    auto s = path.generic_u8string();
    return std::string(s.begin(), s.end());
}
std::string cleanName(std::string s, std::string fallback) {
    if (s.empty() || s.size() > 900) {
        return fallback;
    }
    for (char& c : s) {
        if (static_cast<unsigned char>(c) < 32 || c == 127) {
            c = '_';
        }
    }
    if (s.starts_with("@mag/")) {
        s = "Moho " + s;
    }
    return s;
}
std::string uniqueName(std::set<std::string>& names, std::string s, std::string fallback) {
    s = cleanName(std::move(s), std::move(fallback));
    auto base = s;
    for (unsigned n = 2; !names.insert(s).second; ++n) {
        s = base + " " + std::to_string(n);
    }
    return s;
}
std::string lower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return s;
}
struct ImageFile {
    fs::path path;
    MohoImage image;
    Crop crop;
};
class Assets {
    fs::path root;
    const MohoImageLoader& loader;
    std::map<std::string, std::vector<fs::path>> byName;
    std::map<fs::path, std::size_t> ids;
    std::size_t bytes = 0;

  public:
    std::vector<ImageFile> images;
    Assets(const fs::path& file, const MohoImageLoader& read)
        : root(fs::weakly_canonical(fs::absolute(file)).parent_path()), loader(read) {
        std::error_code ec;
        fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied,
                                            ec),
            end;
        unsigned seen = 0;
        while (!ec && it != end) {
            require(++seen <= 30000,
                    "Too many files next to Moho project; move it into a smaller folder.");
            if (it.depth() >= 8 || it->is_symlink(ec)) {
                it.disable_recursion_pending();
            }
            if (!ec && !it->is_symlink(ec) && it->is_regular_file(ec) &&
                lower(pathString(it->path().extension())) == ".png") {
                byName[lower(pathString(it->path().filename()))].push_back(it->path());
            }
            ec.clear();
            it.increment(ec);
        }
    }
    std::size_t get(std::string ref) {
        std::replace(ref.begin(), ref.end(), '\\', '/');
        auto relative = fs::path(std::u8string(ref.begin(), ref.end()));
        auto name = lower(pathString(relative.filename()));
        require(!name.empty() && lower(pathString(relative.extension())) == ".png",
                "Moho importer currently requires external PNG image layers.");
        auto candidates = byName.find(name);
        if (candidates == byName.end()) {
            throw std::runtime_error("Missing Moho sprite: " + ref +
                                     ". Put the PNGs in a Sprites folder next to the project.");
        }
        fs::path file;
        // Prefer the exact project-relative path only if enumerated inside the local project tree.
        if (!relative.is_absolute() && !relative.has_root_name() &&
            ref.find(':') == std::string::npos) {
            auto expected = (root / relative).lexically_normal();
            for (const auto& c : candidates->second) {
                if (c.lexically_normal() == expected) {
                    file = c;
                    break;
                }
            }
        }
        if (file.empty()) {
            if (candidates->second.size() != 1) {
                throw std::runtime_error("Ambiguous Moho sprite filename: " + name);
            }
            file = candidates->second.front();
        }
        if (auto found = ids.find(file); found != ids.end()) {
            return found->second;
        }
        auto im = loader(file);
        require(im.width && im.height && im.width <= 8190 && im.height <= 8190 &&
                    im.pixels.size() == std::uint64_t(im.width) * im.height * 4 &&
                    im.pixels.size() <= maxImageBytes - bytes,
                "Moho images exceed atlas limits.");
        bytes += im.pixels.size();
        auto i = images.size();
        ids.emplace(file, i);
        images.push_back({file, std::move(im), {}});
        return i;
    }
    MohoImage pack() {
        require(!images.empty(), "No supported PNG image layers in Moho document.");
        std::vector<std::size_t> order(images.size());
        std::iota(order.begin(), order.end(), 0);
        std::stable_sort(order.begin(), order.end(), [&](auto a, auto b) {
            return images[a].image.height > images[b].image.height;
        });
        unsigned w = 256, h = 0;
        for (; w <= 8192; w *= 2) {
            unsigned x = 1, y = 1, row = 0;
            bool fits = true;
            for (auto i : order) {
                auto& image = images[i];
                unsigned iw = image.image.width, ih = image.image.height;
                if (iw + 2 > w) {
                    fits = false;
                    break;
                }
                if (x + iw + 1 > w) {
                    x = 1;
                    y += row + 2;
                    row = 0;
                }
                if (y + ih + 1 > 8192) {
                    fits = false;
                    break;
                }
                image.crop = {x, y, iw, ih};
                x += iw + 2;
                row = std::max(row, ih);
            }
            h = y + row + 1;
            if (fits && h <= 8192 && std::uint64_t(w) * h * 4 <= maxImageBytes &&
                (h <= w * 2 || w == 8192)) {
                break;
            }
        }
        require(w <= 8192, "Moho sprites cannot fit one 8192x8192 MAG atlas.");
        MohoImage out{w, h, Bytes(std::size_t(w) * h * 4)};
        for (auto& im : images) {
            auto c = im.crop;
            for (unsigned y = 0; y < c.height; ++y) {
                std::copy_n(im.image.pixels.data() + std::size_t(y) * c.width * 4,
                            std::size_t(c.width) * 4,
                            out.pixels.data() + (std::size_t(c.y + y) * w + c.x) * 4);
            }
        }
        return out;
    }
};

struct LayerNode {
    const Json* layer;
    const Json* selectedChild = nullptr; // Parent switch selects this child by its name.
};
using Chain = std::vector<LayerNode>;
struct Rig {
    Chain chain;
    const Json::List* bones = nullptr;
    std::vector<std::uint32_t> ids;
    std::vector<Mat> rest;
    std::map<std::size_t, std::uint32_t> pins;
    std::map<std::uint32_t, double> endpoints;
    std::uint32_t root = noBone;
};
struct Flat {
    Chain chain;
    int rig = -1, bone = -1;
    std::size_t image = 0;
};
struct Evaluated {
    Frame frame;
    std::vector<Pose> sprites;
    std::vector<bool> visible;
};
void scanActionFrames(const Json& j, std::map<std::string, unsigned>& durations) {
    if (auto object = std::get_if<Json::Object>(&j.data)) {
        for (const auto& a : j.get("actions").list()) {
            auto id = a.get("uuid").str();
            if (a.get("pose").object() && durations.contains(id)) {
                durations[id] = std::max(durations[id], lastFrame(a.get("pose")));
            }
        }
        for (const auto& [key, value] : *object) {
            if (key != "actions" && key != "thumbnail") {
                scanActionFrames(value, durations);
            }
        }
    } else if (auto list = std::get_if<Json::List>(&j.data)) {
        for (const auto& value : *list) {
            scanActionFrames(value, durations);
        }
    }
}
bool layerVisible(const LayerNode& node, const Action* action, double frame) {
    auto& l = *node.layer;
    if (!l.get("visible").boolean(true) || l.get("edit_only").boolean()) {
        return false;
    }
    if (!sample(l.get("layer_effects").get("visibility"), action, frame, true).flag(true)) {
        return false;
    }
    if (node.selectedChild) {
        auto name = sample(l.get("switch_keys"), action, frame, true).str();
        return name == node.selectedChild->get("name").str();
    }
    return true;
}
void addEvents(const Json& ch, const Action& action, std::set<unsigned>& events,
               unsigned duration) {
    const auto& c = channel(ch, &action);
    if (&c == &ch) {
        return;
    }
    for (auto& w : c.get("when").list()) {
        auto f = w.num();
        if (f >= 0 && f <= duration) {
            events.insert(static_cast<unsigned>(f));
        }
    }
}
bool changed(const Pose& a, const Pose& b) {
    return std::abs(a.x - b.x) > 0.005f || std::abs(a.y - b.y) > 0.005f ||
           std::abs(std::remainder(a.rotation - b.rotation, 6.283185307f)) > 0.0001f ||
           std::abs(a.scaleX - b.scaleX) > 0.0001f || std::abs(a.scaleY - b.scaleY) > 0.0001f ||
           std::abs(a.opacity - b.opacity) > 0.001f;
}
Pose offset(const Pose& a, const Pose& b) {
    auto ratio = [](float x, float y) {
        return std::abs(x) > 0.00001f ? std::clamp(y / x, 0.001f, 10.0f) : 1.0f;
    };
    return {b.x - a.x,
            b.y - a.y,
            std::remainder(b.rotation - a.rotation, 6.283185307f),
            ratio(a.scaleX, b.scaleX),
            ratio(a.scaleY, b.scaleY),
            b.opacity - a.opacity};
}
class Scene {
    Assets& assets;
    std::set<std::string> warnings, boneNames, spriteNames;
    std::vector<Rig> rigs;
    std::vector<Flat> flats;
    std::vector<const Json*> boneSources;
    std::vector<const Json*> sourceBones;
    std::map<std::string, std::string> smartNames;
    Animation geometry;
    double unit = 1;
    std::size_t work = 0;
    void warn(std::string s) {
        warnings.insert(std::move(s));
    }
    std::uint32_t addBone(std::string name, std::uint32_t parent, const Json* source) {
        require(geometry.bones.size() < 1024, "Too many bones in Moho document.");
        auto id = static_cast<std::uint32_t>(geometry.bones.size());
        geometry.bones.push_back({uniqueName(boneNames, std::move(name), "Bone"), parent});
        boneSources.push_back(source);
        return id;
    }
    bool isController(const Json& b) const {
        for (auto key : {"bone_smartaction_uuid_c", "bone_smartaction_uuid_cc"}) {
            if (smartNames.contains(b.get(key).str())) {
                return true;
            }
        }
        // Older versions may not store the explicit UUID fields.
        for (const auto& a : b.get("anim_angle").get("actions").list()) {
            auto it = smartNames.find(a.get("uuid").str());
            if (it != smartNames.end() &&
                (it->second == b.get("name").str() || it->second == b.get("name").str() + " 2")) {
                return true;
            }
        }
        return false;
    }
    static void indices(const Json& ch, const std::function<void(std::size_t)>& use,
                        std::size_t size) {
        for (const auto& v : ch.get("val").list()) {
            auto n = v.num(-1);
            if (n >= 0 && n < static_cast<double>(size) && std::floor(n) == n) {
                use(static_cast<std::size_t>(n));
            }
        }
        for (const auto& a : ch.get("actions").list()) {
            for (const auto& v : a.get("pose").get("val").list()) {
                auto n = v.num(-1);
                if (n >= 0 && n < static_cast<double>(size) && std::floor(n) == n) {
                    use(static_cast<std::size_t>(n));
                }
            }
        }
    }
    static bool hasLock(const Json& channel) {
        for (const auto& v : channel.get("val").list()) {
            if (v.boolean()) {
                return true;
            }
        }
        for (const auto& a : channel.get("actions").list()) {
            for (const auto& v : a.get("pose").get("val").list()) {
                if (v.boolean()) {
                    return true;
                }
            }
        }
        return false;
    }
    void buildRig(const Json& layer, const Chain& chain) {
        Rig rig;
        rig.chain = chain;
        rig.bones = &layer.get("skeleton").get("bones").list();
        const auto& bs = *rig.bones;
        require(bs.size() < 1024, "Moho skeleton exceeds MAG bone limit.");
        rig.root = addBone(layer.get("name").str() + " rig", noBone, nullptr);
        rig.ids.assign(bs.size(), noBone);
        rig.rest.resize(bs.size());
        std::vector<bool> needed(bs.size()), controller(bs.size()), omit(bs.size()),
            targets(bs.size());
        std::vector<std::vector<std::size_t>> users(bs.size());
        const auto valid = [&](double i) {
            return i >= 0 && i < static_cast<double>(bs.size()) && std::floor(i) == i;
        };
        for (std::size_t i = 0; i < bs.size(); ++i) {
            const auto& b = bs[i];
            sourceBones.push_back(&b);
            controller[i] = isController(b);
            auto parent = b.get("parent").num(-1);
            require(parent == -1 || valid(parent), "Moho bone parent is invalid.");
            if (parent >= 0) {
                needed[static_cast<std::size_t>(parent)] = true;
            }
            indices(
                b.get("anim_parent"),
                [&](auto n) {
                    if (n != i) {
                        needed[n] = true;
                    }
                },
                bs.size());
            for (auto key :
                 {"angle_control_parent", "pos_control_parent", "scale_control_parent"}) {
                double n = b.get(key).num(-1);
                if (valid(n)) {
                    needed[static_cast<std::size_t>(n)] = true;
                }
            }
            indices(
                b.get("target_bone"),
                [&](auto n) {
                    targets[n] = true;
                    users[n].push_back(i);
                },
                bs.size());
        }
        std::function<void(const Json::List&)> bindings = [&](const Json::List& layers) {
            for (const auto& l : layers) {
                double n = l.get("parent_bone").num(-1);
                if (valid(n)) {
                    needed[static_cast<std::size_t>(n)] = true;
                }
                if (l.get("type").str() != "BoneLayer") {
                    bindings(l.get("layers").list());
                }
            }
        };
        bindings(layer.get("layers").list());
        for (std::size_t i = 0; i < bs.size(); ++i) {
            // Preserve a dual-purpose driver if it really parents or carries artwork.
            // Explicit UUID-linked, unbound leaf controls are virtual even when Moho
            // gave them nonzero strength (e.g. a target-driven Shadow control).
            omit[i] = controller[i] && !needed[i] && !targets[i];
        }
        for (std::size_t i = 0; i < bs.size(); ++i) {
            if (targets[i] && !needed[i] && std::abs(bs[i].get("length").num()) < 0.000001) {
                // Remove target-only points once their users can be represented as
                // pins, or are virtual action controls themselves.
                omit[i] = std::all_of(users[i].begin(), users[i].end(), [&](auto user) {
                    return omit[user] || bs[user].get("length").num() > 0.000001;
                });
            }
        }
        std::vector<unsigned char> state(bs.size());
        std::function<void(std::size_t)> insert = [&](std::size_t i) {
            if (state[i] == 2) {
                return;
            }
            require(state[i] != 1, "Moho skeleton contains a parent cycle.");
            state[i] = 1;
            const auto& b = bs[i];
            auto parent = b.get("parent").num(-1);
            auto local = boneMatrix(b, nullptr, 0);
            auto p = rig.root;
            if (parent >= 0) {
                auto j = static_cast<std::size_t>(parent);
                insert(j);
                rig.rest[i] = mul(rig.rest[j], local);
                p = rig.ids[j];
            } else {
                rig.rest[i] = local;
            }
            if (!omit[i]) {
                require(p != noBone, "Cannot remove an in-use Moho bone.");
                rig.ids[i] = addBone(b.get("name").str(), p, &b);
            }
            if (b.get("anim_parent").get("when").list().size() > 1 ||
                b.get("angle_control_parent").num(-1) >= 0 ||
                b.get("pos_control_parent").num(-1) >= 0 ||
                b.get("scale_control_parent").num(-1) >= 0 || b.get("fixed_angle").boolean()) {
                warn("Advanced Moho constraints, fixed-angle behavior, animated parenting and "
                     "linked-bone controllers are approximated or not solved.");
            }
            state[i] = 2;
        };
        for (std::size_t i = 0; i < bs.size(); ++i) {
            insert(i);
        }
        for (std::size_t i = 0; i < bs.size(); ++i) {
            if (omit[i]) {
                continue;
            }
            bool targeted = false;
            indices(bs[i].get("target_bone"), [&](auto) { targeted = true; }, bs.size());
            if (!targeted && !hasLock(bs[i].get("ik_lock"))) {
                continue;
            }
            const double length = bs[i].get("length").num();
            if (length <= 0.000001) {
                warn("A zero-length Moho IK limb was not converted.");
                continue;
            }
            const bool single = bs[i].get("parent").num(-1) < 0;
            auto tip = noBone;
            double nearest = 0.025;
            for (std::size_t j = 0; !single && j < bs.size(); ++j) {
                if (omit[j] || bs[j].get("parent").num(-1) != static_cast<double>(i)) {
                    continue;
                }
                auto p = sample(bs[j].get("anim_pos"), nullptr, 0);
                double dist = std::hypot(p.coord("x") - length, p.coord("y"));
                if (dist < nearest) {
                    nearest = dist;
                    tip = rig.ids[j];
                }
            }
            if (tip == noBone) {
                // MAG pins a joint origin, whereas Moho pins the actual bone tip.
                auto name = bs[i].get("name").str() + " IK tip";
                if (single) {
                    // The synthetic rig root must not rotate to aim an independent
                    // root bone. Mark the endpoint for a one-link solve.
                    if (name.size() > 870) {
                        name = "IK tip";
                    }
                    auto seed = name;
                    for (unsigned n = 2; boneNames.contains(name + " [Single IK]"); ++n) {
                        name = seed + " " + std::to_string(n);
                    }
                    name += " [Single IK]";
                }
                tip = addBone(std::move(name), rig.ids[i], nullptr);
                rig.endpoints.emplace(tip, length);
            }
            rig.pins.emplace(i, tip);
        }
        rigs.push_back(std::move(rig));
    }
    void walk(const Json::List& layers, Chain chain, int rig, int bound, unsigned depth) {
        require(depth < 64, "Moho layer nesting is too deep.");
        for (const auto& l : layers) {
            auto kind = l.get("type").str();
            auto current = chain;
            if (!current.empty() && current.back().layer->get("type").str() == "SwitchLayer") {
                current.back().selectedChild = &l;
            }
            current.push_back({&l});
            if (l.get("masking").num() != 0 || l.get("group_mask").num() != 0) {
                warn("Layer masks/clipping are not reproduced; masked artwork may look different.");
            }
            if (l.get("blend_mode").num() != 0 || l.get("animated_layer_effects").boolean()) {
                warn("Moho blend modes and advanced layer effects are not reproduced.");
            }
            int nextBound = bound;
            double parent = l.get("parent_bone").num(-1);
            if (rig >= 0 && parent >= 0) {
                require(parent < static_cast<double>(rigs[rig].ids.size()) &&
                            std::floor(parent) == parent,
                        "Moho layer references an invalid bone.");
                nextBound = static_cast<int>(parent);
            }
            if (kind == "BoneLayer") {
                if (rig >= 0) {
                    warn("Nested bone layers are imported as independent rigs.");
                }
                // Retain transforms of the actual rig root. Group folders are not sprites/bones.
                buildRig(l, current);
                walk(l.get("layers").list(), {}, static_cast<int>(rigs.size() - 1), -1, depth + 1);
            } else if (kind == "ImageLayer") {
                require(flats.size() < 10000, "Too many Moho image layers.");
                auto ref = l.get("image_fileref").get("path").str(l.get("image_path").str());
                auto image = assets.get(ref);
                auto name = uniqueName(spriteNames, l.get("name").str(), "Sprite");
                auto bone = rig < 0         ? noBone
                            : nextBound < 0 ? rigs[rig].root
                                            : rigs[rig].ids[nextBound];
                const auto& im = assets.images[image].image;
                geometry.sprites.push_back({name,
                                            0,
                                            bone,
                                            {0, 0, im.width, im.height},
                                            float(im.width) / 2,
                                            float(im.height) / 2});
                flats.push_back({std::move(current), rig, nextBound, image});
                if (parent == -1 && rig >= 0 && nextBound < 0) {
                    warn("Flexi/weighted Moho bindings are approximated as rigid layer bindings.");
                }
            } else if (!l.get("layers").list().empty()) {
                walk(l.get("layers").list(), std::move(current), rig, nextBound, depth + 1);
            } else if (kind != "MeshLayer" || !l.get("mesh").get("shapes").list().empty()) {
                warn("Non-image Moho layers are skipped (vectors, text, particles, etc.).");
            }
        }
    }
    Mat chainMatrix(const Chain& chain, const Action* action, double f) const {
        Mat m;
        for (auto& n : chain) {
            m = mul(m, layerMatrix(*n.layer, action, f));
        }
        return m;
    }
    void rootOffset(Pose& p) const {
        p.x += geometry.width / 2.0f;
        p.y += geometry.height / 2.0f;
    }
    bool visibility(const Flat& f, const Action* action, double frame) const {
        auto visible = [&](const Chain& c) {
            return std::all_of(c.begin(), c.end(),
                               [&](auto& n) { return layerVisible(n, action, frame); });
        };
        return visible(f.chain) && (f.rig < 0 || visible(rigs[f.rig].chain));
    }
    double opacity(const Flat& f, const Action* action, double frame) const {
        double alpha = 1;
        auto add = [&](const Chain& c) {
            for (auto& n : c) {
                alpha *=
                    sample(n.layer->get("layer_effects").get("alpha"), action, frame).number(1);
            }
        };
        add(f.chain);
        if (f.rig >= 0) {
            add(rigs[f.rig].chain);
        }
        return alpha;
    }
    std::set<unsigned> visibilityEvents(const Flat& f, const Action& action) const {
        std::set<unsigned> events{0, action.duration};
        auto add = [&](const Chain& c) {
            for (auto& n : c) {
                addEvents(n.layer->get("layer_effects").get("visibility"), action, events,
                          action.duration);
                if (n.selectedChild) {
                    addEvents(n.layer->get("switch_keys"), action, events, action.duration);
                }
            }
        };
        add(f.chain);
        if (f.rig >= 0) {
            add(rigs[f.rig].chain);
        }
        return events;
    }
    Pose spritePose(std::size_t i, const Action* action, double frame) const {
        auto& f = flats[i];
        Mat m = chainMatrix(f.chain, action, frame);
        if (f.rig >= 0 && f.bone >= 0) {
            m = mul(inverse(rigs[f.rig].rest[f.bone]), m);
        }
        const auto& l = *f.chain.back().layer;
        auto& s = geometry.sprites[i];
        m = mul(m, matrix(0, 0, 0, l.get("width").num(s.crop.width / unit) * unit / s.crop.width,
                          l.get("height").num(s.crop.height / unit) * unit / s.crop.height));
        auto p = pose(m, unit, opacity(f, action, frame));
        if (f.rig < 0) {
            rootOffset(p);
        }
        return p;
    }
    double driverValue(const Action& a, const Action* clip, double frame) const {
        if (!a.driver || std::abs(a.span) < 0.00001) {
            return 0;
        }
        const auto& angle = a.driver->get("anim_angle");
        return std::clamp((sample(angle, clip, frame).number() - a.neutral) / a.span, 0.0, 1.0);
    }
    double actionValue(const Action& a, unsigned frame) const {
        if (!a.driver || std::abs(a.span) < 0.00001) {
            return double(frame) / std::max(1u, a.duration);
        }
        const auto& ch = a.driver->get("anim_angle");
        return std::clamp((sample(ch, &a, frame).number() - a.neutral) / a.span, 0.0, 1.0);
    }
    void findDriver(Action& a) {
        const Json* named = nullptr;
        std::string target = a.name;
        if (target.ends_with(" 2")) {
            target.resize(target.size() - 2);
        }
        for (const auto* b : sourceBones) {
            if (b->get("bone_smartaction_uuid_c").str() == a.id ||
                b->get("bone_smartaction_uuid_cc").str() == a.id) {
                a.driver = b;
                break;
            }
            if (b->get("name").str() == target && isController(*b)) {
                named = b;
            }
        }
        if (!a.driver) {
            a.driver = named;
        }
        a.endpoint = a.duration;
        if (!a.driver) {
            return;
        }
        auto& ch = a.driver->get("anim_angle");
        a.neutral = sample(ch, nullptr, 0).number();
        const auto& c = channel(ch, &a);
        if (&c != &ch) {
            // Some actions return to neutral after intermediate motion; select
            // the largest authored deflection, not blindly the last key.
            for (const auto& t : c.get("when").list()) {
                auto f = t.num();
                if (f < 0 || f > a.duration) {
                    continue;
                }
                auto delta = sample(ch, &a, f).number() - a.neutral;
                if (std::abs(delta) > std::abs(a.span)) {
                    a.span = delta;
                    a.endpoint = static_cast<unsigned>(f);
                }
            }
        }
        if (std::abs(a.span) < 0.00001) {
            // Empty opposite-direction actions still correspond to a control.
            // Preserve the dial without driving any physical bone.
            a.endpoint = a.duration;
        }
    }
    std::vector<Mat> world(const Frame& frame) const {
        std::vector<Mat> result(geometry.bones.size());
        for (std::size_t i = 0; i < geometry.bones.size(); ++i) {
            const auto& p = frame.bones[i];
            auto m = matrix(p.x, p.y, p.rotation, p.scaleX, p.scaleY);
            auto parent = geometry.bones[i].parent;
            result[i] = parent == noBone ? m : mul(result[parent], m);
        }
        return result;
    }
    void importIK(Clip& clip, const Action* action, unsigned start) {
        auto& a = clip.animation;
        for (const auto& rig : rigs) {
            const auto& bones = *rig.bones;
            for (const auto& [i, tip] : rig.pins) {
                const auto& targetChannel = bones[i].get("target_bone");
                const auto middle = rig.ids[i];
                const auto root = a.bones[middle].parent;
                if (root == noBone || clip.ik.contains(tip)) {
                    warn("Some Moho IK targets cannot be mapped to a MAG limb.");
                    continue;
                }
                KeyTrack keys;
                bool pinned = false;
                const auto& first = a.frames.front();
                const auto& mid = first.bones[middle];
                const auto& end = first.bones[tip];
                const float bend = std::remainder(mid.rotation + std::atan2(end.y, end.x) -
                                                      std::atan2(mid.y, mid.x),
                                                  6.283185307f);
                const bool reverse = bend < 0;
                std::optional<Pose> locked;
                for (std::size_t f = 0; f < a.frames.size(); ++f) {
                    auto target = sample(targetChannel, action, start + double(f), true).number(-1);
                    Pose p;
                    auto positions = world(a.frames[f]);
                    if (target >= 0 && target < static_cast<double>(rig.ids.size()) &&
                        std::floor(target) == target) {
                        auto id = rig.ids[static_cast<std::size_t>(target)];
                        if (id == tip || id == middle || id == root) {
                            keys[f] = std::nullopt;
                            continue;
                        }
                        Mat w;
                        if (id != noBone) {
                            w = positions[id];
                        } else {
                            // Source-only target point: evaluate its Moho coordinates
                            // without adding a visible skeleton bone.
                            auto n = static_cast<std::size_t>(target);
                            auto m = boneMatrix(bones[n], action, start + double(f));
                            auto parent = bones[n].get("parent").num(-1);
                            if (parent >= 0 &&
                                rig.ids[static_cast<std::size_t>(parent)] != noBone) {
                                w = mul(
                                    positions[rig.ids[static_cast<std::size_t>(parent)]],
                                    matrix(m.x * unit, -m.y * unit, -std::atan2(m.b, m.a), 1, 1));
                            } else {
                                w = mul(positions[rig.root],
                                        matrix(m.x * unit, -m.y * unit, 0, 1, 1));
                            }
                        }
                        p = {static_cast<float>(w.x), static_cast<float>(w.y), 0, 1, 1,
                             reverse ? 1.0f : 0.0f};
                        locked.reset();
                    } else if (sample(bones[i].get("ik_lock"), action, start + double(f), true)
                                   .flag(false)) {
                        // When no explicit target exists, hold the FK tip at the
                        // lock activation position. This approximates Moho lock coordinates.
                        if (!locked) {
                            auto w = positions[tip];
                            locked = Pose{static_cast<float>(w.x), static_cast<float>(w.y), 0, 1, 1,
                                          reverse ? 1.0f : 0.0f};
                            warn("Moho IK locks without explicit targets use sampled tip "
                                 "positions.");
                        }
                        p = *locked;
                    } else {
                        locked.reset();
                        keys[f] = std::nullopt;
                        continue;
                    }
                    try {
                        (void)solveIK(a, f, tip, p.x, p.y, reverse);
                        keys[f] = p;
                        pinned = true;
                    } catch (const std::exception&) {
                        keys[f] = std::nullopt;
                        warn("Some Moho IK samples cannot be solved using MAG's limb constraints.");
                    }
                }
                if (pinned) {
                    clip.ik.emplace(tip, std::move(keys));
                }
            }
        }
        if (!clip.ik.empty()) {
            // Fixed-angle foot bones keep their sampled global orientation as
            // the parent chain solves. This is a baked approximation, not a
            // separate live fixed-angle constraint.
            auto neutral = evaluate(nullptr, 0).frame;
            auto restWorld = world(neutral);
            for (std::size_t f = 0; f < a.frames.size(); ++f) {
                auto solved = constrainedFrame(a, f, clip.ik);
                for (std::size_t i = 0; i < boneSources.size(); ++i) {
                    if (!boneSources[i] || !boneSources[i]->get("fixed_angle").boolean()) {
                        continue;
                    }
                    auto parent = a.bones[i].parent;
                    if (parent == noBone) {
                        continue;
                    }
                    auto w = world(solved);
                    double desired =
                        std::atan2(restWorld[i].b, restWorld[i].a) +
                        std::remainder(a.frames[f].bones[i].rotation - neutral.bones[i].rotation,
                                       6.283185307f);
                    double angle = desired - std::atan2(w[parent].b, w[parent].a);
                    auto& p = a.frames[f].bones[i];
                    p.rotation +=
                        static_cast<float>(std::remainder(angle - p.rotation, 6.283185307));
                    solved.bones[i].rotation = p.rotation;
                }
            }
        }
    }

  public:
    Scene(const Json& doc, Assets& source) : assets(source) {
        auto& pd = doc.get("project_data");
        auto width = pd.get("width").num(), height = pd.get("height").num(),
             fps = pd.get("fps").num(24);
        require(width >= 1 && width <= 8192 && height >= 1 && height <= 8192 && fps >= 1 &&
                    fps <= 240,
                "Moho project stage or FPS outside MAG limits.");
        geometry.width = static_cast<unsigned>(width);
        geometry.height = static_cast<unsigned>(height);
        geometry.fps = static_cast<unsigned>(std::lround(fps));
        unit = geometry.height / 2.0;
        for (const auto& a : doc.get("actions_list").list()) {
            if (a.get("type").str() == "smart_bone" && !a.get("uuid").str().empty()) {
                smartNames.emplace(a.get("uuid").str(), a.get("name").str());
            }
        }
        walk(doc.get("layers").list(), {}, -1, -1, 0);
        require(!flats.empty(), "Moho project contains no supported PNG image layers.");
        warn("2D layer transforms and numeric interpolation are approximated; camera, shear, "
             "3D rotations, physics and Moho-specific deformers are not reproduced.");
    }
    void atlas(const std::string& path, const MohoImage& im) {
        geometry.atlases = {{path, im.width, im.height}};
        for (std::size_t i = 0; i < flats.size(); ++i) {
            geometry.sprites[i].crop = assets.images[flats[i].image].crop;
        }
    }
    Evaluated evaluate(const Action* action, double frame) const {
        Evaluated out;
        out.frame.bones.resize(geometry.bones.size());
        for (const auto& rig : rigs) {
            auto p = pose(chainMatrix(rig.chain, action, frame), unit);
            rootOffset(p);
            out.frame.bones[rig.root] = p;
            for (std::size_t i = 0; i < rig.ids.size(); ++i) {
                if (rig.ids[i] != noBone) {
                    out.frame.bones[rig.ids[i]] =
                        pose(boneMatrix((*rig.bones)[i], action, frame), unit);
                }
            }
            for (auto [id, length] : rig.endpoints) {
                out.frame.bones[id] = Pose{static_cast<float>(length * unit), 0, 0, 1, 1, 1};
            }
        }
        for (std::size_t i = 0; i < flats.size(); ++i) {
            auto p = spritePose(i, action, frame);
            bool visible = visibility(flats[i], action, frame);
            out.sprites.push_back(p);
            out.visible.push_back(visible);
            if (visible) {
                out.frame.sprites.push_back({static_cast<std::uint32_t>(i), p});
            }
        }
        return out;
    }
    std::vector<SmartControl> controls(std::vector<Action>& actions) {
        std::vector<SmartControl> out;
        std::set<std::string> names;
        auto base = evaluate(nullptr, 0);
        for (auto& action : actions) {
            findDriver(action);
            SmartControl control;
            control.name = uniqueName(names, action.name, "Moho dial");
            auto end = evaluate(&action, action.endpoint);
            for (std::size_t i = 0; i < geometry.bones.size(); ++i) {
                if (action.driver && boneSources[i] == action.driver) {
                    continue;
                }
                if (changed(base.frame.bones[i], end.frame.bones[i])) {
                    SmartEffect e;
                    e.bone = true;
                    e.target = geometry.bones[i].name;
                    e.delta = offset(base.frame.bones[i], end.frame.bones[i]);
                    e.reference = base.frame.bones[i];
                    control.effects.push_back(e);
                }
            }
            for (std::size_t i = 0; i < flats.size(); ++i) {
                auto times = visibilityEvents(flats[i], action);
                // Transform/alpha offsets use the neutral and full-strength endpoints.
                // Switch variants become discrete visibility intervals along the action.
                std::vector<std::pair<double, double>> runs;
                bool active = false, visibilityChanges = false;
                double begin = 0;
                for (auto t : times) {
                    bool v = visibility(flats[i], &action, t);
                    visibilityChanges |= v != base.visible[i];
                    double q = actionValue(action, t);
                    if (v && !active) {
                        begin = q;
                    }
                    if (!v && active) {
                        runs.emplace_back(begin, q);
                    }
                    active = v;
                }
                if (active) {
                    runs.emplace_back(begin, 1.0);
                }
                if (!visibilityChanges && !changed(base.sprites[i], end.sprites[i])) {
                    continue;
                }
                if (!base.visible[i] && runs.empty() && !changed(base.sprites[i], end.sprites[i])) {
                    continue;
                }
                SmartEffect e;
                e.target = geometry.sprites[i].name;
                e.delta = offset(base.sprites[i], end.sprites[i]);
                e.reference = base.sprites[i];
                if (visibilityChanges) {
                    if (runs.empty()) {
                        // A visible sprite that is immediately hidden by this action.
                        runs.emplace_back(0, 0.00001);
                    }
                    if (runs.size() > 1) {
                        warn("Some disjoint smart-bone visibility ranges were approximated.");
                    }
                    auto best = *std::max_element(runs.begin(), runs.end(), [](auto a, auto b) {
                        return a.second - a.first < b.second - b.first;
                    });
                    e.visibility = 3;
                    e.rangeStart = static_cast<float>(
                        std::clamp(best.first, base.visible[i] ? 0.0 : 0.000001, 0.99999));
                    e.rangeEnd = static_cast<float>(
                        std::clamp(best.second, double(e.rangeStart) + 0.000001, 1.0));
                    if (!base.visible[i]) {
                        e.reference = spritePose(i, &action, best.first * action.duration);
                        e.delta = {0, 0, 0, 1, 1, 0};
                    }
                }
                control.effects.push_back(e);
            }
            require(control.effects.size() <= 1024 && out.size() < 128,
                    "Moho smart actions exceed MAG dial limits.");
            if (!action.driver) {
                warn("Some smart actions have no identifiable driver; those dials start at zero.");
            }
            out.push_back(std::move(control));
        }
        // A master smart bone may itself turn other smart bones (e.g. synchronizing
        // many individual controls). Flatten supported dependencies recursively.
        std::vector<unsigned char> state(out.size());
        std::function<void(std::size_t)> expand = [&](std::size_t master) {
            if (state[master] == 2) {
                return;
            }
            if (state[master] == 1) {
                warn("Cyclic smart-bone dependencies cannot be fully converted.");
                return;
            }
            state[master] = 1;
            auto& target = out[master];
            for (std::size_t child = 0; child < actions.size(); ++child) {
                if (master == child || !actions[child].driver ||
                    actions[master].driver == actions[child].driver) {
                    continue;
                }
                auto& driver = actions[child];
                const auto& angle = driver.driver->get("anim_angle");
                if (&channel(angle, &actions[master]) == &angle) {
                    continue;
                }
                const float strength = static_cast<float>(
                    driverValue(driver, &actions[master], actions[master].endpoint));
                if (strength <= 0.0001f) {
                    continue;
                }
                if (state[child] == 1) {
                    warn("Cyclic smart-bone dependencies cannot be fully converted.");
                    continue;
                }
                expand(child);
                for (const auto& source : out[child].effects) {
                    auto existing = std::find_if(
                        target.effects.begin(), target.effects.end(), [&](const SmartEffect& e) {
                            return e.bone == source.bone && e.target == source.target;
                        });
                    if (existing != target.effects.end() || target.effects.size() >= 1024) {
                        continue;
                    }
                    auto effect = source;
                    if (effect.visibility == 3) {
                        // A master reaching only part of a child's travel maps the
                        // child's discrete visibility intervals into master travel.
                        if (effect.rangeStart > strength) {
                            continue;
                        }
                        effect.rangeStart = std::min(0.999999f, effect.rangeStart / strength);
                        effect.rangeEnd = std::min(1.0f, effect.rangeEnd / strength);
                        if (effect.rangeEnd <= effect.rangeStart) {
                            continue;
                        }
                    } else if (effect.visibility != 0) {
                        continue;
                    }
                    effect.delta.x *= strength;
                    effect.delta.y *= strength;
                    effect.delta.rotation *= strength;
                    effect.delta.scaleX = std::lerp(1.0f, effect.delta.scaleX, strength);
                    effect.delta.scaleY = std::lerp(1.0f, effect.delta.scaleY, strength);
                    effect.delta.opacity *= strength;
                    target.effects.push_back(std::move(effect));
                }
            }
            state[master] = 2;
        };
        for (std::size_t i = 0; i < out.size(); ++i) {
            expand(i);
        }
        if (std::any_of(out.begin(), out.end(), [](const auto& d) { return d.effects.empty(); })) {
            warn("Empty or unsupported Moho actions were retained as editable dials with no "
                 "effects.");
        }
        if (!out.empty()) {
            warn("Smart-bone actions use MAG endpoint transforms and switch intervals; nonlinear "
                 "or nested "
                 "actions, mirrored scales and multiple overlapping switch drivers may differ.");
        }
        return out;
    }
    Clip clip(std::string name, const Action* action, unsigned start, unsigned end,
              const std::vector<SmartControl>& dials, const std::vector<Action>& smart,
              bool rest = false) {
        require(end >= start && end <= 100000, "Moho animation frame range exceeds MAG limits.");
        const std::size_t count = std::size_t(end) - start + 1;
        const auto cost = count * (geometry.bones.size() + geometry.sprites.size());
        require(cost <= 1500000 - work, "Moho animation is too large to convert safely.");
        work += cost;
        Clip c;
        c.name = std::move(name);
        c.sharedRig = true;
        c.animation = geometry;
        auto& a = c.animation;
        a.loop = !rest;
        for (unsigned f = start; f <= end; ++f) {
            auto next = evaluate(action, f).frame;
            if (!a.frames.empty()) {
                // Unwrap local rotations between consecutive samples.
                auto& old = a.frames.back();
                auto near = [](float v, float previous) {
                    return previous + std::remainder(v - previous, 6.283185307f);
                };
                for (std::size_t i = 0; i < next.bones.size(); ++i) {
                    next.bones[i].rotation = near(next.bones[i].rotation, old.bones[i].rotation);
                }
                for (auto& s : next.sprites) {
                    auto it = std::lower_bound(
                        old.sprites.begin(), old.sprites.end(), s.sprite,
                        [](const SpritePose& p, unsigned id) { return p.sprite < id; });
                    if (it != old.sprites.end() && it->sprite == s.sprite) {
                        s.pose.rotation = near(s.pose.rotation, it->pose.rotation);
                    }
                }
            }
            a.frames.push_back(std::move(next));
        }
        initialize(a);
        importIK(c, action, start);
        for (std::uint32_t i = 0; i < a.bones.size(); ++i) {
            a.boneKeys.push_back(captureTrack(a, {true, i}));
        }
        for (std::uint32_t i = 0; i < a.sprites.size(); ++i) {
            a.spriteKeys.push_back(captureTrack(a, {false, i}));
        }
        c.smart = dials;
        for (std::size_t i = 0; i < smart.size(); ++i) {
            auto& keys = c.smart[i].keys;
            keys.clear();
            float previous = -1;
            for (unsigned f = start; f <= end; ++f) {
                float v = rest ? 0.0f : static_cast<float>(driverValue(smart[i], action, f));
                if (f == start || std::abs(v - previous) > 0.00001f) {
                    if (f > start && !keys.contains(f - start - 1)) {
                        keys[f - start - 1] = previous;
                    }
                    keys[f - start] = v;
                }
                previous = v;
            }
        }
        for (auto it = c.ik.begin(); it != c.ik.end();) {
            try {
                std::map<std::uint32_t, KeyTrack> single{{it->first, it->second}};
                for (std::size_t f = 0; f < a.frames.size(); ++f) {
                    (void)constrainedFrame(a, f, single, c.smart);
                }
                for (std::size_t i = 0; i < c.smart.size(); ++i) {
                    (void)constrainedFrame(a, 0, single, c.smart, static_cast<int>(i), 1);
                }
                ++it;
            } catch (const std::exception&) {
                it = c.ik.erase(it);
                warn("A converted IK chain conflicts with a dial's transforms; that chain retains "
                     "editable FK instead.");
            }
        }
        return c;
    }
    std::vector<std::string> report() const {
        return {warnings.begin(), warnings.end()};
    }
};
void be(Bytes& out, std::uint32_t n) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        out.push_back(static_cast<std::uint8_t>(n >> shift));
    }
}
void chunk(Bytes& out, std::string_view name, const Bytes& bytes) {
    be(out, static_cast<std::uint32_t>(bytes.size()));
    auto start = out.size();
    out.insert(out.end(), name.begin(), name.end());
    out.insert(out.end(), bytes.begin(), bytes.end());
    be(out, static_cast<std::uint32_t>(
                crc32(0, out.data() + start, static_cast<uInt>(out.size() - start))));
}
} // namespace

MohoImport importMoho(const fs::path& path, std::string atlasPath,
                      const MohoImageLoader& loadImage) {
    require(validAssetPath(atlasPath), "Invalid destination atlas path.");
    require(bool(loadImage), "Moho image loader is not available.");
    auto data = documentBytes(path);
    auto doc =
        Parser(std::string_view(reinterpret_cast<const char*>(data.data()), data.size())).parse();
    require(doc.get("mime_type").str() == "application/x-vnd.lm_mohodoc" &&
                doc.get("project_data").object(),
            "Unsupported Moho document. Save it in modern Moho format.");
    Assets assets(path, loadImage);
    Scene scene(doc, assets);
    MohoImport result;
    result.atlas = assets.pack();
    result.images = assets.images.size();
    scene.atlas(atlasPath, result.atlas);
    std::vector<Action> smart, regular;
    std::map<std::string, unsigned> durations;
    for (const auto& x : doc.get("actions_list").list()) {
        auto type = x.get("type").str();
        if (type != "smart_bone" && type != "regular") {
            continue;
        }
        Action a{x.get("name").str(), x.get("uuid").str()};
        if (a.id.empty() || a.name.empty()) {
            continue;
        }
        if (!durations.emplace(a.id, 0).second) {
            continue;
        }
        (type == "smart_bone" ? smart : regular).push_back(std::move(a));
    }
    require(smart.size() <= 256 && regular.size() <= 126, "Too many Moho actions.");
    scanActionFrames(doc, durations);
    for (auto* list : {&smart, &regular}) {
        for (auto& a : *list) {
            a.duration = durations[a.id];
        }
    }
    auto dials = scene.controls(smart);
    result.smartActions = dials.size();
    auto& pd = doc.get("project_data");
    double start = pd.get("start_frame").num(1), end = pd.get("end_frame").num(1);
    require(start >= 0 && end >= start && end <= 100000, "Invalid Moho project frame range.");
    auto& p = result.project;
    p.clips.push_back(scene.clip("Main", nullptr, static_cast<unsigned>(start),
                                 static_cast<unsigned>(end), dials, smart));
    for (auto& a : regular) {
        if (a.duration) {
            p.clips.push_back(scene.clip(uniqueClipName(p, cleanName(a.name, "Action")), &a, 1,
                                         a.duration, dials, smart));
        }
    }
    p.clips.push_back(scene.clip(defaultPoseName, nullptr, 0, 0, dials, smart, true));
    result.warnings = scene.report();
    // Validate with MAGX's own writer before exposing the result to the editor.
    (void)encodeProject(p, true);
    return result;
}
void writeMohoAtlas(const fs::path& destination, const MohoImage& image) {
    require(image.width && image.height && image.width <= 8192 && image.height <= 8192 &&
                image.pixels.size() == std::uint64_t(image.width) * image.height * 4,
            "Invalid Moho atlas.");
    require(!fs::exists(destination), "Atlas destination already exists; choose another name.");
    Bytes raw((std::size_t(image.width) * 4 + 1) * image.height);
    for (unsigned y = 0; y < image.height; ++y) {
        auto* row = raw.data() + std::size_t(y) * (std::size_t(image.width) * 4 + 1);
        for (unsigned x = 0; x < image.width; ++x) {
            const auto* p = image.pixels.data() + (std::size_t(y) * image.width + x) * 4;
            auto* q = row + 1 + x * 4;
            q[0] = p[2];
            q[1] = p[1];
            q[2] = p[0];
            q[3] = p[3];
        }
    }
    uLongf size = compressBound(static_cast<uLong>(raw.size()));
    Bytes compressed(size);
    require(compress2(compressed.data(), &size, raw.data(), static_cast<uLong>(raw.size()),
                      Z_BEST_SPEED) == Z_OK,
            "Cannot compress Moho atlas.");
    compressed.resize(size);
    Bytes output{137, 80, 78, 71, 13, 10, 26, 10}, header;
    be(header, image.width);
    be(header, image.height);
    header.insert(header.end(), {8, 6, 0, 0, 0});
    chunk(output, "IHDR", header);
    chunk(output, "IDAT", compressed);
    chunk(output, "IEND", {});
    std::ofstream out(destination, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(output.data()),
              static_cast<std::streamsize>(output.size()));
    out.close();
    if (!out) {
        std::error_code ec;
        fs::remove(destination, ec);
        throw std::runtime_error("Could not save the packed Moho atlas.");
    }
}
} // namespace mag
