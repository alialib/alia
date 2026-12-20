/**
 * Alia font asset builder: reads one or more YAML manifests, resolves font
 * paths/URLs (downloads via libcurl with optional cache), generates a single
 * MSDF atlas, compresses with RLE, and emits alia_fonts.h / alia_fonts.cpp.
 *
 * Multiple manifests are concatenated in order. Prefer chrome/UI icon
 * manifests before typography so widget glyph indices stay stable when apps
 * append extra faces.
 *
 * Text fonts load printable ASCII. Icon fonts (optional `icons` plus
 * `codepoints_path` or `codepoints_url`) bake only listed glyphs from a Google
 * `.codepoints` file and emit Unicode constants per icon.
 *
 * With `--web-font-dir`, it also writes `<id>.ttf` for each font into that
 * directory, for renderers that draw text with the font itself (e.g., the
 * browser, through `@font-face`). Each web font has the same glyphs as the
 * atlas, and its variable axes are pinned to the manifest's values (or to
 * their defaults), so text looks the same either way.
 *
 * Usage: alia_asset_builder <manifest.yaml>... <output.h> <output.cpp>
 * [--cache-dir <dir>] [--web-font-dir <dir>]
 */

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <msdfgen-ext.h>
#include <msdfgen.h>

#include "msdf-atlas-gen/BitmapAtlasStorage.h"
#include "msdf-atlas-gen/Charset.h"
#include "msdf-atlas-gen/FontGeometry.h"
#include "msdf-atlas-gen/ImmediateAtlasGenerator.h"
#include "msdf-atlas-gen/TightAtlasPacker.h"
#include "msdf-atlas-gen/glyph-generators.h"

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <curl/curl.h>
#include <yaml-cpp/yaml.h>

#include <hb-subset.h>
#include <hb.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include FT_TRUETYPE_TABLES_H

using namespace msdf_atlas;

namespace fs = std::filesystem;

namespace {

struct scoped_ft_library
{
    FT_Library lib = nullptr;
    ~scoped_ft_library()
    {
        if (lib)
            FT_Done_FreeType(lib);
    }
};

} // namespace

static bool
is_ident_start(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool
is_ident_char(unsigned char c)
{
    return is_ident_start(c) || (c >= '0' && c <= '9');
}

struct FontEntry
{
    std::string path; // resolved local path (TTF)
    std::string id; // from manifest; must be a valid C identifier
    /// If empty, load printable ASCII; otherwise icon font with these
    /// (name, codepoint) pairs in manifest order.
    std::vector<std::pair<std::string, uint32_t>> icon_codepoints;
    /// Optional variable-font design coordinates by OpenType axis tag.
    std::vector<std::pair<std::string, double>> variation_axes;
};

static int
apply_variation_axes(
    FontEntry const& entry,
    msdfgen::FreetypeHandle* ft,
    msdfgen::FontHandle* font)
{
    if (entry.variation_axes.empty())
        return 0;

    std::vector<msdfgen::FontVariationAxis> available_axes;
    if (!msdfgen::listFontVariationAxes(available_axes, ft, font))
    {
        fprintf(
            stderr,
            "Font '%s': variable axes were requested, but this font does not "
            "expose variation axes\n",
            entry.id.c_str());
        return 1;
    }

    auto canonicalize = [](std::string s) {
        std::string out;
        out.reserve(s.size());
        for (char c : s)
        {
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
                || (c >= '0' && c <= '9'))
            {
                if (c >= 'A' && c <= 'Z')
                    out.push_back(char(c - 'A' + 'a'));
                else
                    out.push_back(c);
            }
        }
        return out;
    };

    auto normalized_axis_alias = [&](std::string const& requested) {
        std::string norm = canonicalize(requested);
        if (norm == "wght")
            return std::string("weight");
        if (norm == "wdth")
            return std::string("width");
        if (norm == "opsz")
            return std::string("opticalsize");
        if (norm == "slnt")
            return std::string("slant");
        if (norm == "ital")
            return std::string("italic");
        return norm;
    };

    std::unordered_map<std::string, msdfgen::FontVariationAxis const*> axis_lookup;
    for (auto const& axis : available_axes)
    {
        std::string key = canonicalize(axis.name ? axis.name : "");
        axis_lookup[key] = &axis;
    }

    for (auto const& axis_req : entry.variation_axes)
    {
        std::string key = normalized_axis_alias(axis_req.first);
        auto it = axis_lookup.find(key);
        if (it == axis_lookup.end())
        {
            fprintf(
                stderr,
                "Font '%s': unknown variation axis '%s' (available:",
                entry.id.c_str(),
                axis_req.first.c_str());
            for (auto const& axis : available_axes)
                fprintf(stderr, " %s", axis.name ? axis.name : "<null>");
            fprintf(stderr, " )\n");
            return 1;
        }

        auto const& axis = *it->second;
        double requested = axis_req.second;
        double min_v = axis.minValue;
        double max_v = axis.maxValue;
        double applied = requested;
        if (applied < min_v)
            applied = min_v;
        if (applied > max_v)
            applied = max_v;

        if (applied != requested)
        {
            fprintf(
                stderr,
                "Font '%s': axis '%s' value %.4f out of range [%.4f, %.4f], "
                "clamped to %.4f\n",
                entry.id.c_str(),
                axis_req.first.c_str(),
                requested,
                min_v,
                max_v,
                applied);
        }

        char const* axis_name = it->second->name;
        if (!axis_name
            || !msdfgen::setFontVariationAxis(ft, font, axis_name, applied))
        {
            fprintf(
                stderr,
                "Font '%s': failed to set variation axis '%s' to %.4f\n",
                entry.id.c_str(),
                axis_req.first.c_str(),
                applied);
            return 1;
        }
    }

    return 0;
}

/// Cap height in font units (same coordinate system as `face->ascender`).
static double
cap_height_font_units(FT_Face face)
{
    TT_OS2 const* os2 = static_cast<TT_OS2 const*>(
        FT_Get_Sfnt_Table(face, FT_SFNT_OS2));
    if (os2 && os2->sCapHeight != 0)
        return static_cast<double>(os2->sCapHeight);
    if (FT_Load_Char(face, 'H', FT_LOAD_NO_SCALE) == 0)
        return static_cast<double>(face->glyph->metrics.horiBearingY);
    return static_cast<double>(face->ascender);
}

/// Mirrors [`apply_variation_axes`] using FreeType on a standalone `FT_Face`
/// (same axis matching and clamping as msdfgen).
/// `ft_library` must be the `FT_Library` that owns `face` (for `FT_Done_MM_Var`).
static int
apply_variation_axes_ft(
    FontEntry const& entry, FT_Face face, FT_Library ft_library)
{
    if (entry.variation_axes.empty())
        return 0;

    auto canonicalize = [](std::string s) {
        std::string out;
        out.reserve(s.size());
        for (char c : s)
        {
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
                || (c >= '0' && c <= '9'))
            {
                if (c >= 'A' && c <= 'Z')
                    out.push_back(char(c - 'A' + 'a'));
                else
                    out.push_back(c);
            }
        }
        return out;
    };

    auto normalized_axis_alias = [&](std::string const& requested) {
        std::string norm = canonicalize(requested);
        if (norm == "wght")
            return std::string("weight");
        if (norm == "wdth")
            return std::string("width");
        if (norm == "opsz")
            return std::string("opticalsize");
        if (norm == "slnt")
            return std::string("slant");
        if (norm == "ital")
            return std::string("italic");
        return norm;
    };

    if (!(face->face_flags & FT_FACE_FLAG_MULTIPLE_MASTERS))
    {
        fprintf(
            stderr,
            "Font '%s': variable axes were requested, but this font does not "
            "expose variation axes\n",
            entry.id.c_str());
        return 1;
    }

    FT_MM_Var* master = nullptr;
    if (FT_Get_MM_Var(face, &master))
        return 1;

    struct mm_var_guard
    {
        FT_Library lib;
        FT_MM_Var* m;
        ~mm_var_guard()
        {
            if (m)
                FT_Done_MM_Var(lib, m);
        }
    } guard{ft_library, master};

    std::unordered_map<std::string, unsigned> axis_index_by_key;
    std::vector<double> axis_min;
    std::vector<double> axis_max;
    axis_min.reserve(master->num_axis);
    axis_max.reserve(master->num_axis);
    for (unsigned i = 0; i < master->num_axis; ++i)
    {
        FT_Var_Axis const& ax = master->axis[i];
        std::string key = canonicalize(ax.name ? ax.name : "");
        axis_index_by_key[key] = i;
        axis_min.push_back(static_cast<double>(ax.minimum) / 65536.0);
        axis_max.push_back(static_cast<double>(ax.maximum) / 65536.0);
    }

    std::vector<FT_Fixed> coords(master->num_axis);
    if (FT_Get_Var_Design_Coordinates(
            face, FT_UInt(coords.size()), coords.data()))
        return 1;

    for (auto const& axis_req : entry.variation_axes)
    {
        std::string key = normalized_axis_alias(axis_req.first);
        auto it = axis_index_by_key.find(key);
        if (it == axis_index_by_key.end())
        {
            fprintf(
                stderr,
                "Font '%s': unknown variation axis '%s' (available:",
                entry.id.c_str(),
                axis_req.first.c_str());
            for (unsigned i = 0; i < master->num_axis; ++i)
            {
                FT_Var_Axis const& ax = master->axis[i];
                fprintf(stderr, " %s", ax.name ? ax.name : "<null>");
            }
            fprintf(stderr, " )\n");
            return 1;
        }
        unsigned ix = it->second;
        double requested = axis_req.second;
        double min_v = axis_min[ix];
        double max_v = axis_max[ix];
        double applied = requested;
        if (applied < min_v)
            applied = min_v;
        if (applied > max_v)
            applied = max_v;

        if (applied != requested)
        {
            fprintf(
                stderr,
                "Font '%s': axis '%s' value %.4f out of range [%.4f, %.4f], "
                "clamped to %.4f\n",
                entry.id.c_str(),
                axis_req.first.c_str(),
                requested,
                min_v,
                max_v,
                applied);
        }

        coords[ix] = static_cast<FT_Fixed>(applied * 65536.0);
        if (FT_Set_Var_Design_Coordinates(
                face, FT_UInt(coords.size()), coords.data()))
        {
            fprintf(
                stderr,
                "Font '%s': failed to set variation axis '%s' to %.4f\n",
                entry.id.c_str(),
                axis_req.first.c_str(),
                applied);
            return 1;
        }
    }

    return 0;
}

static bool
is_valid_c_identifier(std::string const& s)
{
    if (s.empty())
        return false;
    if (!is_ident_start(static_cast<unsigned char>(s[0])))
        return false;
    for (size_t i = 1; i < s.size(); ++i)
    {
        if (!is_ident_char(static_cast<unsigned char>(s[i])))
            return false;
    }
    return true;
}

/// Suffix for `alia_font_<Id>_icon_<suffix>` when the Google icon name is not
/// a valid C identifier (e.g. starts with a digit). Uses `cp_` prefix so we
/// do not collide with a distinct icon literally named `u10k` vs `10k`.
static std::string
icon_name_c_suffix(std::string const& icon_name)
{
    if (icon_name.empty())
        return "invalid_empty";
    unsigned char c0 = static_cast<unsigned char>(icon_name[0]);
    if (is_ident_start(c0))
        return icon_name;
    return std::string("cp_") + icon_name;
}

static bool
parse_hex_codepoint(std::string const& hex_in, uint32_t& out)
{
    std::string hex = hex_in;
    while (!hex.empty() && (hex.front() == ' ' || hex.front() == '\t'))
        hex.erase(hex.begin());
    while (!hex.empty() && (hex.back() == ' ' || hex.back() == '\t'))
        hex.pop_back();
    if (hex.size() >= 2 && hex[0] == '0' && (hex[1] == 'x' || hex[1] == 'X'))
        hex = hex.substr(2);
    if (hex.empty())
        return false;
    char* end = nullptr;
    unsigned long v = std::strtoul(hex.c_str(), &end, 16);
    if (end != hex.c_str() + hex.size())
        return false;
    out = static_cast<uint32_t>(v);
    return true;
}

// Google `.codepoints` format: one line per glyph: `name hex` (hex without 0x).
static int
load_codepoints_map(
    std::string const& path, std::unordered_map<std::string, uint32_t>& out)
{
    std::ifstream in(path);
    if (!in)
    {
        fprintf(stderr, "Cannot read codepoints file: %s\n", path.c_str());
        return 1;
    }
    std::string line;
    size_t line_no = 0;
    while (std::getline(in, line))
    {
        ++line_no;
        // Trim
        size_t a = 0;
        while (a < line.size()
               && (line[a] == ' ' || line[a] == '\t' || line[a] == '\r'))
            ++a;
        while (!line.empty() && (line.back() == ' ' || line.back() == '\t'
                                  || line.back() == '\r'))
            line.pop_back();
        if (a >= line.size())
            continue;
        line = line.substr(a);
        if (line[0] == '#')
            continue;
        std::istringstream iss(line);
        std::string name;
        std::string hex;
        if (!(iss >> name >> hex))
        {
            fprintf(
                stderr,
                "%s:%zu: expected 'name hex'\n",
                path.c_str(),
                line_no);
            return 1;
        }
        uint32_t cp = 0;
        if (!parse_hex_codepoint(hex, cp))
        {
            fprintf(
                stderr,
                "%s:%zu: bad hex for '%s'\n",
                path.c_str(),
                line_no,
                name.c_str());
            return 1;
        }
        out[std::move(name)] = cp;
    }
    return 0;
}

static void
usage(const char* prog)
{
    fprintf(
        stderr,
        "Usage: %s <manifest.yaml>... <output.h> <output.cpp>"
        " [--cache-dir <dir>] [--web-font-dir <dir>]\n",
        prog);
}

static int
download_url(const char* url, std::string const& dest_path);

static int
download_to_cache(char const* url, fs::path const& cache_path);

// Append font entries from a single manifest. Returns 0 on success.
static int
load_manifest_fonts(
    char const* manifest_path,
    char const* cache_dir,
    std::vector<FontEntry>& font_entries,
    std::unordered_set<std::string>& seen_ids)
{
    YAML::Node doc;
    try
    {
        doc = YAML::LoadFile(manifest_path);
    }
    catch (YAML::Exception const& e)
    {
        fprintf(stderr, "Invalid manifest %s: %s\n", manifest_path, e.what());
        return 1;
    }
    YAML::Node fonts_node = doc["fonts"];
    if (!fonts_node || !fonts_node.IsSequence())
    {
        fprintf(
            stderr,
            "Manifest %s must contain a 'fonts' sequence\n",
            manifest_path);
        return 1;
    }

    fs::path manifest_dir = fs::path(manifest_path).parent_path();

    for (size_t i = 0; i < fonts_node.size(); ++i)
    {
        YAML::Node entry = fonts_node[i];
        if (!entry["id"])
        {
            fprintf(
                stderr,
                "%s: font entry %zu: missing 'id'\n",
                manifest_path,
                i);
            return 1;
        }
        std::string id = entry["id"].as<std::string>();
        if (!is_valid_c_identifier(id))
        {
            fprintf(
                stderr,
                "Font '%s': 'id' must be a valid C identifier "
                "([A-Za-z_][A-Za-z0-9_]*)\n",
                id.c_str());
            return 1;
        }
        if (!seen_ids.insert(id).second)
        {
            fprintf(stderr, "Duplicate font id: %s\n", id.c_str());
            return 1;
        }

        bool has_path = entry["path"].IsDefined();
        bool has_url = entry["url"].IsDefined();
        if (has_path == has_url)
        {
            fprintf(
                stderr,
                "Font '%s': exactly one of 'path' or 'url' required\n",
                id.c_str());
            return 1;
        }

        YAML::Node icons_node = entry["icons"];
        YAML::Node axes_node = entry["axes"];
        bool has_icons_list = icons_node && icons_node.IsSequence();
        bool has_icons = has_icons_list && icons_node.size() > 0;
        bool has_codepoints_path = entry["codepoints_path"].IsDefined();
        bool has_codepoints_url = entry["codepoints_url"].IsDefined();
        if (has_codepoints_path == has_codepoints_url)
        {
            if (has_icons)
            {
                fprintf(
                    stderr,
                    "Font '%s': exactly one of 'codepoints_path' or "
                    "'codepoints_url' required when 'icons' is set\n",
                    id.c_str());
                return 1;
            }
        }
        else if (!has_icons)
        {
            fprintf(
                stderr,
                "Font '%s': 'icons' required when codepoints_path/url is set\n",
                id.c_str());
            return 1;
        }
        if (has_icons_list && icons_node.size() == 0)
        {
            fprintf(
                stderr,
                "Font '%s': 'icons' must be non-empty when present\n",
                id.c_str());
            return 1;
        }

        FontEntry fe;
        fe.id = id;

        if (axes_node)
        {
            if (!axes_node.IsMap())
            {
                fprintf(
                    stderr,
                    "Font '%s': 'axes' must be a mapping of axis_tag: value\n",
                    id.c_str());
                return 1;
            }
            for (auto const& axis_item : axes_node)
            {
                if (!axis_item.first.IsScalar() || !axis_item.second.IsScalar())
                {
                    fprintf(
                        stderr,
                        "Font '%s': axis entries must be scalar tag/value pairs\n",
                        id.c_str());
                    return 1;
                }
                std::string axis_tag = axis_item.first.as<std::string>();
                double axis_value = 0;
                try
                {
                    axis_value = axis_item.second.as<double>();
                }
                catch (YAML::Exception const&)
                {
                    fprintf(
                        stderr,
                        "Font '%s': axis '%s' value must be numeric\n",
                        id.c_str(),
                        axis_tag.c_str());
                    return 1;
                }
                fe.variation_axes.push_back({std::move(axis_tag), axis_value});
            }
        }

        if (has_path)
        {
            std::string path_str = entry["path"].as<std::string>();
            fs::path p(path_str);
            if (!p.is_absolute())
                p = manifest_dir / p;
            fe.path = p.lexically_normal().string();
            if (!fs::is_regular_file(fe.path))
            {
                fprintf(
                    stderr,
                    "Font '%s': file not found: %s\n",
                    id.c_str(),
                    fe.path.c_str());
                return 1;
            }
        }
        else
        {
            std::string url = entry["url"].as<std::string>();
            if (cache_dir)
            {
                fs::path cache_path = fs::path(cache_dir) / (id + ".ttf");
                if (download_to_cache(url.c_str(), cache_path) != 0)
                {
                    fprintf(
                        stderr, "Failed to download font '%s'\n", id.c_str());
                    return 1;
                }
                fe.path = cache_path.lexically_normal().string();
            }
            else
            {
                // Temp file (no cache)
                fs::path tmp
                    = fs::temp_directory_path() / ("alia_font_" + id + ".ttf");
                if (download_url(url.c_str(), tmp.string()) != 0)
                {
                    fprintf(
                        stderr, "Failed to download font '%s'\n", id.c_str());
                    return 1;
                }
                fe.path = tmp.lexically_normal().string();
            }
        }

        if (has_icons)
        {
            std::string cp_path;
            if (has_codepoints_path)
            {
                std::string path_str = entry["codepoints_path"].as<std::string>();
                fs::path p(path_str);
                if (!p.is_absolute())
                    p = manifest_dir / p;
                cp_path = p.lexically_normal().string();
                if (!fs::is_regular_file(cp_path))
                {
                    fprintf(
                        stderr,
                        "Font '%s': codepoints file not found: %s\n",
                        id.c_str(),
                        cp_path.c_str());
                    return 1;
                }
            }
            else
            {
                std::string url = entry["codepoints_url"].as<std::string>();
                if (cache_dir)
                {
                    fs::path cache_path
                        = fs::path(cache_dir) / (id + ".codepoints");
                    if (download_to_cache(url.c_str(), cache_path) != 0)
                    {
                        fprintf(
                            stderr,
                            "Failed to download codepoints for '%s'\n",
                            id.c_str());
                        return 1;
                    }
                    cp_path = cache_path.lexically_normal().string();
                }
                else
                {
                    fs::path tmp = fs::temp_directory_path()
                        / ("alia_font_" + id + ".codepoints");
                    if (download_url(url.c_str(), tmp.string()) != 0)
                    {
                        fprintf(
                            stderr,
                            "Failed to download codepoints for '%s'\n",
                            id.c_str());
                        return 1;
                    }
                    cp_path = tmp.lexically_normal().string();
                }
            }

            std::unordered_map<std::string, uint32_t> cp_map;
            if (load_codepoints_map(cp_path, cp_map) != 0)
                return 1;

            std::vector<std::string> missing;
            std::unordered_set<std::string> seen_icon_names;
            std::unordered_set<std::string> seen_icon_suffixes;
            for (size_t k = 0; k < icons_node.size(); ++k)
            {
                std::string iname = icons_node[k].as<std::string>();
                if (!seen_icon_names.insert(iname).second)
                {
                    fprintf(
                        stderr,
                        "Font '%s': duplicate icon name '%s'\n",
                        id.c_str(),
                        iname.c_str());
                    return 1;
                }
                auto it = cp_map.find(iname);
                if (it == cp_map.end())
                    missing.push_back(iname);
                else
                {
                    std::string suf = icon_name_c_suffix(iname);
                    if (!seen_icon_suffixes.insert(suf).second)
                    {
                        fprintf(
                            stderr,
                            "Font '%s': icon names collapse to the same C++ "
                            "identifier suffix after sanitization (e.g. '%s')\n",
                            id.c_str(),
                            suf.c_str());
                        return 1;
                    }
                    fe.icon_codepoints.push_back({iname, it->second});
                }
            }
            if (!missing.empty())
            {
                fprintf(
                    stderr,
                    "Font '%s': icon name(s) not in codepoints file:",
                    id.c_str());
                for (std::string const& m : missing)
                    fprintf(stderr, " %s", m.c_str());
                fprintf(stderr, "\n");
                return 1;
            }
        }

        font_entries.push_back(std::move(fe));
    }

    return 0;
}

// Write the web font for `entry` to `out_path`: the font with only the glyphs
// for `codepoints` and with all of its variable axes pinned (to the values in
// the manifest, or else to their defaults). Return 0 on success.
static int
write_web_font(
    FontEntry const& entry,
    std::vector<uint32_t> const& codepoints,
    std::string const& out_path)
{
    hb_blob_t* blob = hb_blob_create_from_file_or_fail(entry.path.c_str());
    if (!blob)
    {
        fprintf(stderr, "Failed to read font: %s\n", entry.path.c_str());
        return 1;
    }
    hb_face_t* face = hb_face_create(blob, 0);
    hb_blob_destroy(blob);

    hb_subset_input_t* input = hb_subset_input_create_or_fail();
    if (!input)
    {
        hb_face_destroy(face);
        fprintf(stderr, "Failed to create subset input\n");
        return 1;
    }
    hb_set_t* unicodes = hb_subset_input_unicode_set(input);
    for (uint32_t cp : codepoints)
        hb_set_add(unicodes, cp);

    // Every axis is pinned, so the result isn't a variable font at all.
    // (Browsers can't apply most axes to canvas text, so a variable web font
    // could be measured differently than it's drawn.)
    bool pinned = true;
    if (hb_ot_var_has_data(face))
    {
        pinned = hb_subset_input_pin_all_axes_to_default(input, face);
        for (auto const& axis : entry.variation_axes)
        {
            pinned = pinned
                && hb_subset_input_pin_axis_location(
                    input,
                    face,
                    hb_tag_from_string(axis.first.c_str(), -1),
                    static_cast<float>(axis.second));
        }
    }
    if (!pinned)
    {
        hb_subset_input_destroy(input);
        hb_face_destroy(face);
        fprintf(
            stderr,
            "Font '%s': failed to pin variable axes for the web font\n",
            entry.id.c_str());
        return 1;
    }

    hb_face_t* subset = hb_subset_or_fail(face, input);
    hb_subset_input_destroy(input);
    hb_face_destroy(face);
    if (!subset)
    {
        fprintf(
            stderr,
            "Font '%s': failed to subset the web font\n",
            entry.id.c_str());
        return 1;
    }
    hb_blob_t* result = hb_face_reference_blob(subset);
    hb_face_destroy(subset);
    unsigned length = 0;
    char const* data = hb_blob_get_data(result, &length);

    std::ofstream out(out_path, std::ios::binary);
    out.write(data, length);
    hb_blob_destroy(result);
    if (!out)
    {
        fprintf(stderr, "Cannot write %s\n", out_path.c_str());
        return 1;
    }
    fprintf(
        stderr, "Wrote web font %s (%u bytes)\n", out_path.c_str(), length);
    return 0;
}

// libcurl write callback to append to a file
static size_t
curl_write_file(void* ptr, size_t size, size_t nmemb, void* userdata)
{
    FILE* fp = static_cast<FILE*>(userdata);
    size_t n = size * nmemb;
    return fp ? fwrite(ptr, 1, n, fp) : 0;
}

// Download `url` to `dest_path`.
// Returns 0 on success, non-zero on failure.
static int
download_url(const char* url, std::string const& dest_path)
{
    CURL* curl = curl_easy_init();
    if (!curl)
    {
        fprintf(stderr, "curl_easy_init failed\n");
        return 1;
    }
    FILE* fp = fopen(dest_path.c_str(), "wb");
    if (!fp)
    {
        fprintf(stderr, "Cannot open for write: %s\n", dest_path.c_str());
        curl_easy_cleanup(curl);
        return 1;
    }
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_file);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, fp);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    CURLcode res = curl_easy_perform(curl);
    // Closing the file flushes it, so this can fail (e.g., on a full disk).
    bool closed = fclose(fp) == 0;
    if (res != CURLE_OK)
    {
        fprintf(stderr, "Download failed: %s\n", curl_easy_strerror(res));
        curl_easy_cleanup(curl);
        return 1;
    }
    if (!closed)
    {
        fprintf(stderr, "Cannot write: %s\n", dest_path.c_str());
        curl_easy_cleanup(curl);
        return 1;
    }
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(curl);
    if (code < 200 || code >= 300)
    {
        fprintf(stderr, "HTTP %ld for %s\n", code, url);
        return 1;
    }
    return 0;
}

// Rename `from` to `to` (in the same directory) as a single step. If `to`
// already exists, this can either fail or replace it.
// Returns true on success.
static bool
publish_file(fs::path const& from, fs::path const& to)
{
#ifdef _WIN32
    // `fs::rename` would replace an existing file. On Windows, that can
    // interfere with other processes that are opening the file, so use a
    // rename that fails instead.
    return MoveFileExW(from.c_str(), to.c_str(), 0) != 0;
#else
    std::error_code ec;
    fs::rename(from, to, ec);
    return !ec;
#endif
}

// Download `url` to `cache_path`, unless that file already exists.
//
// Build steps that run in parallel can share a cache directory, so the file
// is downloaded under a name that's unique to this process and only gets its
// real name once it's complete.
//
// Returns 0 on success, non-zero on failure.
static int
download_to_cache(char const* url, fs::path const& cache_path)
{
    if (fs::is_regular_file(cache_path))
        return 0;
    fs::create_directories(cache_path.parent_path());

#ifdef _WIN32
    unsigned long pid = GetCurrentProcessId();
#else
    unsigned long pid = static_cast<unsigned long>(getpid());
#endif
    fs::path tmp_path = cache_path;
    tmp_path += "." + std::to_string(pid) + ".tmp";

    int result = download_url(url, tmp_path.string());
    if (result == 0 && publish_file(tmp_path, cache_path))
        return 0;

    std::error_code ec;
    fs::remove(tmp_path, ec);
    if (result != 0)
        return result;

    // The rename fails if another process has already provided the file, and
    // that file is just as good.
    if (fs::is_regular_file(cache_path))
        return 0;
    fprintf(stderr, "Cannot create: %s\n", cache_path.string().c_str());
    return 1;
}

// Compress a single-channel buffer of the MSDF atlas.
//
// The image contains large regions of 0x00 and 0xff as well as smooth
// transitions between them, so we use RLE on those values (and those values
// only).
//
// The compressed buffer is a sequence of entries, where each entry is either:
// - a raw, single-byte value (`0x01` to `0xfe`)
// - a pair of bytes representing a run-length encoded value -
//   `(0x00 or 0xff, run_length_byte)`
//
static std::vector<uint8_t>
rle_compress_0x00_0xff_only(uint8_t const* data, size_t size)
{
    std::vector<uint8_t> out;
    size_t i = 0;
    while (i < size)
    {
        uint8_t v = data[i];
        if (v == 0x00 || v == 0xff)
        {
            size_t run = 1;
            while (i + run < size && data[i + run] == v && run < 255)
                ++run;
            out.push_back(v);
            out.push_back(static_cast<uint8_t>(run));
            i += run;
        }
        else
        {
            out.push_back(v);
            i += 1;
        }
    }
    return out;
}

int
main(int argc, char const* const* argv)
{
    std::vector<char const*> positionals;
    char const* cache_dir = nullptr;
    char const* web_font_dir = nullptr;

    for (int i = 1; i < argc; ++i)
    {
        if (strcmp(argv[i], "--cache-dir") == 0 && i + 1 < argc)
        {
            cache_dir = argv[++i];
            continue;
        }
        if (strcmp(argv[i], "--web-font-dir") == 0 && i + 1 < argc)
        {
            web_font_dir = argv[++i];
            continue;
        }
        positionals.push_back(argv[i]);
    }
    if (positionals.size() < 3)
    {
        usage(argv[0]);
        return 1;
    }

    char const* out_cpp = positionals.back();
    positionals.pop_back();
    char const* out_h = positionals.back();
    positionals.pop_back();
    // Remaining positionals are manifests, in merge order.

    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
    {
        fprintf(stderr, "curl_global_init failed\n");
        return 1;
    }

    std::vector<FontEntry> font_entries;
    std::unordered_set<std::string> seen_ids;
    for (char const* manifest_path : positionals)
    {
        if (load_manifest_fonts(
                manifest_path, cache_dir, font_entries, seen_ids)
            != 0)
            return 1;
    }

    if (font_entries.empty())
    {
        fprintf(stderr, "No fonts in manifest\n");
        return 1;
    }

    msdfgen::FreetypeHandle* ft = msdfgen::initializeFreetype();
    if (!ft)
    {
        fprintf(stderr, "Failed to initialize FreeType\n");
        return 1;
    }

    scoped_ft_library ft_metrics_lib;
    if (FT_Init_FreeType(&ft_metrics_lib.lib))
    {
        fprintf(stderr, "Failed to initialize FreeType (cap metrics)\n");
        msdfgen::deinitializeFreetype(ft);
        return 1;
    }

    std::vector<GlyphGeometry> glyphs;
    std::vector<FontGeometry> fonts;
    std::vector<double> cap_heights;
    cap_heights.reserve(font_entries.size());
    double font_scale = 1.0;

    for (size_t f = 0; f < font_entries.size(); ++f)
    {
        char const* path = font_entries[f].path.c_str();
        msdfgen::FontHandle* font = msdfgen::loadFont(ft, path);
        if (!font)
        {
            fprintf(stderr, "Failed to load font: %s\n", path);
            msdfgen::deinitializeFreetype(ft);
            return 1;
        }
        FontGeometry font_geometry(&glyphs);
        if (apply_variation_axes(font_entries[f], ft, font) != 0)
        {
            msdfgen::destroyFont(font);
            msdfgen::deinitializeFreetype(ft);
            return 1;
        }
        int loaded = 0;
        if (font_entries[f].icon_codepoints.empty())
        {
            loaded = font_geometry.loadCharset(
                font, font_scale, Charset::ASCII, true, true);
        }
        else
        {
            Charset charset;
            for (auto const& ic : font_entries[f].icon_codepoints)
                charset.add(static_cast<unicode_t>(ic.second));
            loaded = font_geometry.loadCharset(
                font, font_scale, charset, true, true);
        }
        if (loaded <= 0)
        {
            fprintf(stderr, "No glyphs loaded from %s\n", path);
            msdfgen::destroyFont(font);
            msdfgen::deinitializeFreetype(ft);
            return 1;
        }

        FT_Face cap_face = nullptr;
        if (FT_New_Face(ft_metrics_lib.lib, path, 0, &cap_face))
        {
            fprintf(stderr, "Failed to open font for cap height: %s\n", path);
            msdfgen::destroyFont(font);
            msdfgen::deinitializeFreetype(ft);
            return 1;
        }
        if (apply_variation_axes_ft(
                font_entries[f], cap_face, ft_metrics_lib.lib)
            != 0)
        {
            FT_Done_Face(cap_face);
            msdfgen::destroyFont(font);
            msdfgen::deinitializeFreetype(ft);
            return 1;
        }
        double cap_height_em = cap_height_font_units(cap_face)
            * font_geometry.getGeometryScale();
        FT_Done_Face(cap_face);
        cap_heights.push_back(cap_height_em);

        fprintf(stderr, "Loaded %d glyphs from %s\n", loaded, path);

        if (web_font_dir)
        {
            // The web font gets the codepoints of the glyphs in the atlas.
            std::vector<uint32_t> codepoints;
            for (GlyphGeometry const& g : font_geometry.getGlyphs())
                codepoints.push_back(static_cast<uint32_t>(g.getCodepoint()));
            fs::create_directories(web_font_dir);
            std::string const out_path
                = (fs::path(web_font_dir) / (font_entries[f].id + ".ttf"))
                      .string();
            if (write_web_font(font_entries[f], codepoints, out_path) != 0)
            {
                msdfgen::destroyFont(font);
                msdfgen::deinitializeFreetype(ft);
                return 1;
            }
        }

        fonts.push_back(std::move(font_geometry));
        msdfgen::destroyFont(font);
    }

    if (glyphs.empty())
    {
        fprintf(stderr, "No glyphs loaded\n");
        msdfgen::deinitializeFreetype(ft);
        return 1;
    }

    // Pack atlas
    TightAtlasPacker packer;
    packer.setDimensionsConstraint(
        DimensionsConstraint::MULTIPLE_OF_FOUR_SQUARE);
    packer.setSpacing(0);
    packer.setScale(48.0);
    packer.setPixelRange(msdfgen::Range(4.0));
    packer.setMiterLimit(1.0);
    packer.setOriginPixelAlignment(false, true);

    if (int remaining
        = packer.pack(glyphs.data(), static_cast<int>(glyphs.size())))
    {
        fprintf(stderr, "Failed to pack glyphs (remaining=%d)\n", remaining);
        msdfgen::deinitializeFreetype(ft);
        return 1;
    }

    int atlas_width = 0, atlas_height = 0;
    packer.getDimensions(atlas_width, atlas_height);
    double em_size = packer.getScale();
    msdfgen::Range px_range = packer.getPixelRange();

    // Edge coloring for MSDF
    unsigned long long seed = 0;
    for (GlyphGeometry& g : glyphs)
    {
        seed *= 6364136223846793005ull;
        seed += 1442695040888963407ull;
        g.edgeColoring(msdfgen::edgeColoringInkTrap, 3.0, seed);
    }

    // Generate atlas bitmap (float RGB)
    using Storage = BitmapAtlasStorage<float, 3>;
    ImmediateAtlasGenerator<float, 3, msdfGenerator, Storage> generator(
        atlas_width, atlas_height);
    GeneratorAttributes gen_attrs;
    gen_attrs.config.overlapSupport = false;
    gen_attrs.scanlinePass = true;

    generator.setAttributes(gen_attrs);
    generator.setThreadCount(1);
    generator.generate(glyphs.data(), static_cast<int>(glyphs.size()));

    msdfgen::BitmapConstRef<float, 3> bitmap_ref
        = static_cast<msdfgen::BitmapConstRef<float, 3>>(
            generator.atlasStorage());
    int w = bitmap_ref.width;
    int h = bitmap_ref.height;
    if (w <= 0 || h <= 0 || !bitmap_ref.pixels)
    {
        fprintf(stderr, "Invalid atlas bitmap\n");
        msdfgen::deinitializeFreetype(ft);
        return 1;
    }

    // Convert float [0,1] to uint8_t, split into R/G/B planes, RLE compress
    // each
    size_t raw_size = static_cast<size_t>(w) * h * 3;
    size_t plane_size = static_cast<size_t>(w) * h;
    std::vector<uint8_t> raw(raw_size);
    float const* src = bitmap_ref.pixels;
    for (size_t i = 0; i < raw_size; ++i)
    {
        float v = src[i];
        if (v < 0.f)
            v = 0.f;
        if (v > 1.f)
            v = 1.f;
        raw[i] = static_cast<uint8_t>(v * 255.f + 0.5f);
    }
    std::vector<uint8_t> r_plane(plane_size), g_plane(plane_size),
        b_plane(plane_size);
    for (size_t i = 0; i < plane_size; ++i)
    {
        r_plane[i] = raw[i * 3 + 0];
        g_plane[i] = raw[i * 3 + 1];
        b_plane[i] = raw[i * 3 + 2];
    }
    std::vector<uint8_t> rle_r
        = rle_compress_0x00_0xff_only(r_plane.data(), plane_size);
    std::vector<uint8_t> rle_g
        = rle_compress_0x00_0xff_only(g_plane.data(), plane_size);
    std::vector<uint8_t> rle_b
        = rle_compress_0x00_0xff_only(b_plane.data(), plane_size);

    msdfgen::deinitializeFreetype(ft);

    // --- Emit alia_fonts.h ---
    {
        std::ofstream f(out_h);
        if (!f)
        {
            fprintf(stderr, "Cannot write %s\n", out_h);
            return 1;
        }
        f << R"(#pragma once

#include <cstddef>
#include <cstdint>

#include <alia/abi/ui/msdf.h>

extern std::uint8_t const alia_atlas_rle_r[];
extern std::size_t const alia_atlas_rle_r_size;
extern std::uint8_t const alia_atlas_rle_g[];
extern std::size_t const alia_atlas_rle_g_size;
extern std::uint8_t const alia_atlas_rle_b[];
extern std::size_t const alia_atlas_rle_b_size;

extern int const alia_atlas_width;
extern int const alia_atlas_height;
extern std::size_t const alia_atlas_decompressed_size;

// Build an RLE atlas view for the linked font asset object. Width/height and
// decompressed size come from the same translation unit as the RLE blobs so
// superseding atlases stay consistent when this header is compiled into the
// shell against a different include path.
inline alia_msdf_atlas_rle
alia_stock_msdf_atlas_rle()
{
    return alia_msdf_atlas_rle{
        .rle_r = alia_atlas_rle_r,
        .rle_r_size = alia_atlas_rle_r_size,
        .rle_g = alia_atlas_rle_g,
        .rle_g_size = alia_atlas_rle_g_size,
        .rle_b = alia_atlas_rle_b,
        .rle_b_size = alia_atlas_rle_b_size,
        .width = alia_atlas_width,
        .height = alia_atlas_height,
        .decompressed_size = alia_atlas_decompressed_size,
    };
}

)";

        for (size_t font_idx = 0; font_idx < fonts.size(); ++font_idx)
        {
            std::string const& symid = font_entries[font_idx].id;
            f << "inline std::uint32_t const alia_font_" << symid
              << "_index = " << static_cast<std::uint32_t>(font_idx) << "u;\n";
            for (auto const& ic : font_entries[font_idx].icon_codepoints)
            {
                f << "inline std::uint32_t const alia_font_" << symid << "_icon_"
                  << icon_name_c_suffix(ic.first) << " = " << ic.second << "u;\n";
            }
        }

        float const dist_range
            = static_cast<float>(px_range.upper - px_range.lower);
        float const em_sz = static_cast<float>(em_size);

        f << R"(
extern std::size_t const alia_font_count;

extern alia_msdf_font_description const alia_font_descriptions[];

inline alia_msdf_font_description const& alia_font_description(std::size_t index) {
    return alia_font_descriptions[index];
}
)";
    }

    // --- Emit alia_fonts.cpp (glyph/kerning arrays and RLE data) ---
    {
        std::ofstream f(out_cpp);
        if (!f)
        {
            fprintf(stderr, "Cannot write %s\n", out_cpp);
            return 1;
        }
        f << "#include \"alia_fonts.h\"\n\n";
        f << "int const alia_atlas_width = " << w << ";\n";
        f << "int const alia_atlas_height = " << h << ";\n";
        f << "std::size_t const alia_atlas_decompressed_size = " << raw_size
          << ";\n";
        f << "std::size_t const alia_font_count = " << fonts.size() << ";\n\n";

        for (size_t font_idx = 0; font_idx < fonts.size(); ++font_idx)
        {
            std::string const& symid = font_entries[font_idx].id;
            FontGeometry const& fg = fonts[font_idx];
            auto range = fg.getGlyphs();

            f << "alia_msdf_glyph const alia_font_" << symid
              << "_glyphs[] = {\n";
            f << std::showpoint;
            for (const GlyphGeometry* it = range.begin(); it != range.end();
                 ++it)
            {
                GlyphGeometry const& g = *it;
                double pl, pb, pr, pt, al, ab, ar, at;
                g.getQuadPlaneBounds(pl, pb, pr, pt);
                g.getQuadAtlasBounds(al, ab, ar, at);
                uint32_t cp = static_cast<uint32_t>(g.getCodepoint());
                float adv = static_cast<float>(g.getAdvance());
                int vis = g.isWhitespace() ? 0 : 1;
                f << "    { " << cp << "u, " << adv << "f, " << vis << ", "
                  << static_cast<float>(pl) << "f, " << static_cast<float>(pb)
                  << "f, " << static_cast<float>(pr) << "f, "
                  << static_cast<float>(pt) << "f, " << static_cast<float>(al)
                  << "f, " << static_cast<float>(ab) << "f, "
                  << static_cast<float>(ar) << "f, " << static_cast<float>(at)
                  << "f },\n";
            }
            f << "};\n";
            f << "std::size_t const alia_font_" << symid
              << "_glyph_count = " << (range.end() - range.begin()) << ";\n\n";

            // Kerning: iterate getKerning() and output (unicode, unicode,
            // adjustment)
            auto const& kerning = fg.getKerning();
            std::vector<std::string> kp_lines;
            for (auto const& kv : kerning)
            {
                msdfgen::GlyphIndex i1
                    = static_cast<msdfgen::GlyphIndex>(kv.first.first);
                msdfgen::GlyphIndex i2
                    = static_cast<msdfgen::GlyphIndex>(kv.first.second);
                GlyphGeometry const* g1 = fg.getGlyph(i1);
                GlyphGeometry const* g2 = fg.getGlyph(i2);
                if (g1 && g2)
                {
                    uint32_t u1 = static_cast<uint32_t>(g1->getCodepoint());
                    uint32_t u2 = static_cast<uint32_t>(g2->getCodepoint());
                    float adj = static_cast<float>(kv.second);
                    kp_lines.push_back(
                        "    { " + std::to_string(u1) + "u, "
                        + std::to_string(u2) + "u, " + std::to_string(adj)
                        + "f }");
                }
            }
            if (!kp_lines.empty())
            {
                f << "alia_msdf_kerning_pair const alia_font_" << symid
                  << "_kerning_pairs[] = {\n";
                for (size_t i = 0; i < kp_lines.size(); ++i)
                {
                    f << kp_lines[i];
                    f << (i + 1 < kp_lines.size() ? ",\n" : "\n");
                }
                f << "};\n";
            }
            f << "std::size_t const alia_font_" << symid
              << "_kerning_pair_count = " << kp_lines.size() << ";\n\n";

        }

        float const dist_range
            = static_cast<float>(px_range.upper - px_range.lower);
        float const em_sz = static_cast<float>(em_size);
        f << "alia_msdf_font_description const alia_font_descriptions[] = {\n";
        for (size_t font_idx = 0; font_idx < fonts.size(); ++font_idx)
        {
            std::string const& symid = font_entries[font_idx].id;
            FontGeometry const& fg = fonts[font_idx];
            msdfgen::FontMetrics const& m = fg.getMetrics();
            f << "    { {" << std::showpoint << static_cast<float>(m.emSize)
              << "f, " << static_cast<float>(m.lineHeight) << "f, "
              << static_cast<float>(m.ascenderY) << "f, "
              << static_cast<float>(m.descenderY) << "f, "
              << static_cast<float>(m.underlineY) << "f, "
              << static_cast<float>(m.underlineThickness) << "f, "
              << static_cast<float>(cap_heights[font_idx]) << "f}, {"
              << dist_range << "f, 0.f, " << em_sz << "f, "
              << static_cast<float>(w) << "f, " << static_cast<float>(h)
              << "f}, alia_font_" << symid << "_glyphs, alia_font_" << symid
              << "_glyph_count, "
              << (fonts[font_idx].getKerning().empty()
                      ? "nullptr"
                      : std::string("alia_font_") + symid + "_kerning_pairs")
              << ", alia_font_" << symid << "_kerning_pair_count },\n";
        }
        f << "};\n\n";

        f << "std::uint8_t const alia_atlas_rle_r[] = {\n";
        f << std::hex << std::setfill('0');
        for (size_t i = 0; i < rle_r.size(); i += 12)
        {
            f << "    ";
            for (size_t j = i; j < rle_r.size() && j < i + 12; ++j)
                f << "0x" << std::setw(2) << static_cast<int>(rle_r[j])
                  << (j + 1 < rle_r.size() ? ", " : "");
            f << "\n";
        }
        f << std::dec << std::setfill(' ');
        f << "};\n";
        f << "std::size_t const alia_atlas_rle_r_size = " << rle_r.size()
          << ";\n\n";
        f << "std::uint8_t const alia_atlas_rle_g[] = {\n";
        f << std::hex << std::setfill('0');
        for (size_t i = 0; i < rle_g.size(); i += 12)
        {
            f << "    ";
            for (size_t j = i; j < rle_g.size() && j < i + 12; ++j)
                f << "0x" << std::setw(2) << static_cast<int>(rle_g[j])
                  << (j + 1 < rle_g.size() ? ", " : "");
            f << "\n";
        }
        f << std::dec << std::setfill(' ');
        f << "};\n";
        f << "std::size_t const alia_atlas_rle_g_size = " << rle_g.size()
          << ";\n\n";
        f << "std::uint8_t const alia_atlas_rle_b[] = {\n";
        f << std::hex << std::setfill('0');
        for (size_t i = 0; i < rle_b.size(); i += 12)
        {
            f << "    ";
            for (size_t j = i; j < rle_b.size() && j < i + 12; ++j)
                f << "0x" << std::setw(2) << static_cast<int>(rle_b[j])
                  << (j + 1 < rle_b.size() ? ", " : "");
            f << "\n";
        }
        f << std::dec << std::setfill(' ');
        f << "};\n";
        f << "std::size_t const alia_atlas_rle_b_size = " << rle_b.size()
          << ";\n\n";
    }

    fprintf(
        stderr,
        "Wrote %s and %s (atlas %dx%d, RLE R=%zu G=%zu B=%zu total=%zu "
        "bytes)\n",
        out_h,
        out_cpp,
        w,
        h,
        rle_r.size(),
        rle_g.size(),
        rle_b.size(),
        rle_r.size() + rle_g.size() + rle_b.size());
    curl_global_cleanup();
    return 0;
}
